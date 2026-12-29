// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/protocol/session.h"

#include <string>
#include <string_view>

#include "base/base64.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/test/simple_test_tick_clock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

using Status = SessionStatus;

TEST(SessionProtocolTest, FileBoundAndCanonicalEncoding) {
  const std::string bytes(kMaxFileBytes, '\xff');
  const auto data = base::Base64Encode(bytes);
  EXPECT_EQ(DecodeFile(kMaxFileBytes, &data), bytes);
  EXPECT_FALSE(DecodeFile(kMaxFileBytes - 1, &data));
  EXPECT_FALSE(DecodeFile(kMaxFileBytes + 1, &data));
  EXPECT_FALSE(DecodeFile(0, nullptr));
  const std::string malformed = "A===", noncanonical = "AB==";
  EXPECT_FALSE(DecodeFile(1, &malformed));
  EXPECT_FALSE(DecodeFile(1, &noncanonical));
}

std::string Frame(std::string_view body) {
  auto header = base::U16ToBigEndian(base::checked_cast<uint16_t>(body.size()));
  return base::StrCat({base::as_string_view(header), body});
}

class Buffer : public SessionStream {
 public:
  size_t Read(base::span<char> buffer) override {
    // Force fragmentation even inside the length prefix.
    if (input.empty()) {
      return 0;
    }
    buffer.front() = input.front();
    input.erase(0, 1);
    return 1;
  }

  bool Write(std::string_view bytes) override {
    if (fail_writes) {
      return false;
    }
    output.append(bytes);
    return true;
  }

  bool fail_writes = false;
  std::string input;
  std::string output;
};

// Pump one request synchronously, without scheduling or real sockets.
class Loopback : public Buffer {
 public:
  explicit Loopback(SessionDirectory& directory) : directory_(directory) {}

  bool Write(std::string_view bytes) override {
    if (closed) {
      return false;
    }
    peer_.input.append(bytes);
    if (!server.selected().empty()) {
      return true;
    }
    status = server.ServeOne(*directory_);
    input.swap(peer_.output);
    return true;
  }

 private:
  const raw_ref<SessionDirectory> directory_;
  Buffer peer_;

 public:
  void FailReplies() { peer_.fail_writes = true; }
  void DeliverSnapshots() { input.swap(peer_.output); }
  SessionServer server{peer_, SessionBuildId()};
  Status status = Status::kDisconnected;
  bool closed = false;
};

TEST(SessionProtocolTest, CreateAndSelectAcrossConnections) {
  SessionDirectory directory;
  {
    Loopback stream(directory);
    SessionClient client(stream, SessionBuildId());
    ASSERT_EQ(client.Handshake(), Status::kOk);
    auto initial = client.List();
    ASSERT_TRUE(initial.has_value());
    EXPECT_TRUE(initial->empty());
    EXPECT_EQ(client.Create("work λ"), Status::kOk);
    EXPECT_EQ(client.Create("work λ"), Status::kAlreadyExists);
    EXPECT_TRUE(stream.server.selected().empty());
    EXPECT_EQ(client.Select("work λ"), Status::kOk);
    EXPECT_EQ(stream.server.selected(), "work λ");
  }
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  auto names = client.List();
  ASSERT_TRUE(names.has_value());
  EXPECT_EQ(*names, SessionNames{"work λ"});
  EXPECT_TRUE(stream.server.selected().empty());
  EXPECT_EQ(client.Select("missing"), Status::kNotFound);
  EXPECT_EQ(client.Select("work λ"), Status::kOk);
  EXPECT_EQ(stream.server.selected(), "work λ");
}

