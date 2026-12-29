// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include <sys/socket.h>

#include <array>

#include "base/base64.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/unguessable_token.h"
#include "crypto/hash.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "gallium/server/command_turn.h"
#include "gallium/server/image_grants.h"
#include "gallium/server/image_receipt.h"
#include "gallium/server/media_receipt.h"
#include "media/base/clear_media_export.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {
using Input = mojom::ImageInput;
std::shared_ptr<const base::AtomicFlag> Approve(
    const mojom::DisplayDraw& draw) {
  return draw.request == 7 && draw.bytes == 123
             ? std::make_shared<base::AtomicFlag>()
             : nullptr;
}

std::shared_ptr<const base::AtomicFlag> UnexpectedLoad(
    const mojom::DisplayDraw&) {
  ADD_FAILURE();
  return nullptr;
}
TEST(CommandTurnTest, QueuedInputYieldsToPaintAndNeverWaitsForPartialBody) {
  std::array<int, 2> sockets;
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()), 0);
  base::ScopedFD reader(sockets.front()), writer(sockets.back());
  std::string wire;
  for (char command : std::string_view("abcdefghijklmnopqr")) {
    wire.append("\0\0\0\1", 4).push_back(command);
  }
  wire.pop_back();
  ASSERT_EQ(send(writer.get(), wire.data(), wire.size(), 0),
            static_cast<ssize_t>(wire.size()));
  std::string seen;
  auto read_one = [&] {
    std::array<char, 5> frame;
    if (recv(reader.get(), frame.data(), frame.size(), MSG_DONTWAIT) != 5) {
      return false;
    }
    seen.push_back(frame.back());
    return frame.back() != 's';
  };
  ASSERT_TRUE(ReadCommandTurn(reader.get(), read_one));
  EXPECT_EQ(seen, "abcdefgh");
  ASSERT_TRUE(ReadCommandTurn(reader.get(), read_one));
  EXPECT_EQ(seen, "abcdefghijklmnop");
  ASSERT_TRUE(ReadCommandTurn(reader.get(), read_one));
  EXPECT_EQ(seen, "abcdefghijklmnopq");
  ASSERT_EQ(send(writer.get(), "r\0\0\0\1s\0\0\0\1t", 11, 0), 11);
  EXPECT_FALSE(ReadCommandTurn(reader.get(), read_one));
  EXPECT_EQ(seen, "abcdefghijklmnopqrs");
}

TEST(ScrollTest, DelayedOrdinaryHitSurvivesLeaseLossAndStaleWheelCannotCancel) {
  std::deque<base::DictValue> commands;
  for (auto op : {"mouse", "wheel"}) {
    auto ordinary = base::DictValue().Set("op", op).Set("presented", 12);
    EXPECT_EQ(Admit(ordinary, 9, 12, 13, 0), Admission::kRoute);
    commands.push_back(ordinary.Clone());
    commands.push_back(base::DictValue().Set("op", "wheel").Set("seq", 1));
    EXPECT_FALSE(RetireWheels(commands));
    ASSERT_EQ(commands.size(), 1u);
    EXPECT_EQ(commands.front(), ordinary);
    commands.push_front(base::DictValue().Set("op", "wheel").Set("seq", 2));
    EXPECT_TRUE(RetireWheels(commands));
    ASSERT_EQ(commands.size(), 1u);
    EXPECT_EQ(commands.front(), ordinary);
    commands.clear();
  }
  auto late =
      base::DictValue().Set("op", "wheel").Set("epoch", 8).Set("presented", 10);
  EXPECT_EQ(Admit(late, 9, 12, 13, 64), Admission::kDrop);
  EXPECT_EQ(Admit(late, 9, 12, 13, 0), Admission::kDrop);
  EXPECT_EQ(Admit(late, 8, 12, 13, 0), Admission::kCancel);
}

TEST(ScrollTest, LateFlushCannotAuthorizeNewDocumentOnSameWidget) {
  using Result = WheelFence::Result;
  struct Widget {
    base::WeakPtr<Widget> GetWeakPtr() { return weak.GetWeakPtr(); }
    base::WeakPtrFactory<Widget> weak{this};
  } original, replacement;
  InputDrains<Widget> drains;
  WheelFence fence;
  fence.accepted = 1;
  ASSERT_TRUE(fence.Start(5, 1, true));
  ASSERT_TRUE(drains.Begin(&original, fence.tag));
  ASSERT_TRUE(fence.WheelAck(true));
  fence = {};  // Navigation cancels while the flush is in flight.
  auto new_document = [&] {
    return drains.Publish(fence, 0, drains.Allows(&original, fence.tag), false);
  };
  EXPECT_EQ(new_document(), Result::kRevoke);
  EXPECT_FALSE(fence.Flushed(5));
  EXPECT_EQ(new_document(), Result::kRevoke);
  EXPECT_EQ(drains.Publish(fence, 5, false, false), Result::kRevoke);
  EXPECT_FALSE(drains.Begin(&original, 6));

  // A separate widget can grant immediately and settle its own wheel.
  EXPECT_TRUE(drains.Allows(&replacement, 0));
  fence.accepted = 1;
  ASSERT_TRUE(fence.Start(7, 1, true));
  ASSERT_TRUE(drains.Begin(&replacement, fence.tag));
  ASSERT_TRUE(fence.WheelAck(false));
  ASSERT_TRUE(fence.Advance(WheelFence::Phase::kUpdate));
  ASSERT_TRUE(fence.Advance(WheelFence::Phase::kEnd));
  EXPECT_FALSE(fence.Flushed(5));
  ASSERT_TRUE(fence.Flushed(7));
  EXPECT_EQ(drains.Publish(fence, 5, true, false), Result::kHold);
  EXPECT_FALSE(drains.Allows(&replacement, 0));
  EXPECT_EQ(drains.Publish(fence, 7, true, false), Result::kAck);
  EXPECT_TRUE(drains.Allows(&replacement, 0));
  EXPECT_FALSE(drains.Allows(&original, 0));
  original.weak.InvalidateWeakPtrs();
  EXPECT_TRUE(drains.Allows(&original, 0));
}

TEST(ScrollTest, OnlyActuallySentBaselinesSurviveWithinOneEpoch) {
  ScrollGrant grant{{0, 100, 0, 100, 2}, 4, 1, 2, 0};
  auto wheel = base::DictValue()
                   .Set("view", 3)
                   .Set("presented", 15)
                   .Set("claim", 1)
                   .Set("epoch", 4)
                   .Set("window", 2);
  std::deque<SentGrant> sent;
  RememberGrant(sent, 3, 15, grant);
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_TRUE(sent.front().Matches(wheel));
  for (auto key : {"view", "presented", "claim", "epoch", "window"}) {
    auto bad = wheel.Clone();
    bad.Set(key, 999);
    EXPECT_FALSE(sent.front().Matches(bad));
  }
  for (int commit = 16; commit <= 31; ++commit) {
    ++grant.window;
    RememberGrant(sent, 3, commit, grant);
  }
  EXPECT_TRUE(sent.front().Matches(wheel));
  RememberGrant(sent, 3, 32, grant);
  EXPECT_EQ(sent.size(), 17u);
  EXPECT_FALSE(sent.front().Matches(wheel));
  ++grant.epoch;
  RememberGrant(sent, 3, 33, grant);
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_FALSE(sent.front().Matches(wheel));
  RememberGrant(sent, 3, 34, std::nullopt);
  EXPECT_TRUE(sent.empty());
}

TEST(ScrollTest, PublicationRequiresLiveDrainedAndTaggedCapture) {
  using Result = WheelFence::Result;
  using Phase = WheelFence::Phase;
  for (bool consumed : {false, true}) {
    WheelFence queue;
    queue.accepted = 2;
    ASSERT_TRUE(queue.Start(50, 1, true));
    EXPECT_FALSE(queue.Start(51, 2, true));
    EXPECT_EQ(queue.Publication(50, true, consumed), Result::kHold);
    ASSERT_TRUE(queue.WheelAck(consumed));
    if (!consumed) {
      ASSERT_TRUE(queue.Advance(Phase::kUpdate));
      ASSERT_TRUE(queue.Advance(Phase::kEnd));
    }
    EXPECT_EQ(queue.Publication(50, true, consumed), Result::kHold);
    ASSERT_TRUE(queue.Flushed(50));
    EXPECT_EQ(queue.Publication(0, true, consumed), Result::kHold);
    EXPECT_EQ(queue.Publication(49, false, consumed), Result::kHold);
    EXPECT_EQ(queue.Publication(50, true, consumed),
              consumed ? Result::kRevoke : Result::kAck);
    EXPECT_TRUE(queue.Start(51, 2, true));
    EXPECT_EQ(queue.Publication(50, true, false), Result::kHold);
    queue = {};
    EXPECT_FALSE(queue.Flushed(51));
    EXPECT_EQ(queue.Publication(51, false, false), Result::kRevoke);
  }
  int counter = INT_MAX - 1;
  EXPECT_TRUE(Issue(counter));
  EXPECT_FALSE(Issue(counter));
  EXPECT_EQ(counter, INT_MAX);
}

base::DictValue WheelCommand() {
  return base::DictValue()
      .Set("op", "wheel")
      .Set("x", 1)
      .Set("y", 1)
      .Set("view", 3)
      .Set("claim", 1)
      .Set("presented", 15)
      .Set("epoch", 4)
      .Set("window", 2)
      .Set("seq", 1)
      .Set("ahead", -1)
      .Set("dx", 0)
      .Set("dy", 120)
      .Set("mods", 0);
}

TEST(ScrollTest, UnfencedMotionRetiresEachLeaseWithoutCancellingOrdinaryHits) {
  using Result = WheelFence::Result;
  ScrollGrant grant{{0, 100, 0, 100, 2}, 4, 1, 2, 0};
  std::deque<SentGrant> sent;
  std::deque<base::DictValue> commands;
  commands.push_back(base::DictValue().Set("op", "mouse").Set("type", "up"));
  for (int i = 0; i < 18; ++i) {
    commands.push_back(base::DictValue().Set("op", "wheel").Set("dy", -1));
  }
  commands.push_back(WheelCommand());
  WheelFence fence;
  // Loss of the original paint retires sequencing, not the pending release.
  EXPECT_EQ(fence.Publication(0, false, false), Result::kRevoke);
  EXPECT_FALSE(RetireWheels(commands));
  ASSERT_EQ(commands.size(), 19u);
  EXPECT_EQ(*commands.front().FindString("type"), "up");
  commands.pop_front();

  // Regrant before every retained wheel. A key or async scroll can also
  // change pose without changing the paint generation or advancing ACK.
  int commit = 15;
  while (!commands.empty()) {
    ASSERT_TRUE(Issue(grant.epoch));
    RememberGrant(sent, 3, ++commit, grant);
    ASSERT_EQ(sent.size(), 1u);
    const bool unchanged = fence.CanContinue(grant.band, grant.band, false);
    EXPECT_EQ(fence.Publication(0, unchanged, false), Result::kPublish);
    EXPECT_FALSE(fence.CanContinue(grant.band, grant.band, true));
    auto next = grant.band;
    next.y -= *commands.front().FindInt("dy");
    commands.pop_front();
    const bool compatible = fence.CanContinue(grant.band, next, true);
    ASSERT_EQ(fence.Publication(0, compatible, false), Result::kRevoke);
    EXPECT_EQ(fence.ack, 0);
    EXPECT_FALSE(RetireWheels(commands));
    RememberGrant(sent, 3, ++commit, std::nullopt);
    EXPECT_TRUE(sent.empty());
    grant.band = next;
  }
  EXPECT_EQ(grant.band.y, 18);
}

TEST(ScrollTest, PendingMouseUpCanDrainBeforeWheelInjection) {
  ScrollGrant grant{{0, 100, 0, 100, 2}, 4, 1, 2, 0};
  WheelFence fence;
  std::deque<base::DictValue> commands;
  auto wheel = WheelCommand();
  bool idle = false;
  EXPECT_FALSE(fence.Accept(grant, wheel, idle, commands.size()));
  commands.push_back(base::DictValue().Set("op", "mouse").Set("type", "up"));
  ASSERT_TRUE(fence.Accept(grant, wheel, idle, commands.size()));
  commands.push_back(std::move(wheel));
  ASSERT_EQ(*commands.front().FindString("type"), "up");
  EXPECT_EQ(fence.tag, 0u);
  auto still_held = fence;
  EXPECT_FALSE(still_held.Start(10, 1, idle));
  idle = true;  // Release the hit-test barrier and forward the earlier up.
  commands.pop_front();
  const int seq = *commands.front().FindInt("seq");
  ASSERT_TRUE(fence.Start(11, seq, idle));
  EXPECT_FALSE(fence.Start(12, seq, idle));
}

