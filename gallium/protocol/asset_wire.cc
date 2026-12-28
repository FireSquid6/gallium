// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/protocol/asset_wire.h"

#include <algorithm>
#include <set>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "gallium/protocol/session.h"

namespace gallium {
namespace {

// Even a full batch needs < 8 KiB for keys, separators and counters.
constexpr size_t kMetadataBytes = 8192;
constexpr size_t kImagesBytes = kImageChunkBytes + kMetadataBytes;
static_assert(kMetadataBytes <= kMaxCommandBytes &&
              kImagesBytes <= kMaxSnapshotBytes);

bool Token(std::string_view value, char tag) {
  return value.size() == 33 && value.front() == tag &&
         value.find_first_not_of("0123456789abcdef", 1) == value.npos;
}

// JSONReader keeps the last duplicate key. No valid string here contains
// ':' or ',', so count members on the original frame and bound fanout too.
std::optional<base::DictValue> Read(std::string_view json,
                                    size_t fields,
                                    std::string_view type) {
  const bool images = type == "images";
  if (json.size() > (images ? kImagesBytes : kMetadataBytes) ||
      std::cmp_greater(std::ranges::count(json, ','),
                       fields + kMaxDeliveryIds)) {
    return std::nullopt;
  }
  size_t members = std::ranges::count(json, ':');
  if (members > fields + (images ? kMaxDeliveryIds : 0)) {
    return std::nullopt;
  }
  auto root = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 4);
  const auto* tag = root ? root->FindString(images ? "kind" : "op") : nullptr;
  if (!tag || *tag != type || root->size() != fields) {
    return std::nullopt;
  }
  auto* chunks = images ? root->FindDict("chunks") : nullptr;
  if (members != fields + (chunks ? chunks->size() : 0)) {
    return std::nullopt;
  }
  return root;
}

bool Valid(const PendingImage& image) {
  return image.width > 0 && image.width <= 1024 && image.height > 0 &&
         image.height <= 1024 &&
         image.width * image.height * 4u <= kMaxImageBytes &&
         Token(image.id, 't');
}

bool Valid(const ImageNeed& need) {
  if (need.view <= 0 || need.generation <= 0 || need.ids.empty() ||
      need.ids.size() > kMaxDeliveryIds) {
    return false;
  }
  std::set<std::string_view> seen;
  for (const auto& id : need.ids) {
    if (!Token(id, 't') || !seen.insert(id).second) {
      return false;
    }
  }
  return true;
}

bool Valid(const ImageAck& ack) {
  return ack.view > 0 && Token(ack.receipt, 'r');
}

// Check complete quartets and unused padding bits without decoding pixels.
bool Base64Part(std::string_view part) {
  constexpr std::string_view alphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (part.empty() || part.size() % 4 != 0) {
    return false;
  }
  size_t padding = part.ends_with("==") ? 2 : part.ends_with('=') ? 1 : 0;
  part.remove_suffix(padding);
  return part.find_first_not_of(alphabet) == part.npos &&
         alphabet.find(part.back()) % (1u << (2 * padding)) == 0;
}

bool Valid(const ImageChunks& images) {
  if (!Valid(images.credit) || images.generation <= 0 ||
      images.commit < images.generation || images.chunks.empty() ||
      images.chunks.size() > kMaxDeliveryIds) {
    return false;
  }
  size_t remaining = kImageChunkBytes;
  for (auto [id, value] : images.chunks) {
    const auto* part = value.GetIfString();
    if (!Token(id, 't') || !part || part->size() > remaining ||
        !Base64Part(*part)) {
      return false;
    }
    remaining -= part->size();
  }
  return true;
}

}  // namespace

std::optional<PendingImage> PendingImage::Parse(const base::ListValue& asset) {
  if (asset.size() != 4 || asset[0] != "pending" || !asset[3].is_string() ||
      !Token(asset[3].GetString(), 't')) {
    return std::nullopt;
  }
  PendingImage image{asset[1].GetIfInt().value_or(0),
                     asset[2].GetIfInt().value_or(0), asset[3].GetString()};
  if (!Valid(image)) {
    return std::nullopt;
  }
  return image;
}

std::optional<base::ListValue> PendingImage::Encode() const {
  if (!Valid(*this)) {
    return std::nullopt;
  }
  return base::ListValue()
      .Append("pending")
      .Append(width)
      .Append(height)
      .Append(id);
}

std::optional<ImageNeed> ImageNeed::Parse(std::string_view json) {
  auto root = Read(json, 4, "need");
  auto* list = root ? root->FindList("ids") : nullptr;
  if (!list || list->size() > kMaxDeliveryIds) {
    return std::nullopt;
  }
  ImageNeed need{root->FindInt("view").value_or(0),
                 root->FindInt("generation").value_or(0),
                 {}};
  for (auto& value : *list) {
    if (!value.is_string()) {
      return std::nullopt;
    }
    need.ids.push_back(std::move(value.GetString()));
  }
  if (!Valid(need)) {
    return std::nullopt;
  }
  return need;
}

std::optional<std::string> ImageNeed::Encode() const {
  if (!Valid(*this)) {
    return std::nullopt;
  }
  base::ListValue list;
  for (const auto& id : ids) {
    list.Append(id);
  }
  return base::WriteJson(base::DictValue()
                             .Set("op", "need")
                             .Set("view", view)
                             .Set("generation", generation)
                             .Set("ids", std::move(list)));
}

std::optional<ImageAck> ImageAck::Parse(std::string_view json) {
  auto root = Read(json, 3, "imageAck");
  auto* receipt = root ? root->FindString("receipt") : nullptr;
  if (!receipt) {
    return std::nullopt;
  }
  ImageAck ack{root->FindInt("view").value_or(0), std::move(*receipt)};
  if (!Valid(ack)) {
    return std::nullopt;
  }
  return ack;
}

std::optional<std::string> ImageAck::Encode() const {
  if (!Valid(*this)) {
    return std::nullopt;
  }
  return base::WriteJson(base::DictValue()
                             .Set("op", "imageAck")
                             .Set("view", view)
                             .Set("receipt", receipt));
}

std::optional<ImageChunks> ImageChunks::Parse(std::string_view json) {
  auto root = Read(json, 6, "images");
  auto* chunks = root ? root->FindDict("chunks") : nullptr;
  auto* receipt = root ? root->FindString("receipt") : nullptr;
  if (!chunks || !receipt) {
    return std::nullopt;
  }
  ImageChunks images{{root->FindInt("view").value_or(0), std::move(*receipt)},
                     root->FindInt("generation").value_or(0),
                     root->FindInt("commit").value_or(0),
                     std::move(*chunks)};
  if (!Valid(images)) {
    return std::nullopt;
  }
  return images;
}

std::optional<std::string> ImageChunks::Encode() const {
  if (!Valid(*this)) {
    return std::nullopt;
  }
  auto json = base::WriteJson(base::DictValue()
                                  .Set("kind", "images")
                                  .Set("view", credit.view)
                                  .Set("generation", generation)
                                  .Set("commit", commit)
                                  .Set("receipt", credit.receipt)
                                  .Set("chunks", chunks.Clone()));
  if (!json || json->size() > kImagesBytes) {
    return std::nullopt;
  }
  return json;
}

}  // namespace gallium
