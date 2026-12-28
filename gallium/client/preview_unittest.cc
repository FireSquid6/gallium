// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/preview.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "crypto/hash.h"
#include "gallium/server/compose.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

using Dict = base::DictValue;
using List = base::ListValue;

// A row pattern reaching both document edges, clipped locally. The optional
// second backdrop and path exercise ordering, transparency and retained assets.
struct Frame {
  int commit = 1;
  int base = 0;
  int y = 960;
  int ack = 0;
  int window = 8;
  int epoch = 7;
  int lo = 480;
  int hi = 1920;
  int width = 640;
  int height = 480;
  int claim = 13;
  bool replace = false;
  bool dense_paths = false;

  std::string Json() const {
    constexpr int bottom = 4096;
    auto root = Dict()
                    .Set("view", 1)
                    .Set("commit", commit)
                    .Set("base", base)
                    .Set("width", width)
                    .Set("height", height);
    if (epoch) {
      ScrollGrant grant{
          {y, bottom - height, lo, hi, 3}, epoch, claim, window, ack};
      root.Set("scroll", grant.Wire());
    }
    auto geometry = [&](int offset, int local) {
      return List()
          .Append(0)
          .Append(0)
          .Append(width)
          .Append(height)
          .Append(1)
          .Append(0)
          .Append(0)
          .Append(1)
          .Append(0)
          .Append(-offset)
          .Append(width)
          .Append(local)
          .Append(1);
    };
    List layers;
    Dict assets;
    if (!base) {
      root.Set("order", List().Append(1).Append(2).Append(3));
      for (int id : {1, 2}) {
        auto rect = List()
                        .Append("rect")
                        .Append(0)
                        .Append(0)
                        .Append(width)
                        .Append(height)
                        .Append(id == 1 ? "FFFFFFFF" : "FF123456")
                        .Append(false);
        layers.Append(Dict()
                          .Set("id", id)
                          .Set("geometry", geometry(0, height))
                          .Set("ops", List().Append(std::move(rect))));
      }
    }
    auto mover = Dict().Set("id", 3).Set("geometry", geometry(y, bottom));
    if (!base || replace) {
      constexpr std::string_view path =
          R"(["path",[["M",0,0],["L",5,15],["L",9,3],["Z"]]])";
      const auto id = base::HexEncodeLower(crypto::hash::Sha256(path));
      if (!base) {
        assets.Set(id,
                   base::JSONReader::Read(path, base::JSON_PARSE_RFC).value());
      }
      auto ops = List()
                     .Append(List().Append("save"))
                     .Append(List()
                                 .Append("clip")
                                 .Append(8)
                                 .Append(0)
                                 .Append(width - 16)
                                 .Append(bottom)
                                 .Append(true))
                     .Append(List()
                                 .Append("matrix")
                                 .Append(1)
                                 .Append(0)
                                 .Append(0)
                                 .Append(1)
                                 .Append(2)
                                 .Append(0));
      for (int row = 0; row < 64; ++row) {
        int top = row * 64;
        if (epoch && (top >= hi || top + 64 <= lo)) {
          continue;
        }
        ops.Append(List()
                       .Append("rect")
                       .Append(0)
                       .Append(top)
                       .Append(width)
                       .Append(63)
                       .Append(base::StringPrintf("FF%06X", row * 171613))
                       .Append(true));
        if (dense_paths || row % 8 == 4) {
          ops.Append(List()
                         .Append("path")
                         .Append(18)
                         .Append(top + 13)
                         .Append("80FFFFFF")
                         .Append(id));
        }
      }
      ops.Append(List().Append("restore"));
      mover.Set("ops", std::move(ops));
    }
    layers.Append(std::move(mover));
    root.Set("layers", std::move(layers));
    root.Set("assets", std::move(assets));
    return base::WriteJson(root).value();
  }
};

std::string State(int view = 1, int claim = 13) {
  return base::StrCat(
      {R"({"kind":"state","view":)", base::NumberToString(view),
       R"(,"title":"A","url":"http://localhost/","back":false,"forward":true,
      "loading":false,"control":)",
       claim ? "true" : "false", R"(,"claim":)", base::NumberToString(claim),
       R"(,"tabs":[{"view":1,"title":"A","claimed":true},
      {"view":2,"title":"B","claimed":true}]})"});
}