TEST(ScrollTest, OnlyTaggedPostGestureCaptureSettlesEvenWithoutDamage) {
  ScrollGrant grant{{0, 100, 0, 100, 2}, 4, 1, 2, 0};
  auto wheel = WheelCommand();
  WheelFence fence;
  for (auto invalid : {"claim", "seq", "epoch", "mods", "dx", "ahead"}) {
    auto bad = wheel.Clone();
    bad.Set(invalid, 9);
    EXPECT_FALSE(fence.Accept(grant, bad, true, 0));
  }
  EXPECT_TRUE(fence.Accept(grant, wheel, true, 0));
  EXPECT_FALSE(fence.Accept(grant, wheel, true, 0));
  for (int seq = 2; seq <= 17; ++seq) {
    wheel.Set("seq", seq);
    EXPECT_EQ(fence.Accept(grant, wheel, true, 0), seq <= 16);
  }
  ASSERT_TRUE(fence.Start(88, 1, true));
  EXPECT_FALSE(fence.Settle(88));
  using Phase = WheelFence::Phase;
  EXPECT_FALSE(fence.Advance(Phase::kEnd));
  EXPECT_TRUE(fence.Advance(Phase::kWheel));
  EXPECT_FALSE(fence.Settle(88));
  EXPECT_TRUE(fence.Advance(Phase::kUpdate));
  EXPECT_FALSE(fence.Settle(88));
  EXPECT_TRUE(fence.Advance(Phase::kEnd));
  // Browser-side ignored gesture-end ACK is not a renderer queue flush.
  EXPECT_FALSE(fence.Settle(88));
  EXPECT_FALSE(fence.Flushed(87));
  EXPECT_TRUE(fence.Flushed(88));
  EXPECT_FALSE(fence.Flushed(88));
  EXPECT_FALSE(fence.Settle(0));
  EXPECT_FALSE(fence.Settle(87));
  EXPECT_EQ(fence.ack, 0);
  auto moved = grant.band;
  ++moved.y;
  const bool compatible = fence.CanContinue(grant.band, moved, true);
  EXPECT_EQ(fence.Publication(0, compatible, false), WheelFence::Result::kHold);
  EXPECT_EQ(fence.Publication(88, compatible, false), WheelFence::Result::kAck);
  EXPECT_FALSE(fence.Settle(88));
  EXPECT_EQ(fence.ack, 1);
  EXPECT_TRUE(fence.Start(90, 2, true));
  fence = {};  // Consumed / invalidated before generating a gesture.
  EXPECT_FALSE(fence.Settle(90));
  EXPECT_FALSE(fence.Advance(Phase::kWheel));
}

Frame Example() {
  auto state = base::JSONReader::ReadDict(R"({
    "width":40,"height":30,"order":[1],"assets":{},
    "layers":{"1":{"id":1,"geometry":[0,0,40,30,1,0,0,1,0,0,40,30,1],"ops":[]}}
  })",
                                          base::JSON_PARSE_RFC);
  return {1, std::move(*state)};
}

std::string AddAsset(Frame& frame, base::ListValue asset) {
  auto id = base::HexEncodeLower(crypto::hash::Sha256(*base::WriteJson(asset)));
  frame.state.FindDict("assets")->Set(id, std::move(asset));
  return id;
}

PageResult Replay(const Frame& frame) {
  auto wire = frame.state.Clone();
  base::ListValue layers;
  for (auto [key, layer] : *wire.FindDict("layers")) {
    layers.Append(layer.Clone());
  }
  wire.Set("layers", std::move(layers));
  wire.Set("commit", 1);
  wire.Set("base", 0);
  return RenderStream().Apply(*base::WriteJson(wire));
}

class ComposeTest : public testing::Test {
 protected:
  const base::UnguessableToken token = base::UnguessableToken::Create();
  const viz::SurfaceId surface{{1, 2}, {3, 4, token}};
  const viz::SurfaceId main{{1, 1}, {1, 1, token}};
  const viz::SurfaceId leaf{{1, 3}, {1, 1, token}};
  Frame root = Example();
  Frame child = Example();

  bool Rejected() {
    return Compose(main, root, {{1, surface}},
                   {{surface, {main, &child, {}, 40, 30}}})
        ->state.contains("error");
  }
};

std::string AddStatic(Frame& frame,
                      const viz::SurfaceId& surface,
                      char fill = 'a',
                      int edge = 128) {
  auto id = AddAsset(
      frame,
      base::ListValue().Append("static").Append(edge).Append(edge).Append(
          base::Base64Encode(std::string(edge * edge * 4, fill))));
  frame.state.FindListByDottedPath("layers.1.ops")
      ->Append(base::ListValue()
                   .Append("image")
                   .Append(0)
                   .Append(0)
                   .Append(1)
                   .Append(1)
                   .Append(id)
                   .Append(0)
                   .Append(0)
                   .Append(edge)
                   .Append(edge)
                   .Append(1)
                   .Append(0)
                   .Append(true)
                   .Append(false));
  EXPECT_TRUE(ValidCapture(frame.state, 0));
  frame.PinImages({surface, base::UnguessableToken::Create(),
                   base::UnguessableToken::Create()});
  return id;
}

TEST_F(ComposeTest, BudgetPlaceholderOnlyDeniesOverlappingReadableDraws) {
  for (int gray : {2, 3}) {
    auto frame = Example();
    const auto id = AddStatic(frame, main, 'a', 1);
    auto& ops = *frame.state.FindListByDottedPath("layers.1.ops");
    std::vector<mojom::DisplayDrawPtr> draws;
    for (int x = 0; x < 3; ++x) {
      if (x) {
        ops.Append(ops.front().Clone());
        ops.back().GetList()[1] = base::Value(x);
      }
      draws.push_back(mojom::DisplayDraw::New(
          x, 7, 123, 19, 400, 400, 0, 0, 400, 400, Input::kBasicPng, nullptr));
    }
    ops.Append(base::ListValue()
                   .Append("budget-image")
                   .Append(gray)
                   .Append(0)
                   .Append(1)
                   .Append(1));
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    ASSERT_TRUE(frame.AdmitDraws(draws, Approve));
    EXPECT_TRUE(frame.images.contains(id));
    EXPECT_EQ(frame.state.FindDict("assets")->size(), 1u);
    EXPECT_EQ(ops[0].GetList()[0], "image");
    EXPECT_EQ(ops[1].GetList()[0], "image");
    EXPECT_EQ(ops[2].GetList()[0], gray == 2 ? "protected-image" : "image");
    EXPECT_EQ(ops[3].GetList()[0], "budget-image");
  }
}

TEST_F(ComposeTest, ReadableCoverageIsFinalAndPerDraw) {
  const auto original = AddStatic(root, main, 'a', 4);
  auto& ops = *root.state.FindListByDottedPath("layers.1.ops");
  auto image = ops.front().Clone();
  image.GetList()[3] = base::Value(4);
  image.GetList()[4] = base::Value(4);
  ops.clear();
  auto append = [&](const char* command) {
    ops.Append(*base::JSONReader::Read(command, base::JSON_PARSE_RFC));
  };
  append(R"(["save"])");
  append(R"(["matrix",1,0,0,1,2,3])");
  append(R"(["clip",1,0,3,4,false])");
  ops.Append(image.Clone());
  append(R"(["restore"])");
  image.GetList()[1] = base::Value(12);
  ops.Append(std::move(image));
  append(R"(["rect",4,3,1,4,"FF0000FF",false])");
  append(R"(["rect",5,3,1,4,"800000FF",false])");
  ASSERT_TRUE(ValidCapture(root.state, 0));
  std::vector<mojom::DisplayDrawPtr> draws;
  for (int index : {3, 5}) {
    draws.push_back(mojom::DisplayDraw::New(index, 7, 123, 19, 8, 4,
                                            index == 3 ? 0 : 4, 0, 4, 4,
                                            Input::kBasicPng, nullptr));
  }
  ASSERT_TRUE(root.AdmitDraws(draws, Approve));
  const auto& masked = ops[3].GetList()[5].GetString();
  EXPECT_NE(masked, original);
  EXPECT_EQ(ops[5].GetList()[5], original);
  EXPECT_EQ(root.images.size(), 2u);
  EXPECT_TRUE(root.images.at(original).back().back().crop ==
              gfx::Rect(4, 0, 4, 4));
  EXPECT_TRUE(root.images.at(masked).back().back().crop ==
              gfx::Rect(0, 0, 4, 4));
  const auto& body = *root.state.FindDict("assets")->FindList(masked);
  std::string row =
      std::string(4, '\0') + "aaaa" + std::string(4, '\0') + "aaaa";
  EXPECT_EQ(body[3], base::Base64Encode(row + row + row + row));
}

TEST_F(ComposeTest, ReadableClipThenOpaqueLinearRect) {
  for (const char* variant : {"opaque", "stop", "alpha", "tile", "group"}) {
    SCOPED_TRACE(variant);
    const std::string_view mode = variant;
    auto frame = Example();
    const auto original = AddStatic(frame, main, 'a', 4);
    auto& ops = *frame.state.FindListByDottedPath("layers.1.ops");
    auto image = ops.front().Clone();
    image.GetList()[3] = base::Value(4);
    image.GetList()[4] = base::Value(4);
    ops.clear();
    auto append = [&](const char* command) {
      ops.Append(*base::JSONReader::Read(command, base::JSON_PARSE_RFC));
    };
    append(R"(["matrix",1,0,0,1,2,3])");
    append(R"(["save"])");
    append(R"(["clip",1,1,3,2,true])");
    ops.Append(std::move(image));
    append(R"(["restore"])");
    if (mode == "group") {
      append(R"(["layer",0.5,3])");
    }
    append(R"(["linear",2,1,3,1,0,0,1,0,0,false,
              [[0,1,0,0,1],[0.5,1,0,0,1],[0.5,0,0,1,1],[1,0,0,1,1]],
              1,true,true,[3,0,0,1,2,1]])");
    auto& gradient = ops.back().GetList();
    if (mode == "stop") {
      gradient[11].GetList()[1].GetList().back() = base::Value(0.5);
    } else if (mode == "alpha") {
      gradient[12] = base::Value(0.5);
    } else if (mode == "tile") {
      gradient[9] = base::Value(3);
    } else if (mode == "group") {
      append(R"(["restore"])");
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(3, 7, 123, 19, 4, 4, 0, 0, 4, 4,
                                            Input::kCorsPng, nullptr));
    ASSERT_TRUE(frame.AdmitDraws(draws, Approve));
    const auto& assets = *frame.state.FindDict("assets");
    EXPECT_FALSE(assets.contains(original));
    EXPECT_FALSE(frame.images.contains(original));
    if (mode != "opaque") {
      EXPECT_EQ(ops[3].GetList()[0], "protected-image");
      EXPECT_TRUE(assets.empty());
      EXPECT_TRUE(frame.images.empty());
      continue;
    }
    const auto& id = ops[3].GetList()[5].GetString();
    ASSERT_EQ(assets.size(), 1u);
    EXPECT_TRUE(frame.images.contains(id));
    const auto& body = *assets.FindList(id);
    std::string expected(64, '\0');
    expected.replace(20, 4, 4, 'a');
    expected.replace(36, 12, 12, 'a');
    EXPECT_EQ(body[3], base::Base64Encode(expected));
    EXPECT_EQ(
        id, base::HexEncodeLower(crypto::hash::Sha256(*base::WriteJson(body))));
  }
}

TEST_F(ComposeTest, InlineCoverageIsPerDrawAndNeverGranted) {
  const std::string row("cliphidemildrgb\0", 16);
  auto original = AddAsset(
      root, base::ListValue().Append("image").Append(4).Append(1).Append(
                base::Base64Encode(row)));
  auto& ops = *root.state.FindListByDottedPath("layers.1.ops");
  auto append = [&](const char* command) {
    ops.Append(*base::JSONReader::Read(command, base::JSON_PARSE_RFC));
  };
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(4)
                  .Append(1)
                  .Append(original)
                  .Append(0)
                  .Append(0)
                  .Append(4)
                  .Append(1)
                  .Append(1)
                  .Append(0)
                  .Append(true)
                  .Append(false);
  append(R"(["save"])");
  append(R"(["clip",1,0,3,1,false])");
  ops.Append(draw.Clone());
  append(R"(["restore"])");
  append(R"(["rect",2,0,1,1,"80000000",false])");
  append(R"(["save"])");
  append(R"(["clip",1,0,1,1,false])");
  append(R"(["rect",1,0,1,1,"FFFFFFFF",true])");
  auto path =
      AddAsset(root, std::move(*base::JSONReader::ReadList(
                         R"(["path",[["M",0,0],["L",4,0],["L",4,1],["Z"]]])",
                         base::JSON_PARSE_RFC)));
  ops.Append(base::ListValue()
                 .Append("path")
                 .Append(0)
                 .Append(0)
                 .Append("FF000000")
                 .Append(path));
  append(R"(["restore"])");
  append(R"(["clip",11,0,2,1,false])");
  draw[1] = base::Value(10);
  ops.Append(std::move(draw));
  ASSERT_TRUE(ValidCapture(root.state, 0));
  std::vector<mojom::DisplayDrawPtr> draws;
  draws.push_back(mojom::DisplayDraw::New(2, mojom::kCanvasDraw, 0, 0, 4, 1, 0,
                                          0, 4, 1, Input::kInline, nullptr));
  draws.push_back(mojom::DisplayDraw::New(11, 7, 123, 19, 8, 1, 4, 0, 4, 1,
                                          Input::kBasicGif, nullptr,
                                          mojom::GifFrame::New(1, 3, 10, 0)));
  ImageReceipt receipt(7);
  receipt.Complete(123, Input::kBasicGif);
  ASSERT_TRUE(root.AdmitDraws(draws, [&](const mojom::DisplayDraw& stamp) {
    return receipt.Approve(stamp);
  }));
  ASSERT_EQ(root.gifs.size(), 1u);
  EXPECT_TRUE(root.gifs.front().origin.crop == gfx::Rect(4, 0, 4, 1));
  EXPECT_EQ(root.gifs.front().slot, 11u);
  EXPECT_TRUE(root.images.empty());
  EXPECT_TRUE(root.has_inline_draw);
  auto* assets = root.state.FindDict("assets");
  EXPECT_FALSE(assets->contains(original));
  auto body = [&](size_t index) {
    return assets->FindList(ops[index].GetList()[5].GetString())
        ->back()
        .GetString();
  };
  EXPECT_EQ(body(2), base::Base64Encode(std::string(8, '\0') + "mild" +
                                        std::string(4, '\0')));
  EXPECT_EQ(body(11), base::Base64Encode(std::string(4, '\0') + "hidemild" +
                                         std::string(4, '\0')));
}

