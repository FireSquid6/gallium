// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_SEGMENT_DECODE_H_
#define MEDIA_FILTERS_SEGMENT_DECODE_H_

#include <vector>

#include "base/synchronization/lock.h"
#include "media/base/decoder_buffer.h"
#include "media/base/video_frame.h"

namespace media {

// One per eligible stream. The renderer and decoder write on the media
// sequence; the player checks selected output on the main sequence.
class MEDIA_EXPORT SegmentDecode {
 public:
  SegmentDecode();
  ~SegmentDecode();
  void Selected(bool supported);
  void DecoderReset();
  void QueueFlushed();
  void Start(base::TimeDelta target);
  void Input(scoped_refptr<DecoderBuffer> buffer);
  void Output(const VideoFrame& frame);
  void Deny();

  bool AudioStarted(base::TimeDelta target, base::TimeDelta preroll);
  bool VideoStarted(base::TimeDelta target,
                    const DecoderBuffer& rap,
                    base::TimeDelta duration,
                    const VideoFrame& frame,
                    bool first);

 private:
  enum class State {
    kNew,
    kReady,
    kStarted,
    kReset,
    kFlushed,
    kSought,
    kDenied
  };
  bool Started(base::TimeDelta target) const EXCLUSIVE_LOCKS_REQUIRED(lock_);
  base::Lock lock_;
  State state_ GUARDED_BY(lock_) = State::kNew;
  base::TimeDelta target_ GUARDED_BY(lock_);
  scoped_refptr<DecoderBuffer> first_ GUARDED_BY(lock_);
  base::TimeDelta first_pts_ GUARDED_BY(lock_);
  base::TimeDelta step_ GUARDED_BY(lock_);
  std::vector<VideoFrame::ID> frames_ GUARDED_BY(lock_);
};
}  // namespace media
#endif  // MEDIA_FILTERS_SEGMENT_DECODE_H_