// The fake wire only moves bytes. Actual SessionClient/Server perform framing.
class Pipe : public SessionStream {
 public:
  size_t Read(base::span<char> buffer) override {
    size_t count = std::min(buffer.size(), input.size());
    buffer.first(count).copy_from(base::span(input).first(count));
    input.erase(0, count);
    return count;
  }
  bool Write(std::string_view bytes) override {
    output.append(bytes);
    return true;
  }
  std::string input;
  std::string output;
};

class Link : public Pipe {
 public:
  size_t Read(base::span<char> buffer) override {
    if (on_read) {
      std::move(on_read).Run();
    }
    return Pipe::Read(buffer);
  }
  bool Write(std::string_view bytes) override {
    if (fail) {
      return false;
    }
    peer.input.append(bytes);
    if (on_body && bytes.starts_with("{")) {
      std::move(on_body).Run();
    }
    if (server.selected().empty()) {
      EXPECT_EQ(server.ServeOne(directory), SessionStatus::kOk);
      input.swap(peer.output);
    }
    return true;
  }
  base::OnceClosure on_body;
  base::OnceClosure on_read;
  bool fail = false;
  Pipe peer;
  SessionDirectory directory;
  SessionServer server{peer, SessionBuildId()};
};

class PreviewTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_EQ(client.Handshake(), SessionStatus::kOk);
    ASSERT_EQ(client.Create("work"), SessionStatus::kOk);
    ASSERT_EQ(client.Select("work"), SessionStatus::kOk);
    state = std::get<BrowserState>(Deliver(State()));
  }

  Update Deliver(std::string_view json) {
    EXPECT_TRUE(link.server.SendSnapshot(json));
    link.input.swap(link.peer.output);
    return stream.Read(client, 0);
  }

  void Show(Frame frame = {}) {
    auto result = std::get<PageResult>(Deliver(frame.Json()));
    ASSERT_TRUE(result.has_value());
    ASSERT_TRUE(display.Show(state, *result));
  }

  void Paint() { ASSERT_TRUE(display.Painted(display.revision())); }

  bool Wheel(int dy, int dx = 0, int mods = 0, bool idle = true) {
    auto fields =
        Dict().Set("x", 10).Set("y", 20).Set("dx", dx).Set("dy", dy).Set("mods",
                                                                         mods);
    return display.Wheel(state, std::move(fields), idle,
                         [this](Command command) {
                           if (!accept) {
                             return false;
                           }
                           queue.push_back(std::move(command));
                           return true;
                         });
  }

  Dict Write() {
    EXPECT_EQ(stream.Write(client, queue.front()), SessionStatus::kOk);
    queue.pop_front();
    return base::JSONReader::ReadDict(link.server.ReadCommand().value(),
                                      base::JSON_PARSE_RFC)
        .value();
  }

  void CheckPixels(int y, bool dense_paths = false) {
    BrowserStream oracle;
    oracle.Apply(State());
    auto reset = std::get<PageResult>(oracle.Apply(
        Frame{.y = y, .epoch = 0, .dense_paths = dense_paths}.Json()));
    ASSERT_TRUE(reset.has_value());
    const auto& shown = display.bitmap();
    ASSERT_TRUE(shown.isImmutable());
    ASSERT_EQ(shown.width(), 640);
    ASSERT_EQ(shown.height(), 480);
    // Skia's analytic AA may round differently when the device clips the
    // triangle. Permit only the measured preview edge samples, never authority.
    const bool edge = dense_paths && display.preview().has_value();
    for (int row = 0; row < shown.height(); ++row) {
      for (int x = 0; x < shown.width(); ++x) {
        const auto actual = shown.getColor(x, row);
        const auto expected = reset->bitmap.getColor(x, row);
        if (edge && actual != expected && y == 1080 && x == 23 && row == 479) {
          EXPECT_EQ(actual, 0xff6ee2caU);
          EXPECT_EQ(expected, 0xff71e2cbU);
        } else if (edge && actual != expected && y == 590 && x == 24 &&
                   (row == 12 || row == 13)) {
          EXPECT_EQ(actual, row == 12 ? 0xff51ac73U : 0xff299953U);
          EXPECT_EQ(expected, row == 12 ? 0xff54ae76U : 0xff2c9b56U);
        } else {
          ASSERT_EQ(actual, expected) << x << "," << row;
        }
      }
    }
  }

  Link link;
  SessionClient client{link, SessionBuildId()};
  BrowserStream stream;
  BrowserState state;
  Presentation display;
  std::deque<Command> queue;
  bool accept = true;
};