TEST_F(ComposeTest, BitmapGlyphNeedsExactNativePlacementAndFinalCoverage) {
  auto run = [&](const char* before, const char* after, bool standalone,
                 int version, bool valid, bool visible) {
    auto frame = Example();
    auto id = AddAsset(
        frame, base::ListValue().Append("image").Append(4).Append(1).Append(
                   base::Base64Encode(std::string("cliphidekeeprgb\0", 16))));
    auto& ops = *frame.state.FindListByDottedPath("layers.1.ops");
    ops.Append(*base::JSONReader::Read(before, base::JSON_PARSE_RFC));
    auto image = base::JSONReader::ReadList(
        R"(["image",0,0,4,1,"",0,0,4,1,1,0,true,false])", base::JSON_PARSE_RFC);
    (*image)[5] = base::Value(id);
    if (!version) {
      image->resize(6);
    }
    ops.Append(std::move(*image));
    ops.Append(*base::JSONReader::Read(after, base::JSON_PARSE_RFC));
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    if (version) {
      draws.push_back(mojom::DisplayDraw::New(
          1, mojom::kBitmapGlyphDraw, 0, version, 7, 1, 0, 0, 4, 1,
          Input::kInline,
          mojom::BitmapGlyphMetrics::New(0.25f, 0.75f, 0, 1, 1, 2)));
    }
    ASSERT_EQ(frame.AdmitDraws(draws, UnexpectedLoad, standalone), valid);
    if (!valid) {
      return;
    }
    auto& assets = *frame.state.FindDict("assets");
    EXPECT_FALSE(assets.contains(id));
    EXPECT_EQ(frame.has_inline_draw, visible);
    ASSERT_EQ(assets.size(), visible ? 1u : 0u);
    if (visible) {
      auto* body = assets.FindList(ops[1].GetList()[5].GetString());
      ASSERT_TRUE(body);
      EXPECT_EQ(body->back(), base::Base64Encode(std::string(8, '\0') + "keep" +
                                                 std::string(4, '\0')));
    }
  };
  constexpr char clip[] = R"(["clip",1,0,3,1,false])";
  constexpr char cover[] = R"(["rect",1,0,1,1,"FFFFFFFF",false])";
  run(clip, cover, true, 1, true, true);
  run(clip, cover, false, 1, true, false);
  run(clip, cover, true, 0, false, false);
  run(clip, cover, true, 2, false, false);
  run(clip, R"(["rect",0,0,4,1,"FFFFFFFF",false])", true, 1, true, false);
  run(R"(["matrix",1,0,0,1,1,0])", cover, true, 1, true, false);
  run(R"(["layer",1,3])", R"(["restore"])", true, 1, true, false);
}

TEST_F(ComposeTest, InlineDeniedWithoutCanonicalRootProof) {
  auto run = [&](int purpose, bool standalone, const char* after, int mode,
                 bool valid) {
    auto frame = Example();
    auto id = AddAsset(
        frame, base::ListValue().Append("image").Append(1).Append(1).Append(
                   "AQID/w=="));
    auto& ops = *frame.state.FindListByDottedPath("layers.1.ops");
    ops.Append(base::ListValue()
                   .Append("image")
                   .Append(0)
                   .Append(0)
                   .Append(1)
                   .Append(1)
                   .Append(id)
                   .Append(0)
                   .Append(0)
                   .Append(1)
                   .Append(1)
                   .Append(1)
                   .Append(mode)
                   .Append(true)
                   .Append(false));
    if (after) {
      ops.Append(*base::JSONReader::Read(after, base::JSON_PARSE_RFC));
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    if (purpose) {
      draws.push_back(mojom::DisplayDraw::New(0, purpose, 0, 0, 1, 1, 0, 0, 1,
                                              1, Input::kInline, nullptr));
    }
    ASSERT_EQ(frame.AdmitDraws(draws, UnexpectedLoad, standalone), valid);
    if (valid) {
      EXPECT_FALSE(frame.has_inline_draw);
      EXPECT_TRUE(frame.state.FindDict("assets")->empty());
      EXPECT_EQ(ops.front().GetList()[0], "protected-image");
    }
  };
  run(0, true, nullptr, 0, false);
  run(-1, true, nullptr, 0, false);
  run(-3, true, nullptr, 0, false);  // Legacy animation purpose, no receipt.
  run(mojom::kCanvasDraw, true, nullptr, 3, false);
  run(mojom::kCanvasDraw, false, nullptr, 0, true);
  run(mojom::kCanvasDraw, true, R"(["rect",0,0,1,1,"FFFFFFFF",true])", 0, true);
  run(mojom::kCanvasDraw, true, R"(["matrix",2,0,0,2,0,0])", 0, true);
}

TEST_F(ComposeTest, GifReceiptSurvivesReselectButNotRevocationAtWrite) {
  ImageReceipt receipt(7);
  std::vector<mojom::DisplayDrawPtr> draws;
  draws.push_back(mojom::DisplayDraw::New(0, 7, 123, 19, 1, 1, 0, 0, 1, 1,
                                          Input::kBasicGif, nullptr,
                                          mojom::GifFrame::New(0, 3, 0, 0)));
  auto admit = [&](bool allowed, bool valid = true) {
    auto frame = std::make_shared<Frame>(Example());
    auto id = AddAsset(
        *frame, base::ListValue().Append("image").Append(1).Append(1).Append(
                    "AQID/w=="));
    frame->state.FindListByDottedPath("layers.1.ops")
        ->Append(base::ListValue()
                     .Append("image")
                     .Append(0)
                     .Append(0)
                     .Append(1)
                     .Append(1)
                     .Append(id)
                     .Append(0)
                     .Append(0)
                     .Append(1)
                     .Append(1)
                     .Append(1)
                     .Append(0)
                     .Append(true)
                     .Append(false));
    EXPECT_EQ(frame->AdmitDraws(draws,
                                [&](const mojom::DisplayDraw& draw) {
                                  return receipt.Approve(draw);
                                }),
              valid);
    if (valid) {
      EXPECT_EQ(frame->has_inline_draw, allowed);
      EXPECT_EQ(frame->state.FindDict("assets")->size(), allowed ? 1u : 0u);
    }
    return frame;
  };
  admit(false);
  receipt.Complete(123, Input::kBasicGif);
  auto& draw = *draws.front();
  draw.request = 8;
  admit(false);
  draw.request = 7;
  draw.bytes = 122;
  admit(false);
  draw.bytes = 123;
  draw.gif->index = 3;
  admit(false, false);
  draw.gif->index = 2;
  draw.gif->dst_x = 1;
  admit(false, false);
  draw.gif->dst_x = 0;
  draw.input = Input::kBasicPng;
  admit(false, false);
  draw.input = Input::kBasicGif;
  ImageGrants grants;
  auto frame = admit(true);
  draw.gif->index = 1;
  auto identical = admit(true);
  EXPECT_EQ(frame->state, identical->state);
  EXPECT_NE(frame->gifs, identical->gifs);
  auto live = ImagePublication::Publish(frame, 1, 0, 10, nullptr);
  auto current = [&](const ImagePublication::Ptr& candidate) {
    return candidate == live;
  };
  int writes = 0;
  auto write = [&](std::string_view) {
    ++writes;
    return true;
  };
  using Result = ImageGrants::Result;
  EXPECT_EQ(grants.Introduce(live, true, "paint", current, write),
            Result::kSent);
  auto old = live;
  live = ImagePublication::Publish(frame, 1, 0, 11, nullptr);
  EXPECT_EQ(grants.Introduce(old, true, "old", current, write),
            Result::kCancelled);
  EXPECT_EQ(grants.Introduce(live, true, "reset", current, write),
            Result::kSent);
  EXPECT_EQ(grants.Introduce(
                live, true, "revoked",
                [&](const ImagePublication::Ptr&) {
                  receipt.Revoke();
                  return true;
                },
                write),
            Result::kCancelled);
  EXPECT_EQ(writes, 2);
  admit(false);
}

TEST_F(ComposeTest, ReadableRequiresExactLiveReceiptThroughHandoff) {
  ImageReceipt receipt(7);
  auto admit = [&](int request, int bytes, Input input, bool expected) {
    auto frame = std::make_shared<Frame>(Example());
    AddStatic(*frame, main, 'a', 1);
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(0, request, bytes, 19, 1, 1, 0, 0,
                                            1, 1, input, nullptr));
    EXPECT_TRUE(frame->AdmitDraws(draws, [&](const mojom::DisplayDraw& draw) {
      return receipt.Approve(draw);
    }));
    EXPECT_EQ(frame->images.size(), expected ? 1u : 0u);
    EXPECT_EQ(frame->state.FindDict("assets")->size(), expected ? 1u : 0u);
    return frame;
  };
  admit(7, 123, Input::kBasicPng, false);
  receipt.Complete(123, Input::kBasicPng);
  admit(8, 123, Input::kBasicPng, false);
  admit(7, 122, Input::kBasicPng, false);
  admit(7, 123, Input::kCorsPng, false);
  admit(7, 123, Input::kBasicJpeg, false);
  admit(7, 123, Input::kOpaqueJpeg, false);
  auto frame = admit(7, 123, Input::kBasicPng, true);
  auto live = ImagePublication::Publish(frame, 1, 2, 10, nullptr);
  auto current = [&](const ImagePublication::Ptr& candidate) {
    return candidate == live;
  };
  ImageGrants grants;
  ImageGrants::Offers offers;
  ASSERT_FALSE(frame->images.empty());
  const auto& id = frame->images.begin()->first;
  ASSERT_TRUE(grants.Pending(offers, id, 1, 1));
  ASSERT_EQ(grants.Introduce(
                live, true, "paint", current,
                [](std::string_view) { return true; }, offers),
            ImageGrants::Result::kSent);
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 10, {offers.at(id)}}.Encode(), live));
  receipt.Revoke();
  EXPECT_EQ(grants.SendImages(current,
                              [](std::string_view) {
                                ADD_FAILURE();
                                return false;
                              }),
            ImageGrants::Result::kCancelled);
  EXPECT_FALSE(grants.Ready());
  receipt.Complete(123, Input::kBasicPng);
  admit(7, 123, Input::kBasicPng, false);
}

TEST_F(ComposeTest, NoReadableFallbackWithoutProof) {
  auto run = [&](const char* after, bool standalone, bool stamped) {
    auto frame = Example();
    AddStatic(frame, main, 'a', 1);
    auto& ops = *frame.state.FindListByDottedPath("layers.1.ops");
    if (after) {
      ops.Append(*base::JSONReader::Read(after, base::JSON_PARSE_RFC));
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    if (stamped) {
      draws.push_back(mojom::DisplayDraw::New(0, 7, 123, 1, 1, 1, 0, 0, 1, 1,
                                              Input::kBasicPng, nullptr));
    }
    ASSERT_EQ(frame.AdmitDraws(draws, Approve, standalone), stamped);
    if (stamped) {
      EXPECT_TRUE(frame.images.empty());
      EXPECT_TRUE(frame.state.FindDict("assets")->empty());
      EXPECT_EQ(ops.front().GetList()[0], "protected-image");
    }
  };
  run(nullptr, true, false);
  run(nullptr, false, true);
  run(R"(["rect",0,0,1,1,"FF000000",false])", true, true);
  run(R"(["rect",0.5,0,1,1,"FF000000",true])", true, true);
  run(R"(["matrix",2,0,0,2,0,0])", true, true);
}

TEST_F(ComposeTest, DisplayRequiresLiveLoadAndUnoccludedExactCrop) {
  auto run = [&](bool approved, const char* before, const char* after,
                 bool visible) {
    Frame frame = Example();
    auto* ops = frame.state.FindListByDottedPath("layers.1.ops");
    if (before) {
      ops->Append(*base::JSONReader::Read(before, base::JSON_PARSE_RFC));
    }
    auto id = AddStatic(frame, main, 'a', 1);
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(before ? 1 : 0, 7, 123, 9, 2, 1, 1,
                                            0, 1, 1, Input::kOpaqueJpeg,
                                            nullptr));
    if (after) {
      ops->Append(*base::JSONReader::Read(after, base::JSON_PARSE_RFC));
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    ASSERT_TRUE(frame.AdmitDraws(draws, [&](const mojom::DisplayDraw& draw) {
      return draw.input == Input::kOpaqueJpeg && approved ? Approve(draw)
                                                          : nullptr;
    }));
    EXPECT_EQ(frame.state.FindDict("assets")->contains(id), visible);
    EXPECT_EQ(frame.images.contains(id), visible);
    if (visible) {
      EXPECT_TRUE(frame.images.at(id).back().back().crop ==
                  gfx::Rect(1, 0, 1, 1));
      EXPECT_EQ(frame.images.at(id).back().back().request, 7);
    } else {
      EXPECT_EQ((*ops)[before ? 1 : 0].GetList()[0], "protected-image");
    }
  };
  run(true, nullptr, nullptr, true);
  run(false, nullptr, nullptr, false);
  run(true, R"(["clip",1,0,10,10,false])", nullptr, false);
  run(true, R"(["matrix",2,0,0,2,0,0])", nullptr, false);
  run(true, R"(["matrix",1,0,0,1,40,0])", nullptr, false);
  run(true, nullptr, R"(["rect",0,0,1,1,"FF000000",false])", false);
  run(true, nullptr, R"(["rect",1,0,1,1,"FF000000",false])", true);
}

TEST_F(ComposeTest, DisplayChecksTranslatedPathHullAndRestoredClips) {
  auto run = [&](int origin, bool restore, bool visible) {
    Frame frame = Example();
    auto* ops = frame.state.FindListByDottedPath("layers.1.ops");
    auto path =
        AddAsset(frame, std::move(*base::JSONReader::ReadList(
                            R"(["path",[["M",5,0],["K",0,1,5,2,0.75],["Z"]]])",
                            base::JSON_PARSE_RFC)));
    ops->Append(base::ListValue().Append("save"));
    ops->Append(base::ListValue()
                    .Append("clipPath")
                    .Append(path)
                    .Append(false)
                    .Append(true));
    ops->Append(base::ListValue().Append("restore"));
    const auto index = ops->size() - (restore ? 0 : 1);
    const auto id = AddStatic(frame, main, 'a', 1);
    if (!restore) {
      std::swap((*ops)[index], (*ops)[index + 1]);
    }
    ops->Append(*base::JSONReader::Read(R"(["matrix",1,0,0,1,-5,0])",
                                        base::JSON_PARSE_RFC));
    ops->Append(base::ListValue()
                    .Append("path")
                    .Append(origin)
                    .Append(0)
                    .Append("FF000000")
                    .Append(path));
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(index, 7, 123, 9, 1, 1, 0, 0, 1, 1,
                                            Input::kOpaqueJpeg, nullptr));
    ASSERT_TRUE(frame.AdmitDraws(draws, Approve));
    EXPECT_EQ(frame.images.contains(id), visible);
  };
  run(10, true, true);
  run(10, false, false);
  run(5, true, false);
  run(7, true, false);
}

