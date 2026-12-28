// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/segment_decode.h"

#include "media/base/stream_parser.h"

namespace media {
SegmentDecode::SegmentDecode() = default;
SegmentDecode::~SegmentDecode() = default;

void SegmentDecode::Selected(bool supported) {
  base::AutoLock lock(lock_);
  state_ = state_ == State::kNew && supported ? State::kReady : State::kDenied;
}

void SegmentDecode::DecoderReset() {
  base::AutoLock lock(lock_);
  first_.reset();
  frames_.clear();
  state_ = state_ == State::kStarted ? State::kReset : State::kDenied;
}

void SegmentDecode::QueueFlushed() {
  base::AutoLock lock(lock_);
  state_ = state_ == State::kReset ? State::kFlushed : State::kDenied;
}

void SegmentDecode::Start(base::TimeDelta target) {
  base::AutoLock lock(lock_);
  target_ = target;
  if (state_ == State::kReady && target.is_zero()) {
    state_ = State::kStarted;
  } else if (state_ == State::kFlushed && target.is_positive()) {
    state_ = State::kSought;
  } else {
    state_ = State::kDenied;
  }
}

bool SegmentDecode::Started(base::TimeDelta target) const {
  return target == target_ &&
         state_ == (target.is_zero() ? State::kStarted : State::kSought);
}

void SegmentDecode::Input(scoped_refptr<DecoderBuffer> buffer) {
  base::AutoLock lock(lock_);
  if (buffer->end_of_stream() || first_ || state_ == State::kDenied) {
    return;
  }
  if (!Started(target_) || !buffer->is_key_frame() ||
      buffer->decrypt_config() || buffer->timestamp().is_negative() ||
      buffer->timestamp() > base::Hours(24) ||
      !buffer->duration().is_positive() ||
      buffer->duration() > base::Hours(24) ||
      buffer->size() > StreamParser::kMaxPendingBytesPerParse) {
    state_ = State::kDenied;
    return;
  }
  first_pts_ = buffer->timestamp();
  step_ = buffer->duration();
  first_ = std::move(buffer);
}

void SegmentDecode::Output(const VideoFrame& frame) {
  base::AutoLock lock(lock_);
  // Two Clusters of at most 256 blocks, all VP8 frames shown exactly once.
  if (!first_ || !Started(target_) || frames_.size() >= 512 ||
      frame.timestamp() != first_pts_ + step_ * frames_.size()) {
    state_ = State::kDenied;
    return;
  }
  frames_.push_back(frame.unique_id());
}

void SegmentDecode::Deny() {
  base::AutoLock lock(lock_);
  state_ = State::kDenied;
  first_.reset();
  frames_.clear();
}

bool SegmentDecode::AudioStarted(base::TimeDelta target,
                                 base::TimeDelta preroll) {
  base::AutoLock lock(lock_);
  return Started(target) && first_ &&
         first_pts_ <= (target.is_zero() ? target : target - preroll);
}

bool SegmentDecode::VideoStarted(base::TimeDelta target,
                                 const DecoderBuffer& rap,
                                 base::TimeDelta duration,
                                 const VideoFrame& frame,
                                 bool first) {
  base::AutoLock lock(lock_);
  if (!Started(target) || first_.get() != &rap ||
      first_pts_ != rap.timestamp() || duration != step_ ||
      frame.timestamp() < first_pts_ ||
      frame.timestamp() + duration <= target ||
      (first && frame.timestamp() > target)) {
    return false;
  }
  const auto index =
      static_cast<size_t>((frame.timestamp() - first_pts_).IntDiv(duration));
  return index < frames_.size() &&
         frame.timestamp() == first_pts_ + step_ * index &&
         frames_[index] == frame.unique_id();
}
}  // namespace media
