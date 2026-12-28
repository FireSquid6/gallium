// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "media/base/media_log.h"
#include "media/base/media_tracks.h"
#include "media/filters/chunk_demuxer.h"
#include "media/filters/segment_decode.h"
#include "media/filters/segment_seal.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

TEST(SegmentEnvelope, RejectsIncompleteHeaderAndUnsolicitedEvents) {
  constexpr uint8_t header[] = {0x1a, 0x45, 0xdf, 0xa3, 0xff};
  for (size_t length = 0; length <= sizeof(header); ++length) {
    SegmentSeal candidate;
    ASSERT_TRUE(candidate.SetSegmentsMode());
    EXPECT_FALSE(candidate.Begin(base::span(header).first(length), 1));
    candidate.StartCluster();
    candidate.EndCluster();
    EXPECT_FALSE(candidate.Finish());
  }
}

class SegmentPresentation : public testing::Test, public DemuxerHost {
 protected:
  void OnBufferedTimeRangesChanged(const Ranges<base::TimeDelta>&) override {}
  void SetDuration(base::TimeDelta) override {}
  void OnDemuxerError(PipelineStatus) override {}
  void SetUp() override {
    root_ = base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
        "segment-units");
    if (root_.empty()) {
      GTEST_SKIP() << "Pass --segment-units=DIR containing the clear remux";
    }
    demuxer_.Initialize(this, base::DoNothing());
    demuxer_.SetSegmentEligibility(true);
    ASSERT_EQ(ChunkDemuxer::kOk,
              demuxer_.AddId("av", "video/webm", "vp8,opus"));
    demuxer_.SetTracksWatcher("av", base::DoNothing());
    demuxer_.SetParseWarningCallback("av", base::DoNothing());
    demuxer_.SetSequenceMode("av", false);
  }
  void TearDown() override { demuxer_.Shutdown(); }

  std::vector<uint8_t> Unit(const char* name) {
    auto bytes = base::ReadFileToBytes(root_.AppendASCII(name));
    CHECK(bytes);
    return std::move(*bytes);
  }
  bool Append(base::span<const uint8_t> data, bool proven = true) {
    SegmentInput input{frame_, document_, ++request_,
                       base::HeapArray<uint8_t>::CopiedFrom(data)};
    if (!demuxer_.AppendToParseBuffer("av", input.snapshot.as_span(),
                                      proven ? &input : nullptr)) {
      return false;
    }
    auto status =
        demuxer_.RunSegmentParserLoop("av", {}, kInfiniteDuration, &offset_);
    EXPECT_FALSE(demuxer_.GetSealedPresentation());
    return status == StreamParser::ParseStatus::kSuccess;
  }
  void End(bool sealed) {
    demuxer_.MarkEndOfStream(PIPELINE_OK);
    EXPECT_EQ(sealed, demuxer_.GetSealedPresentation().has_value());
  }
  base::test::TaskEnvironment tasks_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  struct Log : MediaLog {
  } log_;
  ChunkDemuxer demuxer_{base::DoNothing(), base::DoNothing(), base::DoNothing(),
                        &log_};
  base::FilePath root_;
  const base::UnguessableToken frame_ = base::UnguessableToken::Create();
  const base::UnguessableToken document_ = base::UnguessableToken::Create();
  int request_ = 0;
  base::TimeDelta offset_;
};

TEST_F(SegmentPresentation, FirstPairAndReopen) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(true);
  auto proof = demuxer_.GetSealedPresentation();
  ASSERT_TRUE(proof);
  EXPECT_TRUE(proof->start.is_zero());
  EXPECT_EQ(proof->end, base::Microseconds(1993500));
  demuxer_.UnmarkEndOfStream();
  EXPECT_FALSE(demuxer_.GetSealedPresentation());
  End(false);
}

TEST_F(SegmentPresentation, SealedBatchExpiresWithoutMutation) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(true);
  tasks_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(demuxer_.GetSealedPresentation());
}

