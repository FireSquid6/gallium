// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_SEGMENT_SEAL_H_
#define MEDIA_FILTERS_SEGMENT_SEAL_H_

#include <vector>

#include "media/base/stream_parser_buffer.h"
#include "media/parsers/vp8_parser.h"

namespace media {
class ChunkDemuxerStream;
class MediaTracks;

// Owned by one ChunkDemuxer, under its lock. Never changes parser results.
class MEDIA_EXPORT SegmentSeal {
 public:
  SegmentSeal();
  ~SegmentSeal();
  bool SetSegmentsMode();
  bool Begin(base::span<const uint8_t> unit, int ordinal);
  void Config(const MediaTracks& tracks);
  void Encrypted() { phase_ = Phase::kFailed; }
  void Initialized(const StreamParser::InitParameters& params);
  void StartCluster();
  void Observe(const StreamParser::BufferQueueMap& queues);
  void EndCluster();
  bool Finish();
  bool Retained(ChunkDemuxerStream& audio, ChunkDemuxerStream& video) const;
  static bool Fits(ChunkDemuxerStream& stream, size_t bytes);
  bool complete() const {
    return phase_ == Phase::kDone && base::TimeTicks::Now() < deadline_;
  }
  base::TimeTicks deadline() const { return deadline_; }
  base::TimeDelta start() const;
  base::TimeDelta end() const;
  const auto& first_rap() const { return video_.front().buffer; }
  const auto& second_rap() const { return video_[video_before_].buffer; }
  static constexpr auto kPreroll = base::Milliseconds(80);

 private:
  enum class Phase {
    kMode,
    kInit,
    kConfig,
    kInitializing,
    kParsed,
    kMedia,
    kCluster,
    kBlocks,
    kDone,
    kFailed
  };
  struct Sample {
    scoped_refptr<StreamParserBuffer> buffer;
    base::TimeDelta pts;
    base::TimeDelta duration;
    base::TimeDelta padding;
    bool key;
    bool Unchanged() const;
  };
  using Track = std::vector<Sample>;
  static bool Matches(ChunkDemuxerStream& stream, const Track& expected);
  bool CheckBlock(const scoped_refptr<StreamParserBuffer>& buffer);
  bool CheckInit(base::span<const uint8_t> data);
  bool CheckCluster(base::span<const uint8_t> data);

  Phase phase_ = Phase::kMode;
  int ordinal_ = 0;
  int64_t last_cluster_time_ = -1;
  base::TimeDelta declared_end_;
  base::TimeTicks deadline_;
  size_t segment_remaining_ = 0;
  int audio_id_ = -1;
  int video_id_ = -1;
  int width_ = 0;
  int height_ = 0;
  base::TimeDelta delay_;
  base::TimeDelta frame_duration_;
  base::TimeDelta padding_;
  size_t audio_before_ = 0;
  size_t video_before_ = 0;
  size_t remaining_blocks_ = 0;
  Track audio_;
  Track video_;
  Vp8Parser vp8_;
};
}  // namespace media
#endif  // MEDIA_FILTERS_SEGMENT_SEAL_H_