TEST_F(PreviewTest, HeldRepliesRebaseAndReconcileToReset) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-120));
  auto* strip = display.bitmap().pixelRef();
  CheckPixels(1080);
  ASSERT_TRUE(Wheel(-120));
  CheckPixels(1200);
  ASSERT_TRUE(Wheel(60));
  CheckPixels(1140);
  EXPECT_FALSE(display.Painted(display.revision()));
  EXPECT_EQ(display.presented(), 1);
  for (int seq = 1; seq <= 3; ++seq) {
    auto command = Write();
    EXPECT_EQ(command.FindInt("seq"), seq);
    EXPECT_EQ(command.FindInt("ahead"), 0);
    EXPECT_EQ(command.FindInt("presented"), 1);
  }
  Show({.commit = 2, .base = 1, .y = 1060, .ack = 1});
  EXPECT_EQ(display.bitmap().pixelRef(), strip);
  CheckPixels(1120);
  EXPECT_EQ(display.presented(), 1);
  Show({.commit = 3, .base = 2, .y = 1110, .ack = 3});
  EXPECT_FALSE(display.preview());
  CheckPixels(1110);
  EXPECT_EQ(display.presented(), 1);
  Paint();
  EXPECT_EQ(display.presented(), 3);
}

TEST_F(PreviewTest, HardEdgeRoundingDeclinesOnlyOptionalStrip) {
  auto frame = [](int y, int height, bool grant) {
    auto root =
        base::JSONReader::ReadDict(
            Frame{.y = y, .epoch = grant ? 7 : 0, .height = height}.Json(),
            base::JSON_PARSE_RFC)
            .value();
    auto& layers = *root.FindList("layers");
    layers[1].GetDict().FindList("ops")->front().GetList()[5] =
        base::Value("FFFFFFFF");
    auto ops = base::JSONReader::Read(
        R"([["matrix",1,0,0,1,0,1080],["rect",0,0.49998,20,10,"FFFF0000",false]])",
        base::JSON_PARSE_RFC);
    layers.back().GetDict().Set("ops", std::move(*ops));
    root.Set("assets", Dict());
    return base::WriteJson(root).value();
  };
  BrowserStream oracle;
  oracle.Apply(State());
  auto wide = std::get<PageResult>(oracle.Apply(frame(480, 1440, false)));
  ASSERT_TRUE(wide.has_value());
  EXPECT_EQ(wide->bitmap.getColor(5, 600), SK_ColorWHITE);
  EXPECT_EQ(wide->bitmap.getColor(5, 601), SK_ColorRED);
  BrowserStream viewport;
  viewport.Apply(State());
  auto visible = std::get<PageResult>(viewport.Apply(frame(1080, 480, false)));
  ASSERT_TRUE(visible.has_value());
  EXPECT_EQ(visible->bitmap.getColor(5, 0), SK_ColorRED);
  auto result = std::get<PageResult>(Deliver(frame(960, 480, true)));
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->strip.isNull());
  ASSERT_TRUE(display.Show(state, *result));
  Paint();
  ASSERT_TRUE(Wheel(-120));
  EXPECT_FALSE(Write().contains("seq"));
  EXPECT_FALSE(display.preview());
  Show({.commit = 2, .base = 1, .y = 1080});
  EXPECT_EQ(display.presented(), 1);
  EXPECT_TRUE(
      display.Key(Dict().Set("type", "down").Set("code", "KeyA"), false));
  EXPECT_TRUE(display.Allows("paste", {}));
  EXPECT_TRUE(display.Allows("mouse", Dict().Set("type", "move")));
}

TEST_F(PreviewTest, ClippedTriangleAlwaysSettlesExactly) {
  Show({.dense_paths = true});
  Paint();
  ASSERT_TRUE(Wheel(-120));
  Write();
  CheckPixels(1080, true);
  Show({.commit = 2, .base = 1, .y = 1080, .ack = 1});
  Paint();
  CheckPixels(1080, true);
  Show({.commit = 3,
        .base = 2,
        .y = 610,
        .ack = 1,
        .window = 9,
        .lo = 130,
        .hi = 1570,
        .replace = true,
        .dense_paths = true});
  Paint();
  ASSERT_TRUE(Wheel(20));
  Write();
  CheckPixels(590, true);
  Show({.commit = 4,
        .base = 3,
        .y = 590,
        .ack = 2,
        .window = 9,
        .lo = 130,
        .hi = 1570});
  Paint();
  CheckPixels(590, true);
}