TEST(SessionProtocolTest, ReusingNameCannotReviveOrDestroyOldSelection) {
  SessionDirectory directory;
  Loopback first(directory);
  SessionClient client(first, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  EXPECT_EQ(first.server.selected_id(), 0u);
  ASSERT_EQ(client.Select("work"), Status::kOk);
  const uint64_t old = first.server.selected_id();
  EXPECT_NE(old, 0u);
  EXPECT_TRUE(directory.Contains(old));

  Loopback second(directory);
  SessionClient replacement(second, SessionBuildId());
  ASSERT_EQ(replacement.Handshake(), Status::kOk);
  ASSERT_TRUE(directory.Destroy(old));
  EXPECT_EQ(replacement.Select("work"), Status::kNotFound);
  ASSERT_EQ(replacement.Create("work"), Status::kOk);
  EXPECT_FALSE(
      directory.Current(client.reconnect_id(), first.server.generation()));
  EXPECT_EQ(replacement.Resume(client.reconnect_id()), Status::kNotFound);
  ASSERT_EQ(replacement.Select("work"), Status::kOk);
  EXPECT_GT(second.server.selected_id(), old);
  EXPECT_EQ(first.server.selected_id(), old);
  EXPECT_FALSE(directory.Contains(old));
  EXPECT_FALSE(directory.Destroy(old));
  EXPECT_TRUE(directory.Contains(second.server.selected_id()));
}

TEST(SessionProtocolTest, ResumeFencesLiveWriterAndRestoresLatestView) {
  SessionDirectory directory;
  Loopback first(directory);
  SessionClient client(first, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  ASSERT_EQ(client.Select("work"), Status::kOk);
  const auto& id = client.reconnect_id();
  EXPECT_EQ(id.size(), 32u);
  EXPECT_EQ(id.find_first_not_of("0123456789abcdef"), std::string::npos);
  EXPECT_EQ(first.server.reconnect_id(), id);
  EXPECT_FALSE(first.server.resumed());
  EXPECT_EQ(first.server.resume_view(), 0);
  const auto old = first.server.generation();
  ASSERT_TRUE(directory.Remember(id, old, 7));

  Loopback second(directory);
  SessionClient resumed(second, SessionBuildId());
  ASSERT_EQ(resumed.Handshake(), Status::kOk);
  ASSERT_EQ(resumed.Resume(id), Status::kOk);
  EXPECT_EQ(resumed.reconnect_id(), id);
  EXPECT_EQ(second.server.selected(), "work");
  EXPECT_EQ(second.server.selected_id(), first.server.selected_id());
  EXPECT_TRUE(second.server.resumed());
  EXPECT_EQ(second.server.resume_view(), 7);
  const auto current = second.server.generation();
  EXPECT_GT(current, old);
  EXPECT_FALSE(directory.Current(id, old));
  ASSERT_TRUE(directory.Remember(id, current, 9));
  EXPECT_FALSE(directory.Remember(id, old, 8));
  directory.Release(id, old);
  EXPECT_TRUE(directory.Current(id, current));
  directory.Release(id, current);
  EXPECT_FALSE(directory.Current(id, current));
  EXPECT_FALSE(directory.Remember(id, current, 0));

  Loopback third(directory);
  SessionClient rejoined(third, SessionBuildId());
  ASSERT_EQ(rejoined.Handshake(), Status::kOk);
  ASSERT_EQ(rejoined.Resume(id), Status::kOk);
  EXPECT_EQ(third.server.resume_view(), 9);
}

TEST(SessionProtocolTest, RestartDoesNotReconnectToSameNameAndNumber) {
  SessionDirectory original;
  Loopback first(original);
  SessionClient client(first, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  ASSERT_EQ(client.Select("work"), Status::kOk);

  SessionDirectory restarted;
  Loopback next(restarted);
  SessionClient replacement(next, SessionBuildId());
  ASSERT_EQ(replacement.Handshake(), Status::kOk);
  ASSERT_EQ(replacement.Create("work"), Status::kOk);
  EXPECT_EQ(replacement.Resume(client.reconnect_id()), Status::kNotFound);
  EXPECT_TRUE(next.server.selected().empty());
  EXPECT_TRUE(replacement.reconnect_id().empty());
  ASSERT_EQ(replacement.Select("work"), Status::kOk);
  EXPECT_EQ(next.server.selected_id(), first.server.selected_id());
  EXPECT_NE(replacement.reconnect_id(), client.reconnect_id());
}

TEST(SessionProtocolTest, FailedSelectionReplyReleasesUntilExpiry) {
  base::SimpleTestTickClock clock;
  SessionDirectory directory(clock);
  Loopback first(directory);
  SessionClient client(first, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  first.FailReplies();
  EXPECT_EQ(client.Select("work"), Status::kDisconnected);
  const auto& id = first.server.reconnect_id();
  EXPECT_FALSE(directory.Current(id, first.server.generation()));

  clock.Advance(base::Minutes(9));
  Loopback second(directory);
  SessionClient resumed(second, SessionBuildId());
  ASSERT_EQ(resumed.Handshake(), Status::kOk);
  ASSERT_EQ(resumed.Resume(id), Status::kOk);
  clock.Advance(base::Hours(1));
  EXPECT_TRUE(directory.Current(id, second.server.generation()));
  directory.Release(id, second.server.generation());
  clock.Advance(base::Minutes(10));
  Loopback third(directory);
  SessionClient expired(third, SessionBuildId());
  ASSERT_EQ(expired.Handshake(), Status::kOk);
  EXPECT_EQ(expired.Resume(id), Status::kNotFound);
  EXPECT_EQ(expired.Select("work"), Status::kOk);
}

TEST(SessionProtocolTest, EvictsOldestReleasedRecordButNeverLiveOnes) {
  base::SimpleTestTickClock clock;
  SessionDirectory directory(clock);
  std::vector<std::string> ids;
  for (size_t index = 0; index < 256; ++index) {
    Loopback stream(directory);
    SessionClient client(stream, SessionBuildId());
    ASSERT_EQ(client.Handshake(), Status::kOk);
    if (!index) {
      ASSERT_EQ(client.Create("work"), Status::kOk);
    }
    ASSERT_EQ(client.Select("work"), Status::kOk);
    ids.push_back(client.reconnect_id());
  }
  Loopback next(directory);
  SessionClient replacement(next, SessionBuildId());
  ASSERT_EQ(replacement.Handshake(), Status::kOk);
  EXPECT_EQ(replacement.Select("work"), Status::kFull);
  directory.Release(ids.front(), 1);
  clock.Advance(base::Seconds(1));
  directory.Release(ids.back(), 1);
  EXPECT_EQ(replacement.Select("work"), Status::kOk);

  Loopback retry(directory);
  SessionClient resumed(retry, SessionBuildId());
  ASSERT_EQ(resumed.Handshake(), Status::kOk);
  EXPECT_EQ(resumed.Resume(ids.front()), Status::kNotFound);
  EXPECT_EQ(resumed.Resume(ids.back()), Status::kOk);
}

TEST(SessionProtocolTest, RejectsMalformedOrSubstitutedReconnectIds) {
  const std::string id(32, 'a');
  for (const auto& value :
       {std::string(), std::string(32, 'A'), id + "a", std::string(32, 'b')}) {
    Buffer peer;
    peer.input = Frame("ready\tgallium/15\ttest") + Frame("selected\t" + value);
    SessionClient client(peer, "test");
    ASSERT_EQ(client.Handshake(), Status::kOk);
    EXPECT_EQ(client.Resume(id), Status::kProtocolError);
    EXPECT_TRUE(client.reconnect_id().empty());
    EXPECT_EQ(client.List().error(), Status::kProtocolError);
  }
}

TEST(SessionProtocolTest, SnapshotsOnlyAfterSelectionWithoutAcknowledgments) {
  SessionDirectory directory;
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  EXPECT_FALSE(stream.server.SendSnapshot("{}"));
  EXPECT_EQ(client.ReadSnapshot().error(), Status::kProtocolError);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  ASSERT_EQ(client.Select("work"), Status::kOk);
  EXPECT_EQ(client.List().error(), Status::kProtocolError);
  EXPECT_FALSE(stream.server.SendSnapshot(""));
  EXPECT_FALSE(
      stream.server.SendSnapshot(std::string(kMaxSnapshotBytes + 1, 'x')));
  ASSERT_TRUE(stream.server.SendSnapshot("first"));
  ASSERT_TRUE(stream.server.SendSnapshot("second"));
  stream.DeliverSnapshots();
  EXPECT_EQ(client.ReadSnapshot().value(), "first");
  EXPECT_EQ(client.ReadSnapshot().value(), "second");
  EXPECT_EQ(stream.status, Status::kOk);
}

TEST(SessionProtocolTest, DuplexCommandsOnlyAfterSelection) {
  SessionDirectory directory;
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId());
  constexpr std::string_view reset = R"({"op":"reset","view":2})";
  ASSERT_EQ(client.Handshake(), Status::kOk);
  EXPECT_EQ(client.SendCommand(reset), Status::kProtocolError);
  EXPECT_EQ(stream.server.ReadCommand().error(), Status::kProtocolError);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  ASSERT_EQ(client.Select("work"), Status::kOk);
  ASSERT_TRUE(stream.server.SendSnapshot("{}"));
  stream.DeliverSnapshots();
  EXPECT_EQ(client.SendCommand(""), Status::kProtocolError);
  EXPECT_EQ(client.SendCommand(std::string(kMaxCommandBytes + 1, 'x')),
            Status::kProtocolError);
  ASSERT_EQ(client.SendCommand(reset), Status::kOk);
  ASSERT_EQ(client.SendCommand("second"), Status::kOk);
  EXPECT_EQ(stream.server.ReadCommand().value(), reset);
  EXPECT_EQ(client.ReadSnapshot().value(), "{}");
  EXPECT_EQ(stream.server.ReadCommand().value(), "second");
  EXPECT_EQ(client.ReadSnapshot().error(), Status::kDisconnected);
  EXPECT_EQ(client.SendCommand(reset), Status::kProtocolError);
}

TEST(SessionProtocolTest, FailedWriteDoesNotHideBufferedTerminalMessage) {
  SessionDirectory directory;
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  ASSERT_EQ(client.Create("work"), Status::kOk);
  ASSERT_EQ(client.Select("work"), Status::kOk);
  constexpr std::string_view gone = R"({"kind":"sessionDestroyed"})";
  ASSERT_TRUE(stream.server.SendSnapshot(gone));
  stream.DeliverSnapshots();
  stream.closed = true;
  EXPECT_EQ(client.SendCommand("{}"), Status::kDisconnected);
  EXPECT_EQ(client.SendCommand("{}"), Status::kProtocolError);
  EXPECT_EQ(client.ReadSnapshot().value(), gone);
  EXPECT_EQ(client.ReadSnapshot().error(), Status::kDisconnected);
}

TEST(SessionProtocolTest, RejectsEmptyOversizeAndTruncatedCommands) {
  for (uint32_t length : {0u, 131073u, 12u}) {
    SessionDirectory directory;
    Loopback stream(directory);
    SessionClient client(stream, SessionBuildId());
    ASSERT_EQ(client.Handshake(), Status::kOk);
    ASSERT_EQ(client.Create("work"), Status::kOk);
    ASSERT_EQ(client.Select("work"), Status::kOk);
    auto header = base::U32ToBigEndian(length);
    ASSERT_TRUE(stream.Write(base::as_string_view(header)));
    ASSERT_TRUE(stream.Write("short"));
    EXPECT_EQ(stream.server.ReadCommand().error(),
              length == 12 ? Status::kDisconnected : Status::kProtocolError);
  }
}

TEST(SessionProtocolTest, RejectsOversizedOrTruncatedSnapshots) {
  for (uint32_t length : {0u, 2097153u, 12u}) {
    SessionDirectory directory;
    Loopback stream(directory);
    SessionClient client(stream, SessionBuildId());
    ASSERT_EQ(client.Handshake(), Status::kOk);
    ASSERT_EQ(client.Create("work"), Status::kOk);
    ASSERT_EQ(client.Select("work"), Status::kOk);
    auto header = base::U32ToBigEndian(length);
    stream.input =
        Frame("snapshot") + std::string(base::as_string_view(header)) + "short";
    EXPECT_EQ(client.ReadSnapshot().error(),
              length == 12 ? Status::kDisconnected : Status::kProtocolError);
    if (length != 12) {
      EXPECT_EQ(stream.input, "short");
    }
  }
}

TEST(SessionProtocolTest, RequiresMatchingHandshakeBeforeTraffic) {
  SessionDirectory directory;
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId() == "other" ? "test" : "other");
  EXPECT_EQ(client.Create("early"), Status::kProtocolError);
  EXPECT_EQ(stream.status, Status::kDisconnected);
  EXPECT_EQ(client.Handshake(), Status::kIncompatible);
  EXPECT_EQ(stream.status, Status::kIncompatible);
  EXPECT_EQ(client.Select("late"), Status::kProtocolError);
  EXPECT_EQ(stream.status, Status::kIncompatible);

  Buffer peer;
  peer.input = Frame("create\tearly");
  SessionServer server(peer, "test");
  EXPECT_EQ(server.ServeOne(directory), Status::kProtocolError);
  EXPECT_TRUE(peer.output.empty());
}

TEST(SessionProtocolTest, RejectsOtherVersionAndMalformedRequests) {
  SessionDirectory directory;
  Buffer peer;
  peer.input = Frame("hello\tgallium/14\ttest");
  SessionServer incompatible(peer, "test");
  EXPECT_EQ(incompatible.ServeOne(directory), Status::kIncompatible);
  EXPECT_EQ(peer.output, Frame("incompatible"));
  Buffer old_server;
  old_server.input = Frame("ready\tgallium/14\ttest");
  SessionClient client(old_server, "test");
  EXPECT_EQ(client.Handshake(), Status::kProtocolError);
  EXPECT_EQ(client.Select("late"), Status::kProtocolError);

  for (auto request :
       {"create\t", "create\ta\tb", "select\t\xff", "resume\tbad", "unknown"}) {
    Buffer bad;
    bad.input = Frame("hello\tgallium/15\ttest") + Frame(request);
    SessionServer server(bad, "test");
    ASSERT_EQ(server.ServeOne(directory), Status::kOk);
    EXPECT_EQ(server.ServeOne(directory), Status::kProtocolError);
    EXPECT_EQ(bad.output, Frame("ready\tgallium/15\ttest"));
  }
}

TEST(SessionProtocolTest, LimitsNamesAndDirectory) {
  SessionDirectory directory;
  Loopback stream(directory);
  SessionClient client(stream, SessionBuildId());
  ASSERT_EQ(client.Handshake(), Status::kOk);
  EXPECT_EQ(client.Create(std::string(129, 'a')), Status::kInvalidName);
  EXPECT_EQ(client.Create(" "), Status::kInvalidName);
  EXPECT_EQ(client.Select("a\nb"), Status::kInvalidName);
  for (int index = 0; index < 128; ++index) {
    std::string name = base::NumberToString(index);
    name.resize(128, 'a');
    ASSERT_EQ(client.Create(name), Status::kOk);
  }
  EXPECT_EQ(client.Create("overflow"), Status::kFull);
  auto names = client.List();
  ASSERT_TRUE(names.has_value());
  EXPECT_EQ(names->size(), 128u);
}

TEST(SessionProtocolTest, RejectsInvalidLengthsBeforeReadingBody) {
  for (auto header : {std::string(2, '\0'), std::string("\x80\x01", 2)}) {
    Buffer stream;
    stream.input = header + "untouched";
    SessionClient client(stream, "test");
    EXPECT_EQ(client.Handshake(), Status::kProtocolError);
    EXPECT_EQ(stream.input, "untouched");
  }
}

TEST(SessionProtocolTest, DistinguishesDisconnectFromInvalidReply) {
  Buffer truncated;
  truncated.input = Frame("ready\tgallium/15\ttest");
  truncated.input.pop_back();
  SessionClient disconnected(truncated, "test");
  EXPECT_EQ(disconnected.Handshake(), Status::kDisconnected);

  for (auto reply : {"names\t", "names\ta\ta", "names\t\xff", "created"}) {
    Buffer stream;
    stream.input = Frame("ready\tgallium/15\ttest") + Frame(reply);
    SessionClient client(stream, "test");
    ASSERT_EQ(client.Handshake(), Status::kOk);
    auto result = client.List();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Status::kProtocolError);
    EXPECT_EQ(client.Create("later"), Status::kProtocolError);
    EXPECT_EQ(stream.output, Frame("hello\tgallium/15\ttest") + Frame("list"));
  }
}

}  // namespace
}  // namespace gallium