TEST_F(SegmentPresentation, LaterPairAndTerminalPadding) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("2.unit")));
  ASSERT_TRUE(Append(Unit("3.unit")));
  End(true);
  auto proof = demuxer_.GetSealedPresentation();
  ASSERT_TRUE(proof);
  EXPECT_EQ(proof->start, base::Milliseconds(2001));
  EXPECT_EQ(proof->end, base::Seconds(4));
  EXPECT_EQ(proof->preroll, base::Milliseconds(80));
}

TEST_F(SegmentPresentation, SeekNeedsFreshRapFrameAndBothFlushes) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("2.unit")));
  ASSERT_TRUE(Append(Unit("3.unit")));
  End(true);
  const auto token = demuxer_.GetSealedPresentation()->attachment;
  const auto target = base::Milliseconds(3300);
  demuxer_.StartWaitingForSeek(target);
  base::test::TestFuture<PipelineStatus> seek;
  demuxer_.Seek(target, seek.GetCallback());
  ASSERT_EQ(PIPELINE_OK, seek.Get());
  SegmentDecode* video = nullptr;
  for (const auto& stream : demuxer_.GetAllStreams()) {
    auto* decode = stream->GetSegmentDecode();
    ASSERT_TRUE(decode);
    decode->Selected(true);
    decode->Start({});
    decode->DecoderReset();
    decode->QueueFlushed();
    decode->Start(target);
    base::test::TestFuture<DemuxerStream::Status,
                           DemuxerStream::DecoderBufferVector>
        read;
    stream->Read(1, read.GetCallback());
    ASSERT_EQ(read.Get<0>(), DemuxerStream::kOk);
    const auto& packet = read.Get<1>().front();
    ASSERT_TRUE(packet->is_key_frame());
    decode->Input(packet);
    if (stream->type() == DemuxerStream::VIDEO) {
      video = decode;
      EXPECT_EQ(packet->timestamp(), base::Seconds(3));
    } else {
      EXPECT_LE(packet->timestamp(), target - base::Milliseconds(80));
    }
  }
  ASSERT_TRUE(video);
  auto frame = [](int ms) {
    auto result = VideoFrame::CreateBlackFrame(gfx::Size(320, 180));
    result->set_timestamp(base::Milliseconds(ms));
    return result;
  };
  auto stale = frame(3250);
  auto current = frame(3250);
  video->Output(*frame(3000));
  video->Output(*frame(3125));
  EXPECT_FALSE(demuxer_.MatchesSegmentStart(token, target, *current, true));
  video->Output(*current);
  EXPECT_FALSE(demuxer_.MatchesSegmentStart(token, target, *stale, true));
  EXPECT_TRUE(demuxer_.MatchesSegmentStart(token, target, *current, true));
  auto later = frame(3375);
  video->Output(*later);
  EXPECT_FALSE(demuxer_.MatchesSegmentStart(token, target, *later, true));
  EXPECT_TRUE(demuxer_.MatchesSegmentStart(token, target, *later, false));
  video->DecoderReset();
  video->QueueFlushed();
  video->Start(target);
  EXPECT_FALSE(demuxer_.MatchesSegmentStart(token, target, *later, false));
}

TEST(SegmentDecode, MissingAudioQueueFlushOrFallbackNeverQualifies) {
  auto packet = DecoderBuffer::CopyFrom(base::byte_span_from_cstring("audio"));
  packet->set_timestamp(base::Seconds(3));
  packet->set_duration(base::Milliseconds(20));
  packet->set_is_key_frame(true);
  const auto target = base::Milliseconds(3300);
  for (bool flush : {false, true}) {
    SegmentDecode decode;
    decode.Selected(true);
    decode.Start({});
    decode.DecoderReset();
    if (flush) {
      decode.QueueFlushed();
    }
    decode.Start(target);
    decode.Input(packet);
    EXPECT_EQ(flush, decode.AudioStarted(target, base::Milliseconds(80)));
    EXPECT_FALSE(decode.AudioStarted(target, base::Milliseconds(301)));
    decode.Selected(true);
    EXPECT_FALSE(decode.AudioStarted(target, base::Milliseconds(80)));
  }
}