TEST_F(ComposeTest, DisplayRejectsInfluenceAfterDraw) {
  auto run = [&](const char* paint, bool separate_layer, bool visible) {
    SCOPED_TRACE(paint);
    Frame frame = Example();
    const auto id = AddStatic(frame, main, 'a', 1);
    auto* layers = frame.state.FindDict("layers");
    auto* layer = layers->FindDict("1");
    if (separate_layer) {
      auto next = layer->Clone();
      next.Set("id", 2);
      next.Set("ops", base::ListValue());
      layers->Set("2", std::move(next));
      frame.state.FindList("order")->Append(2);
      layer = layers->FindDict("2");
    }
    auto ops = base::JSONReader::ReadList(paint, base::JSON_PARSE_RFC);
    ASSERT_TRUE(ops);
    for (auto& item : *ops) {
      auto& op = item.GetList();
      if (op[0] == "shadow" || op[0] == "shape") {
        auto path = base::JSONReader::ReadList(
            R"(["path",[["M",5,0],["L",6,0],["L",6,1],["Z"]]])",
            base::JSON_PARSE_RFC);
        op[1] = base::Value(AddAsset(frame, std::move(*path)));
      }
      layer->FindList("ops")->Append(std::move(item));
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(0, 7, 123, 9, 1, 1, 0, 0, 1, 1,
                                            Input::kOpaqueJpeg, nullptr));
    ASSERT_TRUE(frame.AdmitDraws(draws, Approve));
    EXPECT_EQ(frame.images.contains(id), visible);
  };
  run(R"([["layer",1,3],["rect",10,0,1,1,"FF000000",true],["layer",1,6],
         ["rect",10,0,1,1,"FF000000",true],["restore"],["restore"]])",
      false, true);
  run(R"([["layer",1,3],["layer",1,6],["rect",0,0,1,1,"FF000000",true],
         ["restore"],["restore"]])",
      false, false);
  run(R"([["layer",1,6],["rect",10,0,1,1,"FF000000",true],["restore"]])", false,
      false);
  run(R"([["layer",1,3],["restore"],["layer",1,6],["restore"]])", false, false);
  run(R"([["save"],["clip",10,0,1,1,true],["matrix",0.9,0,0,0.9,0,0],
         ["rect",0,0,1,1,"FF000000",true],["restore"]])",
      false, true);
  run(R"([["save"],["clip",10,0,1,1,true],["restore"],
         ["rect",0,0,1,1,"FF000000",true]])",
      false, false);
  run(R"([["shadow","","FF000000",4]])", false, false);
  run(R"([["invert"],["restore"]])", false, false);
  run(R"([["shape","","FF000000",1,1,0,0,4,3,true]])", false, false);
  run(R"([["rect",10,0,1,1,"FF000000",true]])", true, true);
  run(R"([["rect",0,0,1,1,"FF000000",true]])", true, false);
}

TEST_F(ComposeTest, ReflowChecksEveryLaterBannerDraw) {
  auto run = [&](int height, int shift, const char* paint, bool visible) {
    SCOPED_TRACE(paint);
    Frame frame = Example();
    frame.state.Set("width", 1584);
    frame.state.Set("height", height);
    auto& geometry = *frame.state.FindListByDottedPath("layers.1.geometry");
    geometry[2] = base::Value(1584);
    geometry[10] = base::Value(1584);
    geometry[3] = base::Value(height);
    geometry[11] = base::Value(4436);
    auto* ops = frame.state.FindListByDottedPath("layers.1.ops");
    const auto id = AddStatic(frame, main, 'a', 4);
    auto& image = ops->front().GetList();
    image[1] = base::Value(53);
    image[2] = base::Value(324 + shift);
    image[3] = base::Value(4);
    image[4] = base::Value(4);
    auto later = base::JSONReader::ReadList(paint, base::JSON_PARSE_RFC);
    ASSERT_TRUE(later);
    for (auto& item : *later) {
      auto& op = item.GetList();
      if (op[0] == "shadow" || op[0] == "shape") {
        auto path = base::JSONReader::ReadList(
            R"(["path",[["M",53,797],["L",57,797],["L",57,801],["Z"]]])",
            base::JSON_PARSE_RFC);
        op[1] = base::Value(AddAsset(frame, std::move(*path)));
      }
      ops->Append(std::move(item));
    }
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(0, 7, 123, 9, 6, 6, 0, 0, 6, 6,
                                            Input::kOpaqueWebp, nullptr));
    bool approved = false;
    ASSERT_TRUE(frame.AdmitDraws(draws, [&](const mojom::DisplayDraw& draw) {
      approved = draw.input == Input::kOpaqueWebp;
      return approved ? Approve(draw) : nullptr;
    }));
    EXPECT_TRUE(approved);
    EXPECT_EQ(frame.images.contains(id), visible);
    EXPECT_EQ(frame.state.FindDict("assets")->contains(id), visible);
    EXPECT_EQ(ops->front().GetList()[0], visible ? "image" : "protected-image");
  };
  constexpr char banner[] = R"([
    ["missing-glyph",1266.671875,310,20,19],
    ["matrix",1,0,0,1,0,-473],
    ["shape","","FF000000",1,3,0,0,4,3,true],
    ["save"],["clip",430,603,28,28,true],["matrix",1.1,0,0,1.1,0,0],
    ["linearOval",0,0,21,21,0,0,1,0,0,true,[[0,1,0,0,1],[1,0,0,1,1]],
     1,true,false,[20,0,0,20,0,0]],["restore"],
    ["shadow","","FF000000",1]])";
  run(606, 0, "[]", true);
  run(606, 473, banner, false);
  run(1086, 473, banner, true);
  run(1086, 473, R"([["missing-glyph",56.75,797,20,19]])", false);
  run(1086, 473, R"([["missing-glyph",58.25,797,20,19]])", false);
  run(1086, 473, R"([["matrix",1.1,0,0,1.1,0,0],
      ["missing-glyph",1266.671875,310,20,19]])",
      false);
  run(1086, 473, R"([["shape","","FF000000",1,3,0,0,4,3,true]])", false);
  run(1086, 473, R"([["matrix",1,0,0,1,16,0],
      ["shape","","FF000000",1,3,0,0,4,3,true]])",
      false);
  run(1086, 473, R"([["matrix",1,0,0,1,100,0],
      ["shape","","FF000000",1,3,0,0,5,3,true]])",
      false);
  run(1086, 473, R"([["shadow","","FF000000",1]])", false);
  run(1086, 473, R"([["matrix",1,0,0,1,6,0],["shadow","","FF000000",1]])",
      false);
  run(1086, 473, R"([["matrix",1,0,0,1,100,0],["shadow","","FF000000",2]])",
      false);
  run(1086, 473, R"([["clip",56,797,28,28,true],
      ["linearOval",53,797,4,4,0,0,1,0,0,true,[[0,1,0,0,1],[1,0,0,1,1]],
       1,true,false,[20,0,0,20,0,0]]])",
      false);
  run(1086, 473, R"([["save"],["clip",0,0,28,28,true],["restore"],
      ["linearOval",53,797,4,4,0,0,1,0,0,true,[[0,1,0,0,1],[1,0,0,1,1]],
       1,true,false,[20,0,0,20,0,0]]])",
      false);
}

TEST_F(ComposeTest, WebpRequiresFullAspectPreservingReduction) {
  auto run = [&](int width, int height, int crop, bool valid) {
    Frame frame = Example();
    AddStatic(frame, main, 'a', 4);
    auto& op =
        frame.state.FindListByDottedPath("layers.1.ops")->front().GetList();
    op[3] = base::Value(4);
    op[4] = base::Value(4);
    ASSERT_TRUE(ValidCapture(frame.state, 0));
    std::vector<mojom::DisplayDrawPtr> draws;
    draws.push_back(mojom::DisplayDraw::New(0, 7, 123, 9, width, height, 0, 0,
                                            crop, height, Input::kOpaqueWebp,
                                            nullptr));
    EXPECT_EQ(frame.AdmitDraws(draws, Approve), valid);
  };
  run(6, 6, 6, true);
  run(7, 6, 6, false);
  run(7, 5, 7, false);
  run(4, 4, 4, false);
  run(8, 8, 8, false);
}

TEST_F(ComposeTest, EqualBodiesKeepOnlyFinalApprovedSources) {
  Frame sibling = Example();
  const auto id = AddStatic(child, surface);
  ASSERT_EQ(id, AddStatic(sibling, leaf));
  auto* layers = root.state.FindDict("layers");
  layers->Set("2", layers->FindDict("1")->Clone().Set("id", 2));
  root.state.FindList("order")->Insert(root.state.FindList("order")->begin(),
                                       base::Value(2));
  root.PinImages({main, token, token});
  auto compose = [&] {
    return Compose(main, root, {{1, surface}, {2, leaf}},
                   {{surface, {main, &child, {}, 40, 30}},
                    {leaf, {main, &sibling, {}, 40, 30}}});
  };
  auto both = compose();
  ASSERT_EQ(both->images.size(), 1u);
  EXPECT_EQ(both->images.at(id), (ImageSources{{root.origin, child.origin},
                                               {root.origin, sibling.origin}}));
  auto prior = ImagePublication::Publish(both, 1, 1, 1, nullptr);
  child.state.FindListByDottedPath("layers.1.ops")
      ->Append(base::ListValue()
                   .Append("budget-image")
                   .Append(0)
                   .Append(0)
                   .Append(1)
                   .Append(1));
  auto omitted = compose();
  ASSERT_EQ(omitted->images.size(), 1u);
  EXPECT_EQ(omitted->images.at(id),
            (ImageSources{{root.origin, sibling.origin}}));
  auto next = ImagePublication::Publish(omitted, 1, 1, 2, prior);
  EXPECT_NE(next->sources.at(id), prior->sources.at(id));
  sibling.origin.surface = surface;
  EXPECT_TRUE(compose()->state.contains("error"));
}

