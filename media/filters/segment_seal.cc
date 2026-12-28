// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/segment_seal.h"

#include "base/numerics/byte_conversions.h"
#include "media/base/media_tracks.h"
#include "media/filters/chunk_demuxer.h"
#include "media/filters/source_buffer_range.h"
#include "media/filters/source_buffer_stream.h"
#include "media/formats/webm/webm_constants.h"
#include "media/formats/webm/webm_parser.h"
#include "third_party/opus/src/include/opus.h"

namespace media {
namespace {
using Bytes = base::span<const uint8_t>;
constexpr auto kTick = base::Milliseconds(1);
constexpr auto kPacket = base::Milliseconds(20);
constexpr size_t kMaxBlocks = 256;

// Check only the envelope and fields WebMStreamParser may skip or normalize.
// Never recover, scan for a marker, or accept an unknown-size element.
Bytes Take(Bytes& input, int expected) {
  if (input.empty()) {
    return {};
  }
  int id;
  int64_t size;
  int header = WebMParseElementHeader(input, &id, &size);
  if (header <= 0 || id != expected || size <= 0 || size == kWebMUnknownSize ||
      size > static_cast<int64_t>(input.size()) - header) {
    return {};
  }
  input = input.subspan(static_cast<size_t>(header));
  return input.take_first(static_cast<size_t>(size));
}

int64_t Number(Bytes& input, int id) {
  Bytes bytes = Take(input, id);
  if (bytes.empty() || bytes.size() > 7) {
    return -1;
  }
  int64_t value = 0;
  for (uint8_t byte : bytes) {
    value = (value << 8) | byte;
  }
  return value;
}

bool WebMHeader(Bytes header) {
  return Number(header, kWebMIdEBMLVersion) == 1 &&
         Number(header, kWebMIdEBMLReadVersion) == 1 &&
         Number(header, kWebMIdEBMLMaxIDLength) == 4 &&
         Number(header, kWebMIdEBMLMaxSizeLength) == 8 &&
         Take(header, kWebMIdDocType) == base::byte_span_from_cstring("webm") &&
         Number(header, kWebMIdDocTypeVersion) == 4 &&
         Number(header, kWebMIdDocTypeReadVersion) == 2 && header.empty();
}

bool TrackPrefix(Bytes& track, bool audio) {
  const auto id = Number(track, kWebMIdTrackNumber);
  if (id <= 0 || id >= 127 || Take(track, kWebMIdTrackUID).empty() ||
      Number(track, kWebMIdFlagLacing) != 0) {
    return false;
  }
  Take(track, kWebMIdLanguage);
  Take(track, kWebMIdFlagDefault);
  Bytes codec = Take(track, kWebMIdCodecID);
  return audio ? codec == base::byte_span_from_cstring("A_OPUS")
               : codec == base::byte_span_from_cstring("V_VP8");
}
}  // namespace

SegmentSeal::SegmentSeal() = default;
SegmentSeal::~SegmentSeal() = default;

bool SegmentSeal::CheckInit(Bytes data) {
  if (!WebMHeader(Take(data, kWebMIdEBMLHeader)) || data.empty()) {
    return false;
  }
  int id;
  int64_t size;
  int header = WebMParseElementHeader(data, &id, &size);
  if (header <= 0 || id != kWebMIdSegment || size <= 0 || size > INT32_MAX) {
    return false;
  }
  data = data.subspan(static_cast<size_t>(header));
  if (static_cast<size_t>(size) <= data.size()) {
    return false;
  }
  segment_remaining_ = static_cast<size_t>(size) - data.size();
  Take(data, kWebMIdSeekHead);
  Take(data, kWebMIdVoid);
  Bytes info = Take(data, kWebMIdInfo);
  Bytes tracks = Take(data, kWebMIdTracks);
  Take(data, kWebMIdTags);
  if (!data.empty() ||
      Number(info, kWebMIdTimecodeScale) != kTick.InNanoseconds()) {
    return false;
  }
  Take(info, kWebMIdMuxingApp);
  Take(info, kWebMIdWritingApp);
  Bytes duration_field = Take(info, kWebMIdDuration);
  if (duration_field.size() != 8 || !info.empty()) {
    return false;
  }
  double milliseconds = base::DoubleFromBigEndian(duration_field.first<8>());
  if (!(milliseconds > 0 && milliseconds <= base::Hours(24).InMilliseconds())) {
    return false;
  }

  Bytes video = Take(tracks, kWebMIdTrackEntry);
  Bytes audio = Take(tracks, kWebMIdTrackEntry);
  if (!tracks.empty() || !TrackPrefix(video, false) ||
      !TrackPrefix(audio, true) || Number(video, kWebMIdTrackType) != 1) {
    return false;
  }
  auto duration = Number(video, kWebMIdDefaultDuration);
  if (duration <= 0 || duration > base::Seconds(1).InNanoseconds() ||
      duration % kTick.InNanoseconds() != 0) {
    return false;
  }
  frame_duration_ = base::Nanoseconds(duration);
  Bytes picture = Take(video, kWebMIdVideo);
  if (Number(picture, kWebMIdPixelWidth) <= 0 ||
      Number(picture, kWebMIdPixelHeight) <= 0 ||
      Number(picture, kWebMIdFlagInterlaced) != 2) {
    return false;
  }
  Bytes colour = Take(picture, kWebMIdColour);
  Take(colour, kWebMIdRange);
  if (!colour.empty() || !picture.empty() ||
      Number(video, kWebMIdMaxBlockAdditionId) != 0) {
    return false;
  }
  Take(video, kWebMIdVoid);
  auto delay = Number(audio, kWebMIdCodecDelay);
  if (!video.empty() || delay <= 0 || delay >= kPacket.InNanoseconds() ||
      delay % 1000 || delay * 48000 % 1000000000 ||
      Number(audio, kWebMIdSeekPreRoll) != kPreroll.InNanoseconds() ||
      Number(audio, kWebMIdTrackType) != 2 ||
      Number(audio, kWebMIdDefaultDuration) != kPacket.InNanoseconds()) {
    return false;
  }
  delay_ = base::Nanoseconds(delay);
  Bytes sound = Take(audio, kWebMIdAudio);
  if (Number(sound, kWebMIdChannels) != 1) {
    return false;
  }
  Bytes rate = Take(sound, kWebMIdSamplingFrequency);
  return rate.size() == 8 &&
         base::DoubleFromBigEndian(rate.first<8>()) == 48000 &&
         Number(sound, kWebMIdBitDepth) == 16 && sound.empty() &&
         Number(audio, kWebMIdMaxBlockAdditionId) == 0 &&
         Take(audio, kWebMIdCodecPrivate).size() == 19 && audio.empty();
}

bool SegmentSeal::CheckCluster(Bytes data) {
  if (data.size() > segment_remaining_) {
    return false;
  }
  segment_remaining_ -= data.size();
  Bytes cluster = Take(data, kWebMIdCluster);
  auto time = Number(cluster, kWebMIdTimecode);
  if (!data.empty() || time < 0 || time > base::Hours(24).InMilliseconds() ||
      time <= last_cluster_time_) {
    return false;
  }
  last_cluster_time_ = time;
  while (!cluster.empty()) {
    if (++remaining_blocks_ > kMaxBlocks) {
      return false;
    }
    Bytes block = Take(cluster, kWebMIdSimpleBlock);
    if (!block.empty()) {
      if (block.size() <= 4 || (block[3] != 0 && block[3] != 0x80)) {
        return false;
      }
      continue;
    }
    Bytes group = Take(cluster, kWebMIdBlockGroup);
    Bytes last = Take(group, kWebMIdBlock);
    auto duration = Number(group, kWebMIdBlockDuration);
    auto padding = Number(group, kWebMIdDiscardPadding);
    if (ordinal_ != 3 || !cluster.empty() || !group.empty() ||
        last.size() <= 4 || last[0] != (0x80 | audio_id_) || last[3] != 0 ||
        padding <= 0 || padding >= kPacket.InNanoseconds() || padding % 1000 ||
        padding * 48000 % 1000000000) {
      return false;
    }
    padding_ = base::Nanoseconds(padding);
    if (duration != (kPacket - padding_).InMillisecondsRoundedUp()) {
      return false;
    }
  }
  return remaining_blocks_ != 0;
}

bool SegmentSeal::SetSegmentsMode() {
  if (phase_ != Phase::kMode) {
    return false;
  }
  phase_ = Phase::kInit;
  return true;
}

bool SegmentSeal::Begin(Bytes unit, int ordinal) {
  if (unit.empty() || unit.size() > StreamParser::kMaxPendingBytesPerParse ||
      ordinal != ordinal_ + 1 || ordinal > 3) {
    return false;
  }
  ordinal_ = ordinal;
  if (ordinal == 1 && phase_ == Phase::kInit && CheckInit(unit)) {
    deadline_ = base::TimeTicks::Now() + base::Minutes(1);
    phase_ = Phase::kConfig;
    return true;
  }
  if (phase_ != Phase::kMedia || base::TimeTicks::Now() >= deadline_ ||
      !CheckCluster(unit)) {
    return false;
  }
  audio_before_ = audio_.size();
  video_before_ = video_.size();
  phase_ = Phase::kCluster;
  return true;
}

void SegmentSeal::Config(const MediaTracks& tracks) {
  if (phase_ != Phase::kConfig || tracks.tracks().size() != 2 ||
      tracks.GetAudioConfigs().size() != 1 ||
      tracks.GetVideoConfigs().size() != 1) {
    phase_ = Phase::kFailed;
    return;
  }
  phase_ = Phase::kFailed;
  const auto& [aid, audio] = *tracks.GetAudioConfigs().begin();
  const auto& [vid, video] = *tracks.GetVideoConfigs().begin();
  Bytes head(audio.extra_data());
  if (aid == vid || !audio.IsValidConfig() || audio.is_encrypted() ||
      audio.codec() != AudioCodec::kOpus ||
      audio.samples_per_second() != 48000 || audio.channels() != 1 ||
      audio.seek_preroll() != kPreroll ||
      !audio.should_discard_decoder_delay() ||
      audio.codec_delay() * 1000 != delay_.InMicroseconds() * 48 ||
      head.size() != 19 ||
      head.first<8>() != base::byte_span_from_cstring("OpusHead") ||
      head[8] != 1 || head[9] != 1 ||
      base::U16FromLittleEndian(head.subspan<10, 2>()) != audio.codec_delay() ||
      base::U32FromLittleEndian(head.subspan<12, 4>()) != 48000 || head[16] ||
      head[17] || head[18]) {
    return;
  }
  if (!video.IsValidConfig() || video.is_encrypted() ||
      video.codec() != VideoCodec::kVP8 || !video.extra_data().empty() ||
      video.alpha_mode() != VideoDecoderConfig::AlphaMode::kIsOpaque ||
      video.coded_size() != video.natural_size() ||
      video.visible_rect() != gfx::Rect(video.coded_size()) ||
      video.coded_size().width() > 1920 || video.coded_size().height() > 1080) {
    return;
  }
  width_ = video.coded_size().width();
  height_ = video.coded_size().height();
  audio_id_ = aid;
  video_id_ = vid;
  phase_ = Phase::kInitializing;
}

void SegmentSeal::Initialized(const StreamParser::InitParameters& params) {
  declared_end_ = params.duration;
  phase_ = phase_ == Phase::kInitializing &&
                   params.detected_audio_track_count == 1 &&
                   params.detected_video_track_count == 1 &&
                   params.duration.is_positive() &&
                   params.duration <= base::Hours(24)
               ? Phase::kParsed
               : Phase::kFailed;
}

void SegmentSeal::StartCluster() {
  phase_ = phase_ == Phase::kCluster ? Phase::kBlocks : Phase::kFailed;
}

bool SegmentSeal::Sample::Unchanged() const {
  return !buffer->decrypt_config() && !buffer->preroll_buffer() &&
         !buffer->is_duration_estimated() && buffer->timestamp() == pts &&
         buffer->GetDecodeTimestamp().ToPresentationTime() == pts &&
         buffer->duration() == duration && buffer->is_key_frame() == key &&
         (padding.is_zero() ? !buffer->side_data()
                            : buffer->discard_padding() ==
                                  DecoderBuffer::DiscardPadding({}, padding));
}

bool SegmentSeal::CheckBlock(const scoped_refptr<StreamParserBuffer>& buffer) {
  if (phase_ != Phase::kBlocks || !remaining_blocks_ ||
      buffer->end_of_stream() || buffer->timestamp().is_negative() ||
      buffer->timestamp() > base::Hours(24)) {
    return false;
  }
  --remaining_blocks_;
  Bytes bytes(*buffer);
  auto pts = buffer->timestamp();
  if (buffer->type() == DemuxerStream::VIDEO &&
      buffer->track_id() == video_id_) {
    bool first = video_.size() == video_before_;
    Vp8FrameHeader frame;
    if ((!video_.empty() && pts != video_.back().pts + frame_duration_) ||
        !vp8_.ParseFrame(bytes, &frame) || first != frame.IsKeyframe() ||
        frame.is_experimental || !frame.show_frame ||
        !frame.num_of_dct_partitions ||
        !frame.dct_partition_sizes[frame.num_of_dct_partitions - 1] ||
        (first && (frame.width != width_ || frame.height != height_ ||
                   frame.horizontal_scale || frame.vertical_scale))) {
      return false;
    }
    video_.push_back({buffer, pts, frame_duration_, {}, first});
    return video_.back().Unchanged();
  }
  opus_int16 packet_sizes[48];
  if (buffer->type() != DemuxerStream::AUDIO ||
      buffer->track_id() != audio_id_ || bytes.size() < 2 ||
      bytes.size() > 1276 || opus_packet_get_nb_channels(bytes.data()) != 1 ||
      opus_packet_parse(bytes.data(), static_cast<int>(bytes.size()), nullptr,
                        nullptr, packet_sizes, nullptr) != 1 ||
      opus_packet_get_nb_samples(bytes.data(), static_cast<int>(bytes.size()),
                                 48000) != 960) {
    return false;
  }
  if (!audio_.empty()) {
    auto delta = pts - audio_.back().pts;
    // The first PTS can be clamped to zero on the millisecond mux grid.
    if (delta != kPacket &&
        !(audio_.size() == 1 && audio_.front().pts.is_zero() &&
          delta == kPacket + kTick)) {
      return false;
    }
  }
  auto padding = buffer->discard_padding()
                     .value_or(DecoderBuffer::DiscardPadding())
                     .second;
  if (!padding.is_zero() && padding != padding_) {
    return false;
  }
  audio_.push_back({buffer, pts, kPacket, padding, true});
  return audio_.back().Unchanged();
}

void SegmentSeal::Observe(const StreamParser::BufferQueueMap& queues) {
  for (const auto& [id, buffers] : queues) {
    for (const auto& buffer : buffers) {
      if (id != buffer->track_id() || !CheckBlock(buffer)) {
        phase_ = Phase::kFailed;
        return;
      }
    }
  }
}

void SegmentSeal::EndCluster() {
  if (phase_ != Phase::kBlocks || remaining_blocks_ ||
      audio_before_ == audio_.size() || video_before_ == video_.size() ||
      audio_.back().padding != padding_ ||
      video_.back().pts + frame_duration_ > declared_end_ ||
      audio_.back().pts + kPacket - padding_ - delay_ > declared_end_ + kTick ||
      (audio_[audio_before_].pts - video_[video_before_].pts).magnitude() >
          kTick ||
      (audio_.front().pts + kPacket * audio_.size() - delay_ - padding_ -
       (video_.back().pts + frame_duration_))
              .magnitude() > kPacket ||
      end() - audio_[audio_before_].pts < kPreroll + delay_) {
    phase_ = Phase::kFailed;
    return;
  }
  phase_ = Phase::kParsed;
}

bool SegmentSeal::Finish() {
  if (phase_ != Phase::kParsed || base::TimeTicks::Now() >= deadline_) {
    return false;
  }
  phase_ = ordinal_ == 3 ? Phase::kDone : Phase::kMedia;
  return true;
}

base::TimeDelta SegmentSeal::start() const {
  return std::max(audio_.front().pts, video_.front().pts);
}

base::TimeDelta SegmentSeal::end() const {
  return std::min(
      video_.back().pts + frame_duration_,
      audio_.front().pts + kPacket * audio_.size() - delay_ - padding_);
}

bool SegmentSeal::Fits(ChunkDemuxerStream& stream, size_t bytes) {
  base::AutoLock lock(stream.lock_);
  const auto& source = *stream.stream_;
  return bytes <= source.memory_limit_ &&
         source.GetMemoryUsage() <= source.memory_limit_ - bytes;
}

bool SegmentSeal::Matches(ChunkDemuxerStream& stream, const Track& expected) {
  base::AutoLock lock(stream.lock_);
  const auto& source = *stream.stream_;
  if (!stream.is_enabled_ || !source.track_buffer_.empty() ||
      source.append_config_index_ || source.pending_buffer_) {
    return false;
  }
  if (expected.empty()) {
    return source.ranges_.empty();
  }
  if (source.ranges_.size() != 1) {
    return false;
  }
  const auto& actual = source.ranges_.front()->buffers_;
  return std::ranges::equal(
      actual, expected, [](const auto& buffer, const Sample& sample) {
        return buffer == sample.buffer && buffer->GetConfigId() == 0 &&
               sample.Unchanged();
      });
}

bool SegmentSeal::Retained(ChunkDemuxerStream& audio,
                           ChunkDemuxerStream& video) const {
  return Matches(audio, audio_) && Matches(video, video_);
}
}  // namespace media