TEST_F(PreviewTest, ReplacementNeverMixesPaintedCommitAndNewWindow) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(120));
  CheckPixels(840);
  ASSERT_TRUE(Wheel(240));
  ASSERT_TRUE(Wheel(20));
  EXPECT_EQ(Write().FindInt("ahead"), 0);
  EXPECT_EQ(Write().FindInt("ahead"), -1);
  EXPECT_EQ(Write().FindInt("ahead"), 0);
  const auto old = display.bitmap();
  Show({.commit = 2,
        .base = 1,
        .y = 610,
        .ack = 2,
        .window = 9,
        .lo = 130,
        .hi = 1570,
        .replace = true});
  CheckPixels(590);
  EXPECT_NE(display.bitmap().pixelRef(), old.pixelRef());
  EXPECT_FALSE(display.Painted(display.revision()));
  ASSERT_TRUE(Wheel(30));
  CheckPixels(560);
  auto command = Write();
  EXPECT_EQ(command.FindInt("presented"), 1);
  EXPECT_EQ(command.FindInt("epoch"), 7);
  EXPECT_EQ(command.FindInt("window"), 8);
  EXPECT_EQ(command.FindInt("view"), 1);
  EXPECT_EQ(command.FindInt("claim"), 13);
  EXPECT_EQ(command.FindInt("seq"), 4);
  Show({.commit = 3,
        .base = 2,
        .y = 560,
        .ack = 4,
        .window = 9,
        .lo = 130,
        .hi = 1570});
  Paint();
  ASSERT_TRUE(Wheel(-40));
  auto next = Write();
  EXPECT_EQ(next.FindInt("presented"), 3);
  EXPECT_EQ(next.FindInt("window"), 9);
}

TEST_F(PreviewTest, ClampEachWheelAtBothEdges) {
  Show({.y = 0, .lo = 0, .hi = 960});
  Paint();
  ASSERT_TRUE(Wheel(120));
  EXPECT_EQ(Write().FindInt("ahead"), 0);
  ASSERT_TRUE(Wheel(-60));
  Write();
  CheckPixels(60);
  Show({.commit = 2, .y = 3616, .epoch = 9, .lo = 3136, .hi = 4096});
  Paint();
  ASSERT_TRUE(Wheel(-120));
  EXPECT_EQ(Write().FindInt("ahead"), 0);
  ASSERT_TRUE(Wheel(60));
  CheckPixels(3556);
}

TEST_F(PreviewTest, RejectedQueueMissAndBlurKeepWireHistory) {
  Show();
  Paint();
  accept = false;
  EXPECT_FALSE(Wheel(-10));
  EXPECT_FALSE(display.preview());
  accept = true;
  ASSERT_TRUE(Wheel(-360));
  auto demand = Write();
  EXPECT_EQ(demand.FindInt("seq"), 1);
  EXPECT_EQ(demand.FindInt("ahead"), 1);
  ASSERT_TRUE(Wheel(-121));
  EXPECT_FALSE(display.preview());
  CheckPixels(960);
  auto miss = Write();
  EXPECT_FALSE(miss.contains("seq"));
  EXPECT_EQ(miss.FindInt("dy"), -121);
  EXPECT_TRUE(queue.empty());
  EXPECT_TRUE(link.peer.input.empty());
  Show({.commit = 2, .base = 1, .y = 1300, .ack = 1});
  Paint();
  ASSERT_TRUE(Wheel(10));
  EXPECT_EQ(Write().FindInt("seq"), 2);
  display.StopPreview();
  Paint();
  EXPECT_FALSE(display.Allows("paste", {}));
  Show({.commit = 3, .base = 2, .y = 1290, .ack = 2});
  Paint();
  ASSERT_TRUE(Wheel(10));
  EXPECT_EQ(Write().FindInt("seq"), 3);
}

