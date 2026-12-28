// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_SEGMENT_INPUT_H_
#define MEDIA_BASE_SEGMENT_INPUT_H_

#include <array>

#include "base/containers/heap_array.h"
#include "base/functional/callback.h"
#include "base/unguessable_token.h"
#include "media/base/media_export.h"

namespace media {
struct SegmentInput {
  base::UnguessableToken frame;
  base::UnguessableToken document;
  int request;
  base::HeapArray<uint8_t> snapshot;
};

using SegmentObserver = void (*)(const SegmentInput&,
                                 const base::UnguessableToken& attachment,
                                 int index);
// Internal surface marker, distinct from direct requests and same-origin -1.
inline constexpr int kSegmentVideo = -3;
class SegmentHistory;
using SegmentOutput = void (*)(const SegmentHistory&,
                               int player,
                               int layer,
                               base::OnceCallback<void(bool)> reply);
MEDIA_EXPORT void SetSegmentObserver(SegmentObserver observer,
                                     SegmentOutput output);

// One per ChunkDemuxer. This records ingress only, never permission to export.
class SegmentHistory {
 public:
  bool Record(const SegmentInput* input, base::span<const uint8_t> data) {
    if (poisoned_ || !input || data.data() != input->snapshot.data() ||
        data.size() != input->snapshot.size() || input->frame.is_empty() ||
        input->document.is_empty() || input->request < 0 ||
        input->snapshot.empty() || input->snapshot.size() > 4 * 1024 * 1024 ||
        count_ >= requests_.size() ||
        (count_ && (document_ != input->document || frame_ != input->frame))) {
      return Poison();
    }
    for (size_t i = 0; i < count_; ++i) {
      if (requests_[i] == input->request) {
        return Poison();
      }
    }
    if (!count_) {
      attachment_ = base::UnguessableToken::Create();
      document_ = input->document;
      frame_ = input->frame;
    }
    requests_[count_++] = input->request;
    return true;
  }
  bool Poison() {
    poisoned_ = true;
    return false;
  }
  const base::UnguessableToken& frame() const { return frame_; }
  const base::UnguessableToken& document() const { return document_; }
  const base::UnguessableToken& attachment() const { return attachment_; }
  int count() const { return static_cast<int>(count_); }

 private:
  base::UnguessableToken attachment_;
  base::UnguessableToken document_;
  base::UnguessableToken frame_;
  std::array<int, 3> requests_ = {};
  size_t count_ = 0;
  bool poisoned_ = false;
};
}  // namespace media
#endif  // MEDIA_BASE_SEGMENT_INPUT_H_