TEST_F(ComposeTest, StaticGrantRequiresSuccessfulCurrentHandoff) {
  const auto id = AddStatic(child, surface);
  auto frame = std::make_shared<Frame>(std::move(child));
  auto first = ImagePublication::Publish(frame, 1, 2, 10, nullptr);
  auto live = first;
  auto current = [&](const ImagePublication::Ptr& candidate) {
    return candidate == live;
  };
  int writes = 0;
  auto write = [&](std::string_view) {
    ++writes;
    return true;
  };
  auto fail = [](std::string_view) { return false; };
  using Result = ImageGrants::Result;
  ImageGrants grants;
  ImageGrants::Offers offers;
  ASSERT_TRUE(grants.Pending(offers, id, 512, 512));
  EXPECT_EQ(grants.SendImages(current, write), Result::kCancelled);
  EXPECT_EQ(grants.Introduce(first, true, "paint", current, fail, offers),
            Result::kFailed);
  EXPECT_FALSE(grants.sent);
  EXPECT_EQ(grants.Introduce(
                first, true, "paint", current,
                [&](std::string_view) {
                  live.reset();
                  return true;
                },
                offers),
            Result::kCancelled);
  EXPECT_FALSE(grants.sent);
  EXPECT_EQ(grants.Introduce(first, true, "paint", current, write, offers),
            Result::kCancelled);
  EXPECT_EQ(writes, 0);
  live = first;
  ASSERT_EQ(grants.Introduce(first, true, "paint", current, write, offers),
            Result::kSent);
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 10, {offers.at(id)}}.Encode(), live));
  EXPECT_EQ(grants.SendImages(current, fail), Result::kFailed);
  EXPECT_EQ(grants.offsets.at(id), 0u);
  grants.ready.front() = "unlisted";
  EXPECT_EQ(grants.SendImages(current, write), Result::kFailed);
  grants.ready.front() = id;
  EXPECT_EQ(writes, 1);
  ASSERT_EQ(grants.SendImages(current, write), Result::kSent);
  EXPECT_EQ(grants.offsets.at(id), kImageChunkBytes);
  EXPECT_TRUE(grants.Ack(*grants.credit->Encode(), base::TimeTicks::Now()));
  live = ImagePublication::Publish(frame, 1, 2, 11, first);
  ASSERT_EQ(grants.Introduce(live, false, "delta", current, write),
            Result::kSent);
  EXPECT_EQ(grants.generation, 10);
  EXPECT_EQ(grants.offsets.at(id), kImageChunkBytes);
  const auto delta = live;
  auto removed = ImagePublication::Publish(Waiting(), 1, 2, 12, delta);
  auto navigated = std::make_shared<Frame>(Example());
  ASSERT_EQ(AddStatic(*navigated, surface), id);
  for (auto replacement :
       {ImagePublication::Publish(frame, 1, 2, 13,
                                  nullptr),  // other socket/reset
        ImagePublication::Publish(frame, 2, 2, 13, delta),
        ImagePublication::Publish(frame, 1, 0, 13, delta),
        ImagePublication::Publish(frame, 1, 3, 13, delta),
        ImagePublication::Publish(frame, 1, 2, 13, removed),
        ImagePublication::Publish(navigated, 1, 2, 13, delta)}) {
    live = replacement;
    EXPECT_EQ(grants.SendImages(current, write), Result::kCancelled);
    EXPECT_FALSE(grants.CanContinue(*live));
  }
  EXPECT_EQ(writes, 3);
  offers.clear();
  ASSERT_TRUE(grants.Pending(offers, id, 512, 512));
  ASSERT_EQ(grants.Introduce(live, true, "reset", current, write, offers),
            Result::kSent);
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 13, {offers.at(id)}}.Encode(), live));
  EXPECT_EQ(grants.generation, 13);
  EXPECT_EQ(grants.offsets.at(id), 0u);
  EXPECT_EQ(grants.SendImages(
                current,
                [&](std::string_view) {
                  live.reset();  // disconnect during the non-recallable write
                  return true;
                }),
            Result::kSent);
  EXPECT_EQ(grants.SendImages(current, write), Result::kCancelled);
  EXPECT_EQ(writes, 4);
}

class DemandTest : public ComposeTest {
 protected:
  using Result = ImageGrants::Result;
  ImageGrants grants;
  ImagePublication::Ptr live;
  base::TimeTicks now = base::TimeTicks() + base::Seconds(1);
  std::optional<ImageChunks> batch;

  void Paint(bool baseline) {
    ImageGrants::Offers offers;
    base::DictValue pending;
    for (const auto& [hash, sources] : live->sources) {
      if (baseline || !grants.tokens.contains(hash)) {
        const auto* body =
            live->frame->state.FindDict("assets")->FindList(hash);
        auto asset = grants.Pending(offers, hash, (*body)[1].GetInt(),
                                    (*body)[2].GetInt());
        ASSERT_TRUE(asset && PendingImage::Parse(*asset));
        pending.Set(hash, std::move(*asset));
      }
    }
    auto current = [&](const ImagePublication::Ptr& candidate) {
      return candidate == live;
    };
    ASSERT_EQ(grants.Introduce(
                  live, baseline, *base::WriteJson(pending), current,
                  [](std::string_view) { return true; }, std::move(offers)),
              Result::kSent);
  }

  Result Turn() {
    batch.reset();
    return grants.SendImages(
        [&](const ImagePublication::Ptr& candidate) {
          return candidate == live;
        },
        [&](std::string_view json) {
          batch = ImageChunks::Parse(json);
          return batch.has_value();
        },
        now);
  }
};

TEST_F(DemandTest, OnlySuccessfulLiveOffersCanScheduleAndAdvance) {
  const auto hash = AddStatic(child, surface);
  auto frame = std::make_shared<Frame>(std::move(child));
  live = ImagePublication::Publish(frame, 1, 0, 10, nullptr);
  ImageGrants::Offers offers;
  auto asset = grants.Pending(offers, hash, 128, 128);
  ASSERT_TRUE(asset);
  const auto unsent = offers.at(hash);
  auto current = [&](const ImagePublication::Ptr& candidate) {
    return candidate == live;
  };
  auto fail = [](std::string_view) { return false; };
  EXPECT_EQ(grants.Introduce(live, true, *base::WriteJson(*asset), current,
                             fail, std::move(offers)),
            Result::kFailed);
  EXPECT_FALSE(grants.sent);
  Paint(true);
  const auto id = grants.tokens.at(hash);
  EXPECT_NE(id, unsent);
  const auto request = *ImageNeed{1, 10, {id}}.Encode();
  EXPECT_FALSE(grants.Need("{}", live));
  EXPECT_FALSE(grants.Need(
      R"({"op":"need","view":1,"generation":10,"ids":[")" + hash + R"("]})",
      live));
  EXPECT_TRUE(grants.Need(*ImageNeed{2, 10, {id}}.Encode(), live));
  EXPECT_TRUE(grants.Need(*ImageNeed{1, 11, {id}}.Encode(), live));
  EXPECT_TRUE(grants.Need(*ImageNeed{1, 10, {unsent}}.Encode(), live));
  EXPECT_TRUE(grants.Need(request,
                          ImagePublication::Publish(frame, 1, 0, 10, nullptr)));
  EXPECT_TRUE(grants.Need(request, nullptr));
  EXPECT_EQ(Turn(), Result::kCancelled);
  EXPECT_TRUE(grants.offsets.empty());
  live = ImagePublication::Publish(frame, 1, 0, 11, live);
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 10, {unsent, id}}.Encode(), live));
  EXPECT_EQ(Turn(), Result::kCancelled);
  Paint(false);
  ASSERT_TRUE(grants.Need(request, live));
  ASSERT_EQ(grants.ready.size(), 1u);
  int checks = 0;
  EXPECT_EQ(grants.SendImages(
                [&](const ImagePublication::Ptr&) { return ++checks == 1; },
                fail, now),
            Result::kCancelled);
  EXPECT_FALSE(grants.credit);
  EXPECT_EQ(grants.offsets.at(hash), 0u);
  ASSERT_EQ(Turn(), Result::kSent);
  EXPECT_EQ(batch->generation, 10);
  EXPECT_EQ(batch->commit, 11);
  ASSERT_TRUE(batch->chunks.FindString(id));
  EXPECT_EQ(batch->chunks.FindString(id)->size(), kImageChunkBytes);
  auto first = *batch->credit.Encode();
  EXPECT_TRUE(grants.Need(request, live));
  EXPECT_EQ(grants.offsets.at(hash), kImageChunkBytes);
  EXPECT_EQ(Turn(), Result::kCancelled);
  EXPECT_FALSE(grants.Ack(R"({"op":"imageAck","view":1})", now));
  EXPECT_FALSE(grants.Ack(*ImageAck{2, grants.credit->receipt}.Encode(), now));
  ASSERT_TRUE(grants.Ack(first, now));
  EXPECT_FALSE(grants.Ack(first, now));
  ASSERT_EQ(Turn(), Result::kSent);
  EXPECT_NE(*batch->credit.Encode(), first);
  EXPECT_FALSE(grants.Ack(first, now));
  ASSERT_TRUE(grants.Ack(*batch->credit.Encode(), now));
  EXPECT_TRUE(grants.Need(request, live));
  EXPECT_EQ(Turn(), Result::kCancelled);
}

TEST_F(DemandTest, RemovedGrantCannotReturnAndPartialWriteFailsClosed) {
  const auto hash = AddStatic(child, surface);
  auto frame = std::make_shared<Frame>(std::move(child));
  live = ImagePublication::Publish(frame, 1, 1, 10, nullptr);
  Paint(true);
  const auto old = *ImageNeed{1, 10, {grants.tokens.at(hash)}}.Encode();
  ASSERT_TRUE(grants.Need(old, live));
  live = ImagePublication::Publish(std::make_shared<Frame>(Example()), 1, 1, 11,
                                   live);
  Paint(false);
  live = ImagePublication::Publish(frame, 1, 1, 12, live);
  Paint(false);
  ASSERT_TRUE(grants.Need(old, live));
  EXPECT_EQ(Turn(), Result::kCancelled);
  ASSERT_TRUE(
      grants.Need(*ImageNeed{1, 10, {grants.tokens.at(hash)}}.Encode(), live));
  std::string prefix;
  auto partial = [&](std::string_view json) {
    prefix = json.substr(0, 8);
    now += ImageGrants::kTimeout;
    return false;
  };
  EXPECT_EQ(grants.SendImages([](const ImagePublication::Ptr&) { return true; },
                              partial, now),
            Result::kFailed);
  EXPECT_FALSE(prefix.empty());
  EXPECT_FALSE(ImageChunks::Parse(prefix));
  EXPECT_FALSE(grants.credit);
  EXPECT_EQ(grants.offsets.at(hash), 0u);
}

TEST_F(DemandTest, ResetDrainsExactlyOneReceiptWithoutExtendingDeadline) {
  const auto hash = AddStatic(child, surface);
  auto frame = std::make_shared<Frame>(std::move(child));
  live = ImagePublication::Publish(frame, 1, 1, 10, nullptr);
  Paint(true);
  auto old = grants.tokens.at(hash);
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 10, {old}}.Encode(), live));
  ASSERT_EQ(Turn(), Result::kSent);
  auto drain = *batch->credit.Encode();
  grants.Reset();
  live = ImagePublication::Publish(frame, 2, 0, 12, nullptr);
  Paint(true);
  auto fresh = grants.tokens.at(hash);
  EXPECT_NE(fresh, old);
  EXPECT_TRUE(grants.Need(*ImageNeed{2, 12, {old}}.Encode(), live));
  EXPECT_TRUE(grants.offsets.empty());
  ASSERT_TRUE(grants.Need(*ImageNeed{2, 12, {fresh}}.Encode(), live));
  EXPECT_EQ(Turn(), Result::kCancelled);
  ASSERT_TRUE(grants.Ack(drain, now));
  ASSERT_EQ(Turn(), Result::kSent);
  EXPECT_FALSE(grants.Ack(drain, now));
  auto ack = *batch->credit.Encode();
  grants.Reset();
  now += ImageGrants::kTimeout;
  EXPECT_EQ(Turn(), Result::kFailed);
  EXPECT_FALSE(grants.Ack(ack, now));
}

TEST_F(DemandTest, RepeatedCommandsAndPaintPreserveRoundRobin) {
  auto first = AddStatic(child, surface);
  auto second = AddStatic(child, surface, 'b');
  auto frame = std::make_shared<Frame>(std::move(child));
  live = ImagePublication::Publish(frame, 1, 1, 10, nullptr);
  Paint(true);
  auto first_id = grants.tokens.at(first);
  auto second_id = grants.tokens.at(second);
  auto need = *ImageNeed{1, 10, {first_id, second_id}}.Encode();
  for (int commit = 11; commit <= 13; ++commit) {
    ASSERT_TRUE(grants.Need(need, live));
    live = ImagePublication::Publish(frame, 1, 1, commit, live);
    Paint(false);
    ASSERT_EQ(Turn(), Result::kSent);
    EXPECT_EQ(batch->commit, commit);
    EXPECT_TRUE(batch->chunks.contains(commit == 12 ? second_id : first_id));
    ASSERT_TRUE(grants.Ack(*batch->credit.Encode(), now));
  }
  EXPECT_EQ(Turn(), Result::kCancelled);
}

TEST_F(DemandTest, CapDemandAndChunkFanoutIndependently) {
  for (size_t index = 0; index <= kMaxDeliveryIds; ++index) {
    AddStatic(child, surface, static_cast<char>(index), 1);
  }
  live = ImagePublication::Publish(std::make_shared<Frame>(std::move(child)), 1,
                                   1, 10, nullptr);
  Paint(true);
  base::ListValue ids;
  for (const auto& [hash, id] : grants.tokens) {
    ids.Append(id);
  }
  auto need = base::DictValue()
                  .Set("op", "need")
                  .Set("view", 1)
                  .Set("generation", 10)
                  .Set("ids", std::move(ids));
  EXPECT_FALSE(grants.Need(*base::WriteJson(need), live));
  EXPECT_TRUE(grants.ready.empty());
  auto* list = need.FindList("ids");
  const auto last = list->back().GetString();
  list->erase(list->end() - 1);
  ASSERT_TRUE(grants.Need(*base::WriteJson(need), live));
  ASSERT_TRUE(grants.Need(*ImageNeed{1, 10, {last}}.Encode(), live));
  ASSERT_EQ(Turn(), Result::kSent);
  EXPECT_EQ(batch->chunks.size(), kMaxDeliveryIds);
  ASSERT_TRUE(grants.Ack(*batch->credit.Encode(), now));
  ASSERT_EQ(Turn(), Result::kSent);
  EXPECT_EQ(batch->chunks.size(), 1u);
  EXPECT_TRUE(batch->chunks.contains(last));
}

