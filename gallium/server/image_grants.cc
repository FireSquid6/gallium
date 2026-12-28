// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/image_grants.h"

#include <algorithm>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "gallium/protocol/session.h"

namespace gallium {

ImagePublication::Ptr ImagePublication::Publish(
    std::shared_ptr<const Frame> frame,
    int view,
    int claim,
    int commit,
    Ptr prior) {
  auto next = std::make_shared<ImagePublication>(frame, view, claim, commit);
  for (const auto& [id, sources] : frame->images) {
    if (sources.empty() ||
        !std::ranges::all_of(sources, [](const ImageChain& chain) {
          return !chain.empty() &&
                 std::ranges::all_of(chain, [](const ImageOrigin& origin) {
                   return origin.surface.is_valid() &&
                          !origin.host.is_empty() &&
                          !origin.document.is_empty();
                 });
        })) {
      continue;
    }
    if (prior && view == prior->view && claim == prior->claim) {
      auto old = prior->sources.find(id);
      if (old != prior->sources.end() && *old->second == sources) {
        next->sources.emplace(id, old->second);
        continue;
      }
    }
    // Fresh identity even if removal and re-add coalesce in the outbox.
    next->sources.emplace(id, std::make_shared<const ImageSources>(sources));
  }
  return next;
}

ImageGrants::ImageGrants(Wire wire) : wire(wire) {}
ImageGrants::~ImageGrants() = default;
ImageGrants& ImageGrants::operator=(ImageGrants&&) = default;

bool ImageGrants::CanContinue(const ImagePublication& next) const {
  if (!sent || sent->view != next.view || sent->claim != next.claim) {
    return false;
  }
  for (const auto& [id, sources] : next.sources) {
    auto old = sent->sources.find(id);
    if (old != sent->sources.end() && old->second != sources) {
      return false;
    }
  }
  return true;
}

std::optional<base::ListValue> ImageGrants::Pending(Offers& offers,
                                                    std::string_view hash,
                                                    int width,
                                                    int height) const {
  if (wire == Wire::kPush13) {
    return base::ListValue().Append("pending").Append(width).Append(height);
  }
  PendingImage image{width, height,
                     "t" + base::HexEncodeLower(base::RandBytesAsVector(16))};
  if (!offers.emplace(hash, image.id).second) {
    return std::nullopt;
  }
  return image.Encode();
}

void ImageGrants::Reset() {
  sent.reset();
  generation = 0;
  tokens.clear();
  hashes.clear();
  offsets.clear();
  ready.clear();
  // The outstanding receipt and its original deadline span baselines.
}

bool ImageGrants::Need(std::string_view json,
                       const ImagePublication::Ptr& live) {
  if (wire != Wire::kDemand) {
    return false;
  }
  auto need = ImageNeed::Parse(json);
  if (!need) {
    return false;
  }
  if (!sent || !live || need->view != sent->view ||
      need->generation != generation || live->view != sent->view ||
      live->claim != sent->claim) {
    return true;
  }
  for (const auto& token : need->ids) {
    auto found = hashes.find(token);
    if (found == hashes.end()) {
      continue;
    }
    // The next delta may already be queued. Only unchanged sources cross it.
    const auto& hash = found->second;
    auto source = live->sources.find(hash);
    if (source != live->sources.end() &&
        source->second == sent->sources.at(hash) &&
        offsets.emplace(hash, 0).second) {
      ready.push_back(hash);
    }
  }
  return true;
}

bool ImageGrants::Ack(std::string_view json, base::TimeTicks now) {
  if (!credit || Expired(now)) {
    return false;
  }
  if (wire == Wire::kDemand) {
    auto ack = ImageAck::Parse(json);
    if (!ack || ack->view != credit->view || ack->receipt != credit->receipt) {
      return false;
    }
  } else {
    auto ack = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 3);
    if (!ack || ack->size() != 2 || ack->FindInt("view") != credit->view ||
        !ack->FindString("op") || *ack->FindString("op") != "imageAck") {
      return false;
    }
  }
  credit.reset();
  deadline = base::TimeTicks::Max();
  return true;
}