TEST_F(PreviewTest, RollingAcksCannotOutlivePaintedBaseline) {
  Show();
  Paint();
  std::deque<SentGrant> sent;
  ScrollGrant grant{{960, 3616, 480, 1920, 3}, 7, 13, 8, 0};
  RememberGrant(sent, 1, 1, grant);
  for (int i = 1; i <= 16; ++i) {
    ASSERT_TRUE(Wheel(-1));
  }
  for (int i = 1; i <= 16; ++i) {
    auto command = Write();
    EXPECT_TRUE(std::ranges::any_of(
        sent, [&](const auto& entry) { return entry.Matches(command); }));
    grant.ack = i;
    RememberGrant(sent, 1, i + 1, grant);
    Show({.commit = i + 1, .base = i, .ack = i});
    if (i <= 2) {
      ASSERT_TRUE(Wheel(-1));
    }
  }
  for (int i = 0; i < 2; ++i) {
    auto ordinary = Write();
    EXPECT_FALSE(ordinary.contains("seq"));
    EXPECT_EQ(ordinary.FindInt("dy"), -1);
  }
  EXPECT_TRUE(queue.empty());
  Paint();
  ASSERT_TRUE(Wheel(-1));
  EXPECT_EQ(Write().FindInt("seq"), 17);
}

TEST_F(PreviewTest, OrdinaryPublicationsCanEvictEvenAPaintedAck) {
  Show();
  Paint();
  std::deque<SentGrant> sent;
  ScrollGrant grant{{960, 3616, 480, 1920, 3}, 7, 13, 8, 0};
  RememberGrant(sent, 1, 1, grant);
  for (int i = 1; i <= 33; ++i) {
    ASSERT_TRUE(Wheel(-1));
  }
  for (int i = 1; i <= 33; ++i) {
    auto command = Write();
    EXPECT_EQ(command.FindInt("dy"), -1);
    EXPECT_EQ(command.contains("seq"), i <= 16);
    grant.ack = std::min(i, 16);
    ++grant.band.y;
    RememberGrant(sent, 1, i + 1, grant);
    if (i == 16) {
      Show({.commit = 17, .base = 1, .y = 976, .ack = 16});
      Paint();
    }
  }
  ASSERT_EQ(sent.size(), 17u);
  EXPECT_GT(sent.front().commit, display.presented());
  ASSERT_TRUE(Wheel(-1));
  auto next = Write();
  EXPECT_FALSE(next.contains("seq"));
  EXPECT_EQ(next.FindInt("dy"), -1);
  EXPECT_EQ(next.FindInt("presented"), 17);
  Show({.commit = 34, .base = 17, .y = 993, .ack = 16});
  Paint();
  ASSERT_TRUE(Wheel(-1));
  EXPECT_FALSE(Write().contains("seq"));
  Show({.commit = 35, .epoch = 8});
  Paint();
  ASSERT_TRUE(Wheel(-1));
  EXPECT_EQ(Write().FindInt("seq"), 1);
  EXPECT_TRUE(queue.empty());
}

TEST_F(PreviewTest, SeventeenthIsOneOrdinaryWheel) {
  Show();
  Paint();
  for (int seq = 1; seq <= 17; ++seq) {
    ASSERT_TRUE(Wheel(-seq));
  }
  EXPECT_FALSE(display.preview());
  ASSERT_EQ(queue.size(), 17u);
  for (int seq = 1; seq <= 16; ++seq) {
    EXPECT_EQ(Write().FindInt("seq"), seq);
  }
  auto last = Write();
  EXPECT_FALSE(last.contains("seq"));
  EXPECT_EQ(last.FindInt("dy"), -17);
  EXPECT_TRUE(queue.empty());
  Show({.commit = 2, .base = 1, .y = 1096, .ack = 16});
  Paint();
  EXPECT_TRUE(display.Allows("mouse", {}));
}

TEST_F(PreviewTest, HeldKeysBlurResetAndCaptureCancellation) {
  Show();
  EXPECT_FALSE(Wheel(-10));
  EXPECT_TRUE(queue.empty());
  Paint();
  const auto key = Dict()
                       .Set("type", "down")
                       .Set("code", "KeyA")
                       .Set("mods", 1)
                       .Set("text", "a");
  EXPECT_TRUE(display.Key(key, false));
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(Write().contains("seq"));
  int releases = 0;
  display.Blur([&](Dict up) {
    ++releases;
    EXPECT_EQ(*up.FindString("type"), "up");
    EXPECT_EQ(*up.FindString("code"), "KeyA");
    EXPECT_EQ(up.FindInt("mods"), 0);
  });
  EXPECT_EQ(releases, 1);
  EXPECT_FALSE(display.Key(key, true));
  Show({.commit = 2, .base = 1});
  Paint();
  display.Press();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(Write().contains("seq"));
  EXPECT_TRUE(display.EndDrag());
  EXPECT_FALSE(display.EndDrag());
  EXPECT_TRUE(display.Key(key, false));
  display.Clear();
  Show({.commit = 3, .epoch = 8});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_EQ(Write().FindInt("seq"), 1);
}