TEST_F(ComposeTest, ScrollStampRejectsStaleWidgetAndReusedSurface) {
  const auto document = base::UnguessableToken::Create();
  EXPECT_TRUE(MatchesStamp(main, document, main, document));
  EXPECT_FALSE(
      MatchesStamp(main, document, main, base::UnguessableToken::Create()));
  EXPECT_FALSE(MatchesStamp(main, document, leaf, document));
  EXPECT_FALSE(MatchesStamp(main, document, {{1, 1}, {2, 1, token}}, document));
  EXPECT_FALSE(MatchesStamp({}, document, {}, document));
}

TEST_F(ComposeTest, RequiresExactLiveSinkAndBothSequences) {
  for (const viz::SurfaceId& other :
       {viz::SurfaceId({1, 3}, {3, 4, token}),
        viz::SurfaceId({1, 2}, {2, 4, token}),
        viz::SurfaceId({1, 2}, {3, 5, token}),
        viz::SurfaceId({1, 2}, {3, 4, base::UnguessableToken::Create()})}) {
    EXPECT_TRUE(Compose(main, root, {{1, other}},
                        {{surface, {main, &child, {}, 40, 30}}})
                    ->state.contains("error"));
  }
  EXPECT_TRUE(Compose(main, root, {{1, surface}}, {})->state.contains("error"));
  EXPECT_TRUE(Compose(main, root, {{2, surface}},
                      {{surface, {main, &child, {}, 40, 30}}})
                  ->state.contains("error"));
  child.state.Set("width", 41);
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, HitRequiresCurrentComposedEdgeAndClippedTransform) {
  auto* geometry = root.state.FindListByDottedPath("layers.1.geometry");
  (*geometry)[4] = base::Value(2);
  (*geometry)[8] = base::Value(10);
  InputSlots slots;
  Compose(main, root, {{1, surface}}, {{surface, {main, &child, {}, 40, 30}}},
          &slots);
  EXPECT_TRUE(AllowsHit(slots, main, surface, {30, 5}, {10, 5}));
  EXPECT_FALSE(AllowsHit(slots, main, surface, {30, 5}, {20, 5}));
  EXPECT_FALSE(AllowsHit(slots, main, surface, {40, 5}, {15, 5}));
  EXPECT_FALSE(AllowsHit(slots, main, surface, {8, 5}, {-1, 5}));
  EXPECT_FALSE(AllowsHit(slots, main, leaf, {30, 5}, {10, 5}));
  EXPECT_FALSE(AllowsHit(slots, leaf, surface, {30, 5}, {10, 5}));
  // A parent overlay hit by Blink wins over a ready child.
  EXPECT_TRUE(AllowsHit(slots, main, main, {30, 5}, {30, 5}));
  Compose(main, root, {{1, surface}}, {{surface, {main, nullptr, {}, 40, 30}}},
          &slots);
  EXPECT_FALSE(AllowsHit(slots, main, surface, {30, 5}, {10, 5}));
  EXPECT_FALSE(AllowsHit(slots, main, main, {30, 5}, {30, 5}));
  EXPECT_TRUE(AllowsHit(slots, main, main, {5, 5}, {5, 5}));
  Compose(main, root, {{1, surface}}, {}, &slots);
  EXPECT_TRUE(slots.empty());
}

TEST_F(ComposeTest, ReplacesOnlySlotPaintAndKeepsIndependentBackdrop) {
  auto* geometry = root.state.FindListByDottedPath("layers.1.geometry");
  (*geometry)[8] = base::Value(12);
  (*geometry)[12] = base::Value(0.5);
  auto* ops = child.state.FindListByDottedPath("layers.1.ops");
  ops->Append(base::ListValue()
                  .Append("rect")
                  .Append(0)
                  .Append(0)
                  .Append(40)
                  .Append(30)
                  .Append("FF00FF00")
                  .Append(false));
  auto result = Compose(main, root, {{1, surface}},
                        {{surface, {main, &child, {}, 40, 30}}});
  ASSERT_FALSE(result->state.contains("error"));
  EXPECT_EQ(*geometry,
            *result->state.FindListByDottedPath("layers.1.geometry"));
  const auto* paint = result->state.FindListByDottedPath("layers.1.ops");
  ASSERT_EQ(8u, paint->size());
  EXPECT_EQ((*ops)[0], (*paint)[5]);
  EXPECT_TRUE(root.state.FindListByDottedPath("layers.1.ops")->empty());
}

TEST(MediaExport, DirectClearOnly) {
  using enum media::DemuxerType;
  EXPECT_TRUE(media::DirectExportSource(kFFmpegDemuxer, true, false));
  EXPECT_FALSE(media::DirectExportSource(kFFmpegDemuxer, true, true));
  EXPECT_FALSE(media::DirectExportSource(kFFmpegDemuxer, false, false));
  EXPECT_FALSE(media::DirectExportSource(std::nullopt, true, false));
  for (auto type : {kChunkDemuxer, kManifestDemuxer, kStreamProviderDemuxer}) {
    EXPECT_FALSE(media::DirectExportSource(type, true, false));
  }
  media::VideoPipelineInfo video;
  video.encryption_type = media::EncryptionType::kClear;
  EXPECT_FALSE(media::ExportDecoderBlocked(video));
  video.has_decrypting_demuxer_stream = true;
  EXPECT_TRUE(media::ExportDecoderBlocked(video));
  media::AudioPipelineInfo audio;
  audio.encryption_type = media::EncryptionType::kClear;
  audio.has_decrypting_demuxer_stream = true;
  EXPECT_TRUE(media::ExportDecoderBlocked(audio));
  video.has_decrypting_demuxer_stream = false;
  video.encryption_type = media::EncryptionType::kEncryptedWithClearLead;
  EXPECT_TRUE(media::ExportDecoderBlocked(video));
  media::VideoFrameMetadata metadata;
  EXPECT_FALSE(media::ExportFrameBlocked(metadata));
  metadata.protected_video = true;
  EXPECT_TRUE(media::ExportFrameBlocked(metadata));
  metadata.protected_video = false;
  metadata.hw_protected = true;
  EXPECT_TRUE(media::ExportFrameBlocked(metadata));
}

TEST(MediaExport, StandaloneRequiresSolePlayingAudioPlayer) {
  MediaPlayers players;
  players.Metadata(0, false, true);
  EXPECT_FALSE(players.Standalone(0, 8, false));
  EXPECT_FALSE(players.Allows({4, 0}, false));
  players.Playing(0, true, false);
  EXPECT_FALSE(players.Standalone(0, -1, false));
  EXPECT_TRUE(players.Standalone(0, 8, false));
  EXPECT_FALSE(players.Standalone(0, 9, false));
  EXPECT_FALSE(players.Standalone(1, 8, false));
  players.Metadata(1, true, true);
  EXPECT_FALSE(players.Standalone(0, 8, false));
  EXPECT_FALSE(players.Allows({4, 1}, false));
  players.Metadata(1, false, false);
  players.Playing(0, false);
  EXPECT_TRUE(players.Standalone(0, 8, true));
  EXPECT_FALSE(players.Standalone(0, 8, false));
  players.Metadata(0, true, true);
  EXPECT_FALSE(players.Standalone(0, 8, true));
  EXPECT_FALSE(players.Allows({4, 0}, false));
  players.Metadata(0, false, false);
  EXPECT_FALSE(players.Standalone(0, 8, true));
}

TEST(MediaExport, DirectReceiptRequiresRenderedBinding) {
  auto notify = [] { return base::BindOnce([] {}); };
  std::shared_ptr<const base::AtomicFlag> held;
  {
    MediaReceipt input(false);
    EXPECT_FALSE(input.Approve(1, 2, notify()));
    input.Complete(34187);
    EXPECT_FALSE(input.Approve(1, 2, {}));
    EXPECT_FALSE(input.Approve(1, 0, notify()));
    held = input.Approve(1, 2, notify());
    ASSERT_TRUE(held);
    EXPECT_FALSE(held->IsSet());
    EXPECT_EQ(input.Approve(1, 2, {}), held);
    EXPECT_FALSE(input.Approve(2, 2, notify()));
    EXPECT_FALSE(input.Approve(1, 3, notify()));
  }
  EXPECT_TRUE(held->IsSet());
  MediaReceipt duplicate(false);
  duplicate.Complete(12);
  held = duplicate.Approve(1, 2, notify());
  ASSERT_TRUE(held);
  duplicate.Revoke();
  EXPECT_TRUE(held->IsSet());
  duplicate.Complete(12);
  EXPECT_FALSE(duplicate.Approve(1, 2, notify()));
  MediaReceipt audio(true);
  audio.Complete(12);
  EXPECT_FALSE(audio.Approve(1, 2, notify()));
}

TEST(MediaExport, StandaloneReceiptVetoAtHandoff) {
  MediaReceipt audio(true);
  audio.Complete(12);
  int notifications = 0;
  auto published = audio.Approve(
      0, 0, base::BindOnce([](int* count) { ++*count; }, &notifications));
  ASSERT_TRUE(published);
  auto queued = audio.Approve(0, 0, {});
  ASSERT_EQ(queued, published);
  int writes = 0;
  auto send = [&](const MediaReceipt::Pin& packet) {
    if (MediaReceipt::StandaloneCurrent(packet, published)) {
      ++writes;
    }
  };
  send(queued);
  EXPECT_EQ(writes, 1);
  writes = 0;
  audio.Revoke();  // Same publication and epoch; UI reset has not run.
  send(queued);
  EXPECT_EQ(writes, 0);
  EXPECT_EQ(notifications, 1);

  MediaReceipt replacement(true);
  replacement.Complete(12);
  published = replacement.Approve(0, 0, {});
  ASSERT_TRUE(published);
  audio.Revoke();
  EXPECT_EQ(notifications, 1);
  send(queued);
  send(nullptr);
  EXPECT_EQ(writes, 0);
  send(published);
  EXPECT_EQ(writes, 1);
}

TEST(MediaExport, CurrentPlayerOnly) {
  MediaPlayers players;
  Video initial{4, 0, 21};
  EXPECT_FALSE(players.Allows(initial, false));
  players.Metadata(0, true, true);
  EXPECT_FALSE(players.Allows({4, 0}, false));
  EXPECT_FALSE(players.Allows(initial, false, false));
  EXPECT_TRUE(players.Allows(initial, false));  // Paused first frame.
  EXPECT_FALSE(players.Allows(initial, true));
  players.Playing(0, true);
  EXPECT_TRUE(players.Allows(initial, true));
  EXPECT_FALSE(players.Allows({4, 0, 22}, true));
  EXPECT_FALSE(players.Allows({4, 0, 22}, false));
  EXPECT_FALSE(players.Allows({5, 0, 21}, true));
  EXPECT_FALSE(players.Allows({5, 0, 21}, false));
  players.Metadata(1, true, true);
  EXPECT_FALSE(players.Allows(initial, false));
  Video next{5, 1, 22};
  EXPECT_FALSE(players.Allows(next, false));
  players.Metadata(0, false, false);
  EXPECT_FALSE(players.Allows(initial, false));
  EXPECT_TRUE(players.Allows(next, false));
  players.Playing(0, true);
  EXPECT_FALSE(players.Allows(next, true));
  players.Playing(1, true);
  players.Playing(1, false);
  EXPECT_FALSE(players.Allows(next, true));
  players = {};
  EXPECT_FALSE(players.Allows(next, false));
}

TEST_F(ComposeTest, SelectedVideoRequiresVisibleNativeResolution) {
  auto* layers = root.state.FindDict("layers");
  auto video = layers->FindDict("1")->Clone();
  video.Set("id", 2);
  const auto id = AddAsset(
      root,
      base::ListValue().Append("image").Append(1).Append(1).Append("AAD//w=="));
  video.FindList("ops")->Append(base::ListValue()
                                    .Append("image")
                                    .Append(0)
                                    .Append(0)
                                    .Append(1)
                                    .Append(1)
                                    .Append(id));
  layers->Set("2", std::move(video));
  root.state.FindList("order")->Append(2);
  Video selected{1, 3, 77};
  auto parse = [&] {
    auto json = *base::WriteJson(root.state);
    auto direct = ParseCapture(1, json, 0, selected);
    for (Video source : {Video{1, 3, 0}, Video{1, 3, mojom::kSegmentVideo}}) {
      auto frame = ParseCapture(1, json, 0, source);
      EXPECT_TRUE(frame);
      if (frame && direct) {
        EXPECT_EQ(frame->video, direct->video.layer ? source : Video());
        EXPECT_EQ(frame->state, direct->state);
      }
    }
    return direct;
  };
  EXPECT_FALSE(ParseCapture(1, *base::WriteJson(root.state), 0, {1, 3, -2}));
  ASSERT_TRUE(parse());
  EXPECT_EQ(parse()->video, selected);
  EXPECT_FALSE(ParseCapture(1, *base::WriteJson(root.state), 0, {1, 3}));
  auto slotted = ParseCapture(1, *base::WriteJson(root.state), 1, selected);
  ASSERT_TRUE(slotted);
  EXPECT_EQ(slotted->video, Video());
  EXPECT_FALSE(base::WriteJson(slotted->state)->contains(id));
  auto& draw = layers->FindDict("2")->FindList("ops")->back().GetList();
  draw[3] = base::Value(2);
  EXPECT_EQ(parse()->video, Video());
  draw[3] = base::Value(1);
  draw[1] = base::Value(-1);
  EXPECT_EQ(parse()->video, Video());
  draw[1] = base::Value(0);
  auto cover = layers->FindDict("1")->Clone();
  cover.Set("id", 3);
  cover.FindList("ops")->Append(base::ListValue()
                                    .Append("rect")
                                    .Append(0)
                                    .Append(0)
                                    .Append(1)
                                    .Append(1)
                                    .Append("FF000000")
                                    .Append(false));
  layers->Set("3", std::move(cover));
  root.state.FindList("order")->Append(3);
  auto hidden = parse();
  ASSERT_TRUE(hidden);
  EXPECT_EQ(hidden->video, Video());
  EXPECT_FALSE(hidden->state.FindDict("assets")->contains(id));
}