TEST_F(SegmentPresentation, RetimedAfterProcessing) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  scoped_refptr<StreamParserBuffer> retained;
  auto* stream =
      static_cast<ChunkDemuxerStream*>(demuxer_.GetAllStreams().front().get());
  stream->set_append_observer_for_testing(
      base::BindLambdaForTesting([&](const StreamParser::BufferQueue* queue) {
        retained = queue->front();
      }));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  ASSERT_TRUE(retained);
  retained->set_duration(retained->duration() - base::Milliseconds(1));
  End(false);
}

TEST_F(SegmentPresentation, ParserAcceptsTrailingCarry) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  auto last = Unit("1.unit");
  last.push_back(0x1f);
  ASSERT_TRUE(Append(last));
  EXPECT_TRUE(demuxer_.HasUnparsedData("av"));
  End(false);
}

TEST_F(SegmentPresentation, ContainerKeyDoesNotProveVp8Key) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  auto last = Unit("1.unit");
  ASSERT_GT(last.size(), 17u);
  ASSERT_EQ(last[16], 0x80);
  last[17] |= 1;
  ASSERT_TRUE(Append(last));
  End(false);
}

TEST_F(SegmentPresentation, GapBetweenClusters) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("2.unit")));
  End(false);
}

TEST_F(SegmentPresentation, UnprovenMiddleStillPlays) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit"), false));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(false);
}

TEST_F(SegmentPresentation, AlternateEmptyIngressSpendsEligibility) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(
      demuxer_.AppendChunks("av", std::make_unique<StreamParser::BufferQueue>(),
                            {}, kInfiniteDuration, &offset_));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(false);
}

TEST_F(SegmentPresentation, NeverSealsIncompleteBatch) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  End(false);
}

TEST_F(SegmentPresentation, ExpiresBeforeEos) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  tasks_.FastForwardBy(base::Minutes(1));
  End(false);
}

TEST_F(SegmentPresentation, TruncatedFinalCluster) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  auto last = Unit("1.unit");
  last.pop_back();
  ASSERT_TRUE(Append(last));
  EXPECT_TRUE(demuxer_.HasUnparsedData("av"));
  End(false);
}

TEST_F(SegmentPresentation, PaddingMustFitDecodedPacket) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("2.unit")));
  auto last = Unit("3.unit");
  ASSERT_GE(last.size(), 4u);
  last[last.size() - 4] = 1;
  ASSERT_TRUE(Append(last));
  End(false);
}

TEST_F(SegmentPresentation, BadOpusHeaderDoesNotChangePageParse) {
  auto init = Unit("init.unit");
  auto opus =
      std::ranges::search(init, base::byte_span_from_cstring("OpusHead"));
  ASSERT_NE(opus.begin(), init.end());
  *opus.begin() = 0;
  ASSERT_TRUE(Append(init));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(false);
}

TEST_F(SegmentPresentation, RemoveBeforeEos) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  demuxer_.Remove("av", {}, base::Seconds(1));
  End(false);
}

TEST_F(SegmentPresentation, ConfigChangeInvalidatesSealedSnapshot) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(true);
  demuxer_.ForceConfigChange("av");
  EXPECT_FALSE(demuxer_.GetSealedPresentation());
}

TEST_F(SegmentPresentation, PossibleEvictionSpendsEligibility) {
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  demuxer_.SetMemoryLimitsForTest(DemuxerStream::AUDIO, 1);
  EXPECT_FALSE(demuxer_.EvictCodedFrames("av", {}, 32768));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(false);
}

TEST_F(SegmentPresentation, RestoreModeDoesNotRearm) {
  demuxer_.SetSequenceMode("av", true);
  demuxer_.SetSequenceMode("av", false);
  demuxer_.SetSegmentEligibility(true);
  ASSERT_TRUE(Append(Unit("init.unit")));
  ASSERT_TRUE(Append(Unit("0.unit")));
  ASSERT_TRUE(Append(Unit("1.unit")));
  End(false);
}
}  // namespace
}  // namespace media