TEST_F(PreviewTest, MetadataDoesNotCancelReleasesAndChordResetsOnce) {
  Show({.epoch = 0});
  Paint();
  auto key = Dict().Set("type", "down").Set("code", "KeyA");
  ASSERT_TRUE(display.Key(key, false));
  display.Press();
  display.InvalidateLease();
  key.Set("type", "up");
  EXPECT_TRUE(display.Key(key, false));
  EXPECT_FALSE(display.Key(key, false));
  EXPECT_TRUE(display.EndDrag());
  display.Press();
  int resets = 0;
  auto cancel = [&] {
    ++resets;
    display.Clear();
  };
  EXPECT_TRUE(display.CancelDrag(cancel));
  EXPECT_FALSE(display.CancelDrag(cancel));
  EXPECT_FALSE(display.EndDrag());
  EXPECT_EQ(resets, 1);
}

TEST_F(PreviewTest, ResizeBlocksFromRequestThroughOldReplyUntilMatchingPaint) {
  ASSERT_TRUE(display.RequestViewport({640, 480}));
  Show();
  Paint();
  ASSERT_TRUE(display.RequestViewport({800, 480}));
  EXPECT_FALSE(display.RequestViewport({800, 480}));
  auto blocked = [&] {
    EXPECT_FALSE(Wheel(-10));
    EXPECT_FALSE(display.Allows("mouse", Dict().Set("type", "down")));
    EXPECT_FALSE(display.Allows("key", {}));
    EXPECT_FALSE(display.Allows("paste", {}));
    EXPECT_TRUE(display.Allows("key", Dict().Set("type", "up")));
    EXPECT_TRUE(queue.empty());
  };
  blocked();
  EXPECT_FALSE(display.Painted(display.revision()));
  Show({.commit = 2, .base = 1, .y = 970});
  EXPECT_FALSE(display.Painted(display.revision()));
  blocked();
  Show({.commit = 3, .epoch = 8, .width = 800});
  blocked();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_EQ(Write().FindInt("presented"), 3);
  display.Clear();
  display.RequestViewport({});
  state = std::get<BrowserState>(Deliver(State(1, 0)));
  Show({.commit = 4, .epoch = 0});
  Paint();
  EXPECT_EQ(display.presented(), 4);
  EXPECT_FALSE(Wheel(-10));
}

TEST_F(PreviewTest, NewViewportRequiresMatchingRealPaint) {
  Show();
  Paint();
  Show({.commit = 2, .epoch = 8, .width = 800});
  EXPECT_FALSE(Wheel(-120));
  EXPECT_TRUE(queue.empty());
  EXPECT_FALSE(display.Allows("mouse", {}));
  Paint();
  ASSERT_TRUE(Wheel(-120));
  EXPECT_EQ(Write().FindInt("presented"), 2);
}

TEST_F(PreviewTest, OrdinaryRepaintAndRefusedSelectionPreserveInput) {
  Show({.epoch = 0});
  Paint();
  Show({.commit = 2, .base = 1, .epoch = 0});
  EXPECT_EQ(display.presented(), 1);
  for (auto op : {"key", "mouse", "paste"}) {
    EXPECT_TRUE(display.Allows(op, Dict().Set("type", "down")));
  }
  Show({.commit = 3});
  Paint();
  display.StopPreview();
  EXPECT_TRUE(display.Allows("mouse", {}));
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(Write().contains("seq"));
  Show({.commit = 4, .base = 3});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_EQ(Write().FindInt("seq"), 1);
}

TEST_F(PreviewTest, OnlyReleasesUntilMatchingExactPaint) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  const auto stale = display.revision();
  auto blocked = [&] {
    for (auto op : {"mouse", "key", "copy", "cut", "paste"}) {
      EXPECT_FALSE(display.Allows(op, Dict().Set("type", "down")));
    }
    EXPECT_FALSE(display.Allows("mouse", Dict().Set("type", "move")));
    for (auto op : {"mouse", "key"}) {
      EXPECT_TRUE(display.Allows(op, Dict().Set("type", "up")));
    }
  };
  blocked();
  Write();
  Show({.commit = 2, .base = 1, .ack = 1});
  EXPECT_FALSE(display.Painted(stale));
  blocked();
  Paint();
  EXPECT_TRUE(display.Allows("mouse", Dict().Set("type", "down")));
  display.Clear();
  EXPECT_FALSE(display.Painted(stale));
  EXPECT_FALSE(display.Allows("paste", {}));
}