TEST_F(ComposeTest, SharedRawVideoNeedsIndependentDrawProof) {
  auto* layers = root.state.FindDict("layers");
  auto video = layers->FindDict("1")->Clone();
  video.Set("id", 2);
  const auto id = AddAsset(
      root,
      base::ListValue().Append("image").Append(1).Append(1).Append("AAD//w=="));
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(1)
                  .Append(1)
                  .Append(id);
  video.FindList("ops")->Append(draw.Clone());
  layers->Set("2", std::move(video));
  root.state.FindList("order")->Append(2);
  auto parse = [&](Video selected) {
    return ParseCapture(1, *base::WriteJson(root.state), 0, selected);
  };
  EXPECT_FALSE(parse({1, -1, 7}));
  EXPECT_FALSE(parse({2, 0, 7}));
  auto frame = parse({1, 0, 7});
  ASSERT_TRUE(frame);
  auto composed = Compose(main, *frame, {{1, surface}},
                          {{surface, {main, &child, {}, 40, 30}}});
  ASSERT_EQ(composed->video, frame->video);
  auto observer = WithoutVideo(*composed);
  EXPECT_EQ(observer->video, Video());
  EXPECT_FALSE(base::WriteJson(observer->state)->contains(id));
  EXPECT_TRUE(composed->state.FindDict("assets")->contains(id));
  auto* ops = layers->FindDict("1")->FindList("ops");
  ops->Append(std::move(draw));
  auto deny = UnexpectedLoad;
  ASSERT_TRUE(frame = parse({1, 0, 7}));
  EXPECT_FALSE(frame->AdmitDraws({}, deny));
  auto& geometry = *layers->FindListByDottedPath("2.geometry");
  geometry[8] = base::Value(-1);
  ASSERT_TRUE(frame = parse({1, 0, 7}));
  EXPECT_EQ(frame->video, Video());
  EXPECT_FALSE(frame->AdmitDraws({}, deny));

  auto& canvas = ops->back().GetList();
  for (int value : {0, 0, 1, 1, 1, 0}) {
    canvas.Append(value);
  }
  canvas.Append(true);
  canvas.Append(false);
  std::vector<mojom::DisplayDrawPtr> draws;
  draws.push_back(mojom::DisplayDraw::New(0, mojom::kCanvasDraw, 0, 0, 1, 1, 0,
                                          0, 1, 1, Input::kInline, nullptr));
  ASSERT_TRUE(frame = parse({1, 0, 7}));
  ASSERT_TRUE(frame->AdmitDraws(draws, deny));
  EXPECT_TRUE(frame->state.FindDict("assets")->contains(id));
  EXPECT_FALSE(base::WriteJson(*frame->state.FindDictByDottedPath("layers.2"))
                   ->contains(id));
}

TEST_F(ComposeTest, NoUnclaimedCompressedVideoOrStalePublication) {
  auto* layers = root.state.FindDict("layers");
  auto layer = layers->FindDict("1")->Clone();
  layer.Set("id", 2);
  const auto id = AddAsset(root, base::ListValue()
                                     .Append("video-zlib")
                                     .Append(4)
                                     .Append(4)
                                     .Append("eAH7z8Dw/z8FGAAMbB/h"));
  layer.FindList("ops")->Append(base::ListValue()
                                    .Append("image")
                                    .Append(0)
                                    .Append(0)
                                    .Append(4)
                                    .Append(4)
                                    .Append(id));
  layers->Set("2", std::move(layer));
  root.state.FindList("order")->Append(2);
  const auto json = *base::WriteJson(root.state);
  EXPECT_FALSE(ParseCapture(1, json, 0, {}));
  auto frame = ParseCapture(1, json, 0, {1, 3, 7});
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->video.layer, 1);
  auto* geometry = layers->FindListByDottedPath("2.geometry");
  (*geometry)[2] = base::Value(3);
  auto clipped = ParseCapture(1, *base::WriteJson(root.state), 0, {1, 3, 7});
  ASSERT_TRUE(clipped);
  EXPECT_EQ(clipped->video, Video());
  EXPECT_FALSE(base::WriteJson(clipped->state)->contains(id));
  auto controller = ImagePublication::Publish(frame, 1, 2, 3, nullptr);
  auto observer =
      ImagePublication::Publish(WithoutVideo(*frame), 1, 0, 4, nullptr);
  EXPECT_FALSE(base::WriteJson(observer->frame->state)->contains(id));
  ImageGrants grants;
  auto current = [&](const ImagePublication::Ptr& candidate) {
    return candidate == observer;
  };
  EXPECT_EQ(grants.Introduce(controller, true, json, current,
                             [](std::string_view) {
                               ADD_FAILURE();
                               return false;
                             },
                             {}),
            ImageGrants::Result::kCancelled);
}

TEST_F(ComposeTest, MissingMediaRequiresOneWholeRootLayer) {
  auto* ops = child.state.FindListByDottedPath("layers.1.ops");
  ops->Append(base::ListValue().Append("missing-media"));
  auto rejected = [&] {
    return Compose(main, child, {}, {})->state.contains("error");
  };
  EXPECT_FALSE(rejected());
  EXPECT_FALSE(Rejected());  // An authenticated child can instead be omitted.
  auto* geometry = child.state.FindListByDottedPath("layers.1.geometry");
  for (int index : {4, 10, 11}) {
    auto original = (*geometry)[index].Clone();
    (*geometry)[index] = base::Value(0);
    EXPECT_TRUE(rejected());
    (*geometry)[index] = std::move(original);
  }
  ops->Append(base::ListValue().Append("missing-media"));
  EXPECT_TRUE(rejected());
}

TEST_F(ComposeTest, UnrepresentableLeafIsNotInteractiveAndRetiresItsAssets) {
  auto* geometry = root.state.FindListByDottedPath("layers.1.geometry");
  (*geometry)[2] = base::Value(20);
  (*geometry)[8] = base::Value(5);
  auto* layers = root.state.FindDict("layers");
  auto* order = root.state.FindList("order");
  for (int id : {2, 3}) {
    auto sibling = layers->FindDict("1")->Clone();
    sibling.Set("id", id);
    auto* bounds = sibling.FindList("geometry");
    (*bounds)[0] = base::Value(id == 2 ? 22 : 0);
    (*bounds)[8] = base::Value(id == 2 ? 22 : 0);
    layers->Set(base::NumberToString(id), std::move(sibling));
    order->Append(id);
  }
  layers->FindListByDottedPath("3.ops")->Append(base::ListValue()
                                                    .Append("rect")
                                                    .Append(10)
                                                    .Append(0)
                                                    .Append(3)
                                                    .Append(30)
                                                    .Append("FF0000FF")
                                                    .Append(false));
  Frame sibling = Example();
  auto green = base::ListValue()
                   .Append("rect")
                   .Append(0)
                   .Append(0)
                   .Append(40)
                   .Append(30)
                   .Append("FF00FF00")
                   .Append(false);
  sibling.state.FindListByDottedPath("layers.1.ops")->Append(green.Clone());
  InputSlots slots;
  auto compose = [&] {
    return Compose(main, root, {{1, surface}, {2, leaf}},
                   {{surface, {main, &child, {}, 40, 30}},
                    {leaf, {main, &sibling, {}, 40, 30}}},
                   &slots);
  };
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  for (auto kind : {"missing-media", "budget-image", "missing-glyph"}) {
    paint->clear();
    base::ListValue op;
    op.Append(kind);
    if (op[0] != "missing-media") {
      op.Append(0);
      op.Append(0);
      op.Append(4);
      op.Append(4);
      auto id = AddAsset(
          child, base::ListValue().Append("image").Append(1).Append(1).Append(
                     "AAD//w=="));
      paint->Append(base::ListValue()
                        .Append("image")
                        .Append(0)
                        .Append(0)
                        .Append(10)
                        .Append(10)
                        .Append(id));
    }
    paint->Append(std::move(op));
    auto unavailable = compose();
    ASSERT_FALSE(unavailable->state.contains("error")) << kind;
    ASSERT_TRUE(unavailable->state.FindDict("assets")->empty());
    EXPECT_FALSE(slots.at(surface).ready);
    EXPECT_FALSE(AllowsHit(slots, main, surface, {7, 5}, {2, 5}));
    EXPECT_TRUE(AllowsHit(slots, main, leaf, {25, 5}, {3, 5}));
    auto page = Replay(*unavailable);
    ASSERT_TRUE(page.has_value());
    EXPECT_TRUE(page->missing_content);
    EXPECT_EQ(page->bitmap.getColor(3, 5), SK_ColorWHITE);
    EXPECT_EQ(page->bitmap.getColor(7, 5), SK_ColorLTGRAY);
    EXPECT_EQ(page->bitmap.getColor(10, 5), SK_ColorBLUE);
    EXPECT_EQ(page->bitmap.getColor(21, 5), SK_ColorWHITE);
    EXPECT_EQ(page->bitmap.getColor(25, 5), SK_ColorGREEN);
    paint->Append(base::ListValue().Append("unknown"));
    EXPECT_TRUE(compose()->state.contains("error"));
    EXPECT_TRUE(slots.empty());
    child.state.FindDict("assets")->clear();
    paint->clear();
    paint->Append(green.Clone());
    auto recovered = compose();
    ASSERT_FALSE(recovered->state.contains("error"));
    EXPECT_TRUE(AllowsHit(slots, main, surface, {7, 5}, {2, 5}));
    page = Replay(*recovered);
    ASSERT_TRUE(page.has_value());
    EXPECT_FALSE(page->missing_content);
    EXPECT_EQ(page->bitmap.getColor(7, 5), SK_ColorGREEN);
  }
}

TEST_F(ComposeTest, RequiresExactBrowserEdgeAtEveryHop) {
  Frame grandchild = Example();
  auto* paint = grandchild.state.FindListByDottedPath("layers.1.ops");
  paint->Append(base::ListValue()
                    .Append("rect")
                    .Append(0)
                    .Append(0)
                    .Append(10)
                    .Append(10)
                    .Append("FFFF0000")
                    .Append(false));
  std::map<viz::SurfaceId, ChildFrame> children{
      {surface, {main, &child, {{1, leaf}}, 40, 30}},
      {leaf, {surface, &grandchild, {}, 40, 30}}};
  auto compose = [&] { return Compose(main, root, {{1, surface}}, children); };
  auto result = compose();
  const auto* ops = result->state.FindListByDottedPath("layers.1.ops");
  ASSERT_TRUE(ops);
  ASSERT_EQ(15u, ops->size());
  EXPECT_EQ((*paint)[0], (*ops)[10]);
  EXPECT_TRUE(
      Compose(main, root, {{1, leaf}}, children)->state.contains("error"));

  children.at(leaf).parent = main;
  EXPECT_TRUE(compose()->state.contains("error"));
  children.at(leaf).parent = viz::SurfaceId({1, 2}, {3, 5, token});
  EXPECT_TRUE(compose()->state.contains("error"));
  children.at(leaf).parent = surface;

  const viz::SurfaceId extra{{1, 4}, {1, 1, token}};
  children.at(leaf).slots = {{1, extra}};
  children.emplace(extra, ChildFrame{leaf, &root, {}, 40, 30});
  paint->clear();
  EXPECT_TRUE(compose()->state.contains("error"));
  children.erase(leaf);
  EXPECT_TRUE(compose()->state.contains("error"));
}

TEST_F(ComposeTest,
       UnsupportedLeafDiscardsPlayerAndRequiresLiveSizeOnRecovery) {
  Video video{17, 0};
  constexpr auto* error = R"({"error":"unsupported"})";
  EXPECT_FALSE(ParseCapture(1, error, 1, video));
  EXPECT_FALSE(ParseCapture(1, *base::WriteJson(Waiting()->state), 0, video));
  EXPECT_FALSE(ParseCapture(1, *base::WriteJson(child.state), 0, video));
  auto unavailable = ParseCapture(1, error, 0, video);
  ASSERT_TRUE(unavailable && unavailable->explicitly_unsupported);
  EXPECT_EQ(unavailable->video, Video());
  ChildFrame edge{main, unavailable.get(), {}, 40, 30};
  InputSlots slots;
  auto compose = [&] {
    return Compose(main, root, {{1, surface}}, {{surface, edge}}, &slots);
  };
  auto frame = compose();
  ASSERT_FALSE(frame->state.contains("error"));
  EXPECT_FALSE(slots.at(surface).ready);
  auto page = Replay(*frame);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorLTGRAY);
  edge.frame = &child;
  edge.width = 41;
  EXPECT_TRUE(compose()->state.contains("error"));
  EXPECT_TRUE(slots.empty());
  edge.width = 40;
  EXPECT_FALSE(compose()->state.contains("error"));
  EXPECT_TRUE(slots.at(surface).ready);
  (*root.state.FindListByDottedPath("layers.1.geometry"))[12] =
      base::Value(1.00000001);
  EXPECT_TRUE(compose()->state.contains("error"));
  EXPECT_TRUE(slots.empty());
}