ImageGrants::Result ImageGrants::Introduce(ImagePublication::Ptr next,
                                           bool baseline,
                                           std::string_view json,
                                           Current current,
                                           Write write,
                                           Offers offers) {
  if (next->sources.size() != next->frame->images.size() ||
      (!baseline && !CanContinue(*next))) {
    return Result::kFailed;
  }
  ImageGrants candidate(wire);
  candidate.sent = next;
  candidate.generation = baseline ? next->commit : generation;
  candidate.credit = credit;
  candidate.deadline = deadline;
  if (!baseline) {
    for (const auto& hash : ready) {
      if (next->sources.contains(hash)) {
        candidate.ready.push_back(hash);
      }
    }
  }
  for (const auto& [hash, sources] : next->sources) {
    const bool fresh = baseline || !sent->sources.contains(hash);
    if (wire == Wire::kDemand) {
      auto& table = fresh ? offers : tokens;
      auto found = table.find(hash);
      if (found == table.end() ||
          !candidate.hashes.emplace(found->second, hash).second) {
        return Result::kFailed;
      }
      candidate.tokens.insert(*found);
    }
    if (fresh && wire == Wire::kPush13) {
      candidate.offsets.emplace(hash, 0);
      candidate.ready.push_back(hash);
    } else if (!fresh && offsets.contains(hash)) {
      candidate.offsets.emplace(hash, offsets.at(hash));
    }
  }
  if (!current(next)) {
    return Result::kCancelled;
  }
  if (!write(json)) {
    return Result::kFailed;
  }
  if (!current(next)) {
    Reset();
    return Result::kCancelled;
  }
  *this = std::move(candidate);
  return Result::kSent;
}

ImageGrants::Result ImageGrants::SendImages(Current current,
                                            Write write,
                                            base::TimeTicks now) {
  if (Expired(now)) {
    return Result::kFailed;
  }
  if (!Ready() || !sent || !current(sent)) {
    return Result::kCancelled;
  }
  ImageChunks batch{{sent->view, {}}, generation, sent->commit, {}};
  size_t remaining = kImageChunkBytes;
  std::vector<size_t> advances;
  bool partial = false;
  for (const auto& id : ready) {
    if (!remaining || advances.size() == kMaxDeliveryIds) {
      break;
    }
    if (!sent->sources.contains(id) || !offsets.contains(id)) {
      return Result::kFailed;
    }
    const auto* asset = sent->frame->state.FindDict("assets")->FindList(id);
    if (!asset || asset->size() != 4 || (*asset)[0] != "static" ||
        !(*asset)[3].is_string()) {
      return Result::kFailed;
    }
    const auto& data = (*asset)[3].GetString();
    const size_t offset = offsets.at(id);
    if (offset >= data.size()) {
      return Result::kFailed;
    }
    size_t count = std::min(remaining, data.size() - offset);
    batch.chunks.Set(wire == Wire::kDemand ? tokens.at(id) : id,
                     data.substr(offset, count));
    advances.push_back(count);
    remaining -= count;
    partial = offset + count < data.size();
  }
  std::optional<std::string> json;
  if (wire == Wire::kDemand) {
    batch.credit.receipt =
        "r" + base::HexEncodeLower(base::RandBytesAsVector(16));
    json = batch.Encode();
  } else {
    json = base::WriteJson(base::DictValue()
                               .Set("kind", "images")
                               .Set("view", sent->view)
                               .Set("commit", sent->commit)
                               .Set("chunks", std::move(batch.chunks)));
  }
  if (!json || json->size() > kMaxSnapshotBytes) {
    return Result::kFailed;
  }
  if (!current(sent)) {
    return Result::kCancelled;
  }
  // Handoff cannot be recalled. Even on concurrent revocation the ACK must
  // drain, and only an uninterrupted source can inherit the advanced cursor.
  if (!write(*json)) {
    return Result::kFailed;
  }
  credit = std::move(batch.credit);
  if (wire == Wire::kDemand) {
    deadline = now + kTimeout;
  }
  // Only the last entry can be partial. Rotate it behind all survivors.
  for (size_t index = 0; index < advances.size(); ++index) {
    auto hash = std::move(ready.front());
    ready.pop_front();
    offsets.at(hash) += advances[index];
    if (partial && index + 1 == advances.size()) {
      ready.push_back(std::move(hash));
    }
  }
  return Result::kSent;
}

}  // namespace gallium