TEST_F(PreviewTest, NoPermissionOrIdleNoSequence) {
  for (int i = 0; i < 4; ++i) {
    Show({.commit = i + 1, .epoch = i == 3 ? 0 : 7 + i});
    Paint();
    ASSERT_TRUE(Wheel(-120, i == 0, i == 1, i != 2));
    EXPECT_FALSE(display.preview());
    EXPECT_FALSE(Write().contains("epoch"));
  }
}

TEST_F(PreviewTest, QueuedNotSentAndRegressingAckRejected) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  ASSERT_TRUE(Wheel(-10));
  Write();
  auto error = [&](Frame frame) {
    return std::get<PageResult>(Deliver(frame.Json())).error();
  };
  EXPECT_EQ(error({.commit = 2, .base = 1, .ack = 2}), PageError::kInvalid);
  // Simulate a read racing the UI send-completion callback: only Write has run.
  Show({.commit = 2, .base = 1, .ack = 1});
  EXPECT_EQ(display.preview(), 970);
  EXPECT_EQ(error({.commit = 3, .base = 2, .ack = 0}), PageError::kInvalid);
}

TEST_F(PreviewTest, SameViewResetSurvivesClaimLossButIsNeverRetried) {
  Show({.epoch = 0});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  auto reset = Command{EncodeCommand(state, "reset").value(), {}, state.view};
  queue.push_back(reset);
  queue.push_back(reset);
  display.Clear();
  stream.Reset(1);
  state = std::get<BrowserState>(Deliver(State(1, 0)));
  DiscardInput(queue, state.view);
  ASSERT_EQ(queue.size(), 1u);
  Frame delta{.commit = 2, .base = 1, .epoch = 0};
  EXPECT_EQ(std::get<PageResult>(Deliver(delta.Json())).error(),
            PageError::kWaiting);
  auto sent = Write();
  ASSERT_EQ(*sent.FindString("op"), "reset");
  EXPECT_EQ(sent.FindInt("view"), 1);
  EXPECT_FALSE(sent.contains("claim"));
  DiscardInput(queue, state.view);
  EXPECT_TRUE(queue.empty());
  Show({.commit = 3, .epoch = 0});
  Paint();
  EXPECT_EQ(display.presented(), 3);
  queue.push_back(reset);
  DiscardInput(queue, 0);
  EXPECT_TRUE(queue.empty());
}

TEST_F(PreviewTest, CreditsSurviveUserQueueCancellationOnOriginalView) {
  base::test::TaskEnvironment tasks;
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  int replies = 0;
  ImageAck ack{1, "r0123456789abcdef0123456789abcdef"};
  for (auto json : {ack.Encode(), EncodeCommand(state, "audioAck")}) {
    ASSERT_TRUE(PostFlow(*tasks.GetMainThreadTaskRunner(), std::move(json),
                         base::BindLambdaForTesting([&](Command command) {
                           return stream.Write(client, command);
                         }),
                         base::BindLambdaForTesting([&](SessionStatus status) {
                           EXPECT_EQ(status, SessionStatus::kOk);
                           ++replies;
                         })));
  }
  state = std::get<BrowserState>(Deliver(State(2)));
  queue.clear();
  display.Clear();
  tasks.RunUntilIdle();
  EXPECT_EQ(replies, 2);
  EXPECT_EQ(link.server.ReadCommand().value(), ack.Encode());
  EXPECT_EQ(link.server.ReadCommand().value(), R"({"op":"audioAck","view":1})");
  EXPECT_TRUE(link.peer.input.empty());
}

TEST_F(PreviewTest, ReadBoundaryExcludesCommandWrittenDuringFrame) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  ASSERT_TRUE(Wheel(-10));
  Write();
  link.on_read = base::BindLambdaForTesting([&] { Write(); });
  Frame future{.commit = 2, .base = 1, .ack = 2};
  EXPECT_EQ(std::get<PageResult>(Deliver(future.Json())).error(),
            PageError::kInvalid);
  EXPECT_TRUE(queue.empty());
}

