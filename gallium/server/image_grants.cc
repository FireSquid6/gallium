// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/image_grants.h"

#include <algorithm>

#include "base/json/json_writer.h"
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

ImageGrants::Result ImageGrants::Introduce(ImagePublication::Ptr next,
                                           bool baseline,
                                           std::string_view json,
                                           Current current,
                                           Write write) {
  if (next->sources.size() != next->frame->images.size() ||
      (!baseline && !CanContinue(*next))) {
    return Result::kFailed;
  }
  ImageGrants candidate{next, baseline ? next->commit : generation, {}};
  for (const auto& [id, sources] : next->sources) {
    if (baseline || !sent->sources.contains(id)) {
      candidate.offsets.emplace(id, 0);
    } else if (auto old = offsets.find(id); old != offsets.end()) {
      candidate.offsets.insert(*old);
    }
  }
  if (!current(next)) {
    return Result::kCancelled;
  }
  if (!write(json)) {
    return Result::kFailed;
  }
  if (!current(next)) {
    *this = {};
    return Result::kCancelled;
  }
  *this = std::move(candidate);
  return Result::kSent;
}

ImageGrants::Result ImageGrants::SendImages(Current current, Write write) {
  if (!sent || offsets.empty() || !current(sent)) {
    return Result::kCancelled;
  }
  auto staged = offsets;
  base::DictValue chunks;
  size_t remaining = kImageChunkBytes;
  while (remaining && !staged.empty() && chunks.size() < 128) {
    auto& [id, offset] = *staged.begin();
    if (!sent->sources.contains(id)) {
      return Result::kFailed;
    }
    const auto* asset = sent->frame->state.FindDict("assets")->FindList(id);
    if (!asset || asset->size() != 4 || (*asset)[0] != "static" ||
        !(*asset)[3].is_string()) {
      return Result::kFailed;
    }
    const auto& data = (*asset)[3].GetString();
    if (offset >= data.size()) {
      return Result::kFailed;
    }
    size_t count = std::min(remaining, data.size() - offset);
    chunks.Set(id, data.substr(offset, count));
    offset += count;
    remaining -= count;
    if (offset == data.size()) {
      staged.erase(staged.begin());
    }
  }
  auto json = base::WriteJson(base::DictValue()
                                  .Set("kind", "images")
                                  .Set("view", sent->view)
                                  .Set("commit", sent->commit)
                                  .Set("chunks", std::move(chunks)));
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
  offsets = std::move(staged);
  return Result::kSent;
}

}  // namespace gallium