TEST_F(ComposeTest, OnlyKnownCurrentEmptySlotsCanBeOmitted) {
  ChildFrame edge{main, nullptr, {}, 40, 30};
  auto compose = [&] {
    return Compose(main, root, {{1, surface}}, {{surface, edge}});
  };
  auto pending = compose();
  auto* paint = pending->state.FindListByDottedPath("layers.1.ops");
  ASSERT_TRUE(paint);
  EXPECT_EQ(*paint, base::ListValue().Append(base::ListValue()
                                                 .Append("missing-frame")
                                                 .Append(0)
                                                 .Append(0)
                                                 .Append(40)
                                                 .Append(30)));
  EXPECT_TRUE(root.state.FindListByDottedPath("layers.1.ops")->empty());
  edge.frame = &child;
  auto present = compose();
  ASSERT_FALSE(present->state.contains("error"));
  EXPECT_NE(pending->state, present->state);
  Frame unsupported{2, base::DictValue().Set("error", "unsupported"), true};
  edge.frame = &unsupported;
  EXPECT_EQ(compose()->state, pending->state);
  edge.frame = &child;
  EXPECT_EQ(compose()->state, present->state);

  auto invalid = Unsupported();
  edge.frame = invalid.get();
  EXPECT_TRUE(compose()->state.contains("error"));
  edge.frame = nullptr;
  edge.parent = leaf;
  EXPECT_TRUE(compose()->state.contains("error"));
  edge.parent = main;
  edge.width = 41;
  EXPECT_TRUE(compose()->state.contains("error"));
  edge.width = 40;
  edge.slots = {{1, leaf}};
  EXPECT_TRUE(compose()->state.contains("error"));
  edge.slots.clear();
  auto* geometry = root.state.FindListByDottedPath("layers.1.geometry");
  (*geometry)[4] = base::Value(0);
  EXPECT_TRUE(compose()->state.contains("error"));
  (*geometry)[4] = base::Value(1);
  auto* occupied = root.state.FindListByDottedPath("layers.1.ops");
  occupied->Append(base::ListValue().Append("save"));
  occupied->Append(base::ListValue().Append("restore"));
  EXPECT_TRUE(compose()->state.contains("error"));
  EXPECT_FALSE(ValidCapture(pending->state, 0));
}

TEST_F(ComposeTest, NestedOmissionStillRequiresExactGeneration) {
  ChildFrame middle{main, &child, {{1, leaf}}, 40, 30};
  ChildFrame pending{surface, nullptr, {}, 40, 30};
  auto compose = [&] {
    return Compose(main, root, {{1, surface}},
                   {{surface, middle}, {leaf, pending}});
  };
  auto result = compose();
  const auto* paint = result->state.FindListByDottedPath("layers.1.ops");
  ASSERT_TRUE(paint);
  ASSERT_EQ(paint->size(), 8u);
  EXPECT_EQ((*paint)[5].GetList()[0], "missing-frame");
  middle.slots.at(1) = viz::SurfaceId({1, 3}, {1, 2, token});
  EXPECT_TRUE(compose()->state.contains("error"));
}

TEST_F(ComposeTest, DirectAndNestedCapturesRequireExactSchemaAndTransform) {
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  for (auto bad : {R"([["unknown"]])", R"([["save",0],["restore"]])",
                   R"([["luma"],["restore"]])", R"([["restore"]])",
                   R"([["rect",0,0,40,30,"FF000000",0]])",
                   R"([["missing-frame",0,0,40,30]])",
                   R"([["clip",0,0,262145,10,true]])"}) {
    *paint =
        base::JSONReader::Read(bad, base::JSON_PARSE_RFC).value().TakeList();
    EXPECT_FALSE(ValidCapture(child.state, 0)) << bad;
    EXPECT_TRUE(Rejected()) << bad;
  }
  paint->clear();
  child.state.Set("unknown", 1);
  EXPECT_FALSE(ValidCapture(child.state, 0));
  child.state.Remove("unknown");
  child.state.FindDictByDottedPath("layers.1")->Set("suffix", 1);
  EXPECT_TRUE(Rejected());
  child.state.FindDictByDottedPath("layers.1")->Remove("suffix");
  (*child.state.FindListByDottedPath("layers.1.geometry"))[4] =
      base::Value(100);
  EXPECT_TRUE(ValidCapture(child.state, 0));
  (*root.state.FindListByDottedPath("layers.1.geometry"))[4] = base::Value(2);
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, RejectsInvalidDoublesBeforeFloatConversion) {
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  for (
      auto bad :
      {R"(["sweep",0,0,10,10,5,5,0,360,0,true,[[1.00000001,0,0,1],[0,0,1,1]],1,false,true,[1,0,0,1,0,0]])",
       R"(["radial",0,0,10,10,5,5,5,0,true,[[0.50000001,1,0,0,1],[0.5,0,0,1,1]],1,false,true,[1,0,0,1,0,0]])"}) {
    paint->clear();
    paint->Append(*base::JSONReader::Read(bad, base::JSON_PARSE_RFC));
    EXPECT_FALSE(ValidCapture(child.state, 0));
    EXPECT_EQ(Replay(child).error(), PageError::kInvalid);
  }
  paint->clear();
  (*child.state.FindListByDottedPath("layers.1.geometry"))[12] =
      base::Value(1.00000001);
  EXPECT_FALSE(ValidCapture(child.state, 0));
  EXPECT_EQ(Replay(child).error(), PageError::kInvalid);
}

TEST_F(ComposeTest, ChargesDirectStackDepthAndOffscreenWork) {
  child.state.Set("width", 2048);
  child.state.Set("height", 2048);
  auto* geometry = child.state.FindListByDottedPath("layers.1.geometry");
  for (int index : {2, 3, 10, 11}) {
    (*geometry)[index] = base::Value(2048);
  }
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  for (int limit : {8, 64}) {
    for (int count : {limit, limit + 1}) {
      paint->clear();
      for (int index = 0; index < count; ++index) {
        paint->Append(base::ListValue().Append(limit == 8 ? "invert" : "save"));
      }
      for (int index = 0; index < count; ++index) {
        paint->Append(base::ListValue().Append("restore"));
      }
      EXPECT_EQ(ValidCapture(child.state, 0), count == limit);
    }
  }
  paint->clear();
  for (int index = 0; index < 9; ++index) {
    paint->Append(base::ListValue().Append("invert"));
    paint->Append(base::ListValue().Append("restore"));
    EXPECT_EQ(ValidCapture(child.state, 0), index < 8);
  }
}

TEST_F(ComposeTest, ChargesNestedGroupsAndOffscreenWork) {
  Frame grandchild = Example();
  auto* paint = grandchild.state.FindListByDottedPath("layers.1.ops");
  for (int depth = 0; depth < 7; ++depth) {
    paint->Append(base::ListValue().Append("invert"));
  }
  for (int depth = 0; depth < 7; ++depth) {
    paint->Append(base::ListValue().Append("restore"));
  }
  auto compose = [&] {
    int width = *root.state.FindInt("width");
    int height = *root.state.FindInt("height");
    return Compose(main, root, {{1, surface}},
                   {{surface, {main, &child, {{1, leaf}}, width, height}},
                    {leaf, {surface, &grandchild, {}, width, height}}});
  };
  EXPECT_TRUE(compose()->state.contains("error"));
  paint->clear();
  for (auto* frame : {&root, &child, &grandchild}) {
    frame->state.Set("width", 2048);
    frame->state.Set("height", 2048);
    auto* geometry = frame->state.FindListByDottedPath("layers.1.geometry");
    for (int index : {2, 3, 10, 11}) {
      (*geometry)[index] = base::Value(2048);
    }
  }
  for (int group = 0; group < 6; ++group) {
    paint->Append(base::ListValue().Append("invert"));
    paint->Append(base::ListValue().Append("restore"));
  }
  EXPECT_FALSE(compose()->state.contains("error"));
  paint->Append(base::ListValue().Append("invert"));
  paint->Append(base::ListValue().Append("restore"));
  EXPECT_TRUE(compose()->state.contains("error"));
}

TEST_F(ComposeTest, BalancesLumaAndRequiresLinearPathAssets) {
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  paint->Append(base::ListValue().Append("layer").Append(1).Append(6));
  paint->Append(base::ListValue().Append("luma"));
  paint->Append(base::ListValue().Append("restore"));
  EXPECT_TRUE(Rejected());
  paint->Append(base::ListValue().Append("restore"));
  EXPECT_FALSE(Rejected());
  paint->Append(base::ListValue().Append("linearPath").Append("absent"));
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, RadialPathChargesEachReferenceBeforeAndAfterNesting) {
  base::ListValue verbs;
  for (int index = 0; index < 32767; ++index) {
    verbs.Append(base::ListValue().Append("M").Append(0).Append(0));
  }
  auto one = base::ListValue().Append(verbs.front().Clone());
  auto large = AddAsset(
      child, base::ListValue().Append("path").Append(std::move(verbs)));
  auto small =
      AddAsset(child, base::ListValue().Append("path").Append(std::move(one)));
  auto draw = [](const std::string& id) {
    auto value = base::JSONReader::Read(
        R"(["radialPath","",5,5,5,0,true,[[0,1,0,0,1],[1,0,0,1,1]],1,true,false,[1,0,0,1,0,0]])",
        base::JSON_PARSE_RFC);
    value->GetList()[1] = base::Value(id);
    return std::move(*value).TakeList();
  };
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  for (int index = 0; index < 4; ++index) {
    paint->Append(draw(large));
    paint->Append(draw(small));
  }
  ASSERT_TRUE(ValidCapture(child.state, 0));
  EXPECT_FALSE(Rejected());
  paint->Append(draw(small));
  EXPECT_FALSE(ValidCapture(child.state, 0));
  EXPECT_TRUE(Rejected());
  paint->clear();
  child.state.FindDict("assets")->clear();
  auto image = AddAsset(
      child,
      base::ListValue().Append("image").Append(1).Append(1).Append("AAD//w=="));
  paint->Append(draw(image));
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, RejectsClipEscapeAndChargesBrowserCommands) {
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  paint->Append(base::ListValue().Append("restore"));
  paint->Append(base::ListValue().Append("save"));
  EXPECT_TRUE(Rejected());
  paint->clear();
  for (size_t index = 0; index < kMaxPaintOps; ++index) {
    paint->Append(base::ListValue()
                      .Append("clip")
                      .Append(0)
                      .Append(0)
                      .Append(1)
                      .Append(1)
                      .Append(false));
  }
  EXPECT_TRUE(Rejected());
  paint->front() = base::Value(base::ListValue()
                                   .Append("budget-image")
                                   .Append(0)
                                   .Append(0)
                                   .Append(1)
                                   .Append(1));
  ASSERT_TRUE(ValidCapture(child.state, 0));
  EXPECT_TRUE(Compose(main, root, {{1, surface}},
                      {{surface, {main, &child, {}, 40, 30}}})
                  ->state.contains("error"));
}

TEST_F(ComposeTest, OnlyStaticBodiesExtendCaptureAndEachDrawCosts) {
  auto* assets = child.state.FindDict("assets");
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  EXPECT_FALSE(ValidCapture(child.state, kMaxSnapshotBytes + 1));
  const size_t encoded = (kMaxImageBytes + 2) / 3 * 4;
  const auto id = AddAsset(
      child, base::ListValue().Append("static").Append(512).Append(512).Append(
                 base::Base64Encode(std::string(kMaxImageBytes, 'a'))));
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(1)
                  .Append(1)
                  .Append(id)
                  .Append(0)
                  .Append(0)
                  .Append(512)
                  .Append(512)
                  .Append(1)
                  .Append(0)
                  .Append(true)
                  .Append(false);
  paint->Append(draw.Clone());
  paint->Append(draw.Clone());
  EXPECT_TRUE(ValidCapture(child.state, kMaxSnapshotBytes + 1));
  EXPECT_FALSE(ValidCapture(child.state, kMaxSnapshotBytes + encoded));
  EXPECT_FALSE(Rejected());
  paint->Append(std::move(draw));
  EXPECT_TRUE(Rejected());
  paint->clear();
  (*assets->FindList(id))[3] = base::Value("short");
  EXPECT_FALSE(ValidCapture(child.state, 100));
}

TEST_F(ComposeTest, ChargesRepeatedImageDrawsAndRejectsAssetCollision) {
  const auto id = AddAsset(
      child, base::ListValue().Append("image").Append(512).Append(512).Append(
                 base::Base64Encode(std::string(kMaxImageBytes, 'a'))));
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(1)
                  .Append(1)
                  .Append(id);
  paint->Append(draw.Clone());
  EXPECT_FALSE(Rejected());
  root.state.FindDict("assets")->Set(id, base::ListValue());
  EXPECT_TRUE(Rejected());
  root.state.FindDict("assets")->clear();
  paint->Append(std::move(draw));
  EXPECT_TRUE(Rejected());
}
}  // namespace
}  // namespace gallium