TEST_F(PreviewTest, OlderAckDoesNotWaitForUnrelatedWrite) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  ASSERT_TRUE(Wheel(-10));
  Write();
  base::Thread writer("gallium test writer");
  ASSERT_TRUE(writer.Start());
  base::WaitableEvent delivered;
  base::WaitableEvent resume;
  link.on_body = base::BindLambdaForTesting([&] {
    delivered.Signal();
    resume.Wait();
  });
  writer.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        EXPECT_EQ(stream.Write(client, queue.front()), SessionStatus::kOk);
      }));
  delivered.Wait();
  Show({.commit = 2, .base = 1, .ack = 1});
  EXPECT_EQ(display.preview(), 970);
  // The newer ACK is readable before the racing write returns.
  link.on_read = base::BindLambdaForTesting([&] { resume.Signal(); });
  Show({.commit = 3, .base = 2, .ack = 2});
  writer.Stop();
  Paint();
}

TEST_F(PreviewTest, FailedWriteCannotAuthorizeAck) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  link.fail = true;
  EXPECT_EQ(stream.Write(client, queue.front()), SessionStatus::kDisconnected);
  display.Clear();
  EXPECT_FALSE(display.preview());
  Frame reply{.commit = 2, .base = 1, .ack = 1};
  EXPECT_EQ(std::get<PageResult>(Deliver(reply.Json())).error(),
            PageError::kInvalid);
}

TEST_F(PreviewTest, ResetAndLeaseLossRetireButLocalInvalidationDoesNot) {
  Show();
  Paint();
  ASSERT_TRUE(Wheel(-10));
  Write();
  display.InvalidateLease();
  Show({.commit = 2, .base = 1, .ack = 1});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(Write().contains("seq"));
  stream.Reset(1);
  display.Clear();
  Frame delayed{.commit = 3, .base = 2, .ack = 1};
  EXPECT_EQ(std::get<PageResult>(Deliver(delayed.Json())).error(),
            PageError::kWaiting);
  Show({.commit = 4, .epoch = 9});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_EQ(Write().FindInt("seq"), 1);
  Show({.commit = 5, .base = 4, .epoch = 0});
  EXPECT_FALSE(display.preview());
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(Write().contains("seq"));
  Frame retired{.commit = 6, .base = 5, .epoch = 9};
  EXPECT_EQ(std::get<PageResult>(Deliver(retired.Json())).error(),
            PageError::kInvalid);
}

TEST_F(PreviewTest, ViewClaimObserverAndConnectionBoundaries) {
  auto frame = std::get<PageResult>(Deliver(Frame{}.Json()));
  ASSERT_TRUE(frame.has_value());
  ASSERT_TRUE(display.Show(state, *frame));
  Paint();
  ASSERT_TRUE(Wheel(-10));
  Write();
  for (auto change : {State(1, 0), State(1, 14), State(2)}) {
    state = std::get<BrowserState>(Deliver(change));
    display.Clear();
    EXPECT_FALSE(display.Show(state, *frame));
    EXPECT_FALSE(Wheel(10));
  }
  BrowserStream resumed;
  resumed.Apply(State());
  EXPECT_EQ(std::get<PageResult>(resumed.Apply(Frame{.ack = 1}.Json())).error(),
            PageError::kInvalid);
}

TEST_F(PreviewTest, TwoLivePixelRefsBoundReplacementAndAllocationRefusal) {
  Show({.y = 1024, .lo = 512, .hi = 3584, .width = 2048, .height = 2048});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  SkBitmap old = display.bitmap();
  EXPECT_TRUE(old.isImmutable());
  EXPECT_EQ(old.rowBytes() * 3072, 24u * 1024 * 1024);
  Write();
  Show({.commit = 2, .epoch = 8});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  SkBitmap second = display.bitmap();
  Write();
  ASSERT_NE(old.pixelRef(), second.pixelRef());
  Show({.commit = 3, .epoch = 9});
  Paint();
  ASSERT_TRUE(Wheel(-10));
  EXPECT_FALSE(display.preview());
  EXPECT_FALSE(Write().contains("epoch"));
  CheckPixels(960);
  old.reset();
  second.reset();
  for (int i = 4; i < 32; ++i) {
    Show({.commit = i, .epoch = i + 10});
    Paint();
    ASSERT_TRUE(Wheel(10));
    EXPECT_EQ(display.preview(), 950);
    Write();
  }
}

}  // namespace
}  // namespace gallium
