// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/browser.h"

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "crypto/hash.h"
#include "gallium/client/local_file.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

constexpr std::string_view kFirst =
    R"({"view":1,"commit":1,"base":0,"width":800,"height":600,
        "order":[],"layers":[],"assets":{}})";

std::string State(std::string_view view,
                  std::string_view claim = "13",
                  std::string_view control = "true") {
  return base::StrCat({R"({"kind":"state","view":)", view,
                       R"(,"title":"A","url":"http://localhost/","back":false,
                       "forward":true,"loading":false,"control":)",
                       control, R"(,"claim":)", claim,
                       R"(,"tabs":[{"view":1,"title":"A","claimed":true},
                       {"view":2,"title":"B","claimed":true}]})"});
}

TEST(BrowserTest, InspectorRequiresCurrentTicketAndBoundedPlainRows) {
  BrowserStream stream;
  auto state = State("1");
  state.pop_back();
  auto packet = [](std::string_view rows) {
    return base::StrCat(
        {R"({"kind":"inspection","view":1,"claim":13,"ticket":7,"dom":)", rows,
         R"(,"console":["log: hi"]})"});
  };
  auto invalid = [&](std::string_view rows) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(packet(rows))).error(),
              PageError::kInvalid);
  };
  stream.Apply(State("1"));
  invalid("[]");
  stream.Apply(state + R"(,"ticket":7})");
  EXPECT_EQ(
      std::get<Inspection>(stream.Apply(packet(R"(["html"])"))).dom.front(),
      "html");
  invalid(R"([{"objectId":"x"}])");
  invalid(R"(["x\ny"])");
  invalid("[\"" + std::string(769, 'x') + "\"]");
  stream.Apply(state + R"(,"ticket":8})");
  invalid("[]");
}

TEST(BrowserTest, ScrollRequiresMatchingControllerViewAndClaim) {
  constexpr std::string_view frame =
      R"({"view":1,"commit":1,"base":0,"width":40,"height":30,
    "scroll":{"epoch":7,"claim":13,"window":8,"ack":0,"movers":[2],
              "y":0,"max":100,"lo":0,"hi":60},
    "order":[1,2],"layers":[{"id":1,"geometry":[0,0,40,30,1,0,0,1,0,0,40,30,1],
    "ops":[["rect",0,0,40,30,"FFFFFFFF",true]]},
    {"id":2,"geometry":[0,0,40,30,1,0,0,1,0,0,40,130,1],
    "ops":[["rect",0,0,40,60,"FF00FF00",true]]}],"assets":{}})";
  BrowserStream stream;
  for (auto state : {State("1", "0", "false"), State("2"), State("1", "14")}) {
    stream.Apply(state);
    EXPECT_EQ(std::get<PageResult>(stream.Apply(frame)).error(),
              PageError::kInvalid);
  }
  stream.Apply(State("1"));
  auto result = std::get<PageResult>(stream.Apply(frame));
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->scroll);
  EXPECT_EQ(result->scroll->claim, 13);
  stream.Apply(State("2"));
  stream.Apply(State("1", "14"));
  std::string replacement(frame);
  replacement.replace(replacement.find("13,"), 2, "14");
  replacement.replace(replacement.find("\"commit\":1"), 10, "\"commit\":3");
  EXPECT_EQ(std::get<PageResult>(stream.Apply(replacement)).error(),
            PageError::kInvalid);
  replacement.replace(replacement.find("\"epoch\":7"), 9, "\"epoch\":8");
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(replacement)).has_value());
  constexpr std::string_view delta =
      R"({"view":1,"commit":4,"base":3,"width":40,"height":30,
    "scroll":{"epoch":8,"claim":14,"window":8,"ack":2,"movers":[2],
              "y":0,"max":100,"lo":0,"hi":60},"layers":[],"assets":{}})";
  // This receiver has not sent any sequenced commands.
  EXPECT_EQ(std::get<PageResult>(stream.Apply(delta)).error(),
            PageError::kInvalid);
  EXPECT_EQ(
      std::get<PageResult>(
          stream.Apply(R"({"view":1,"commit":5,"base":4,"width":40,"height":30,
    "scroll":{"epoch":8,"claim":14,"window":8,"ack":1,"movers":[2],
              "y":0,"max":100,"lo":0,"hi":60},"layers":[],"assets":{}})"))
          .error(),
      PageError::kInvalid);
}

TEST(BrowserTest, PermissionRequiresControllerAndMatchingOrigin) {
  BrowserStream stream;
  auto prompt = [](std::string state, std::string_view origin) {
    state.pop_back();
    return base::StrCat({state, R"(,"windowManagement":{"origin":")", origin,
                         R"(","token":"0123456789ABCDEF0123456789ABCDEF"}})"});
  };
  for (auto invalid : {prompt(State("1", "0", "false"), "http://localhost"),
                       prompt(State("1"), "http://localhost:81")}) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(invalid)).error(),
              PageError::kInvalid);
  }
  auto state = std::get<BrowserState>(
      stream.Apply(prompt(State("1"), "http://localhost")));
  EXPECT_EQ(state.permission_origin, "http://localhost");
  EXPECT_TRUE(std::get<BrowserState>(stream.Apply(State("1")))
                  .permission_token.empty());
}

TEST(BrowserTest, FileRequiresControllerAndFreshIdWithoutPaths) {
  BrowserStream stream;
  constexpr std::string_view prompt =
      R"({"kind":"file","view":1,"claim":13,"id":1,"action":"save","origin":"http://localhost","size":2})";
  auto rejected = [&](std::string_view json) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(json)).error(),
              PageError::kInvalid);
  };
  stream.Apply(State("1", "0", "false"));
  rejected(prompt);
  stream.Apply(State("1"));
  constexpr std::string_view data =
      R"({"kind":"file","view":1,"claim":13,"id":1,"action":"data","data":"AP8=","size":2})";
  rejected(data);
  EXPECT_EQ(std::get<FileMessage>(stream.Apply(prompt)).id, 1);
  rejected(prompt);
  rejected(
      R"({"kind":"file","view":1,"claim":13,"id":2,"action":"open","path":"/etc/passwd","size":0})");
  rejected(
      R"({"kind":"file","view":1,"claim":13,"id":2,"action":"save","origin":"http://localhost","size":65537})");
  rejected(
      R"({"kind":"file","view":1,"claim":13,"id":1,"action":"data","data":"AP8=","size":3})");
  EXPECT_EQ(std::get<FileMessage>(stream.Apply(data)).bytes,
            std::string("\0\xff", 2));
  rejected(data);
}

TEST(BrowserTest, LocalFilesNoOverwriteOrSymlinkTraversal) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  auto file = dir.GetPath().Append("test.bin");
  auto link = dir.GetPath().Append("link");
  std::string bytes(65536, '\xff');
  bytes.front() = '\0';
  EXPECT_TRUE(SaveDownload(file, bytes));
  EXPECT_FALSE(SaveDownload(file, "overwrite"));
  std::string saved;
  ASSERT_TRUE(base::ReadFileToString(file, &saved));
  EXPECT_EQ(bytes, saved);
  auto upload = ReadUpload(file);
  ASSERT_TRUE(upload);
  EXPECT_EQ(upload->FindInt("size"), 65536);
  EXPECT_FALSE(ReadUpload(dir.GetPath()));
  ASSERT_TRUE(base::CreateSymbolicLink(dir.GetPath(), link));
  EXPECT_FALSE(ReadUpload(link.Append("test.bin")));
  EXPECT_FALSE(SaveDownload(link.Append("new"), "bytes"));
  EXPECT_FALSE(SaveDownload(link, "overwrite"));
  ASSERT_TRUE(base::AppendToFile(file, "x"));
  EXPECT_FALSE(ReadUpload(file));
}

TEST(BrowserTest, AudioRequiresCurrentControllerAndIncreasingClock) {
  BrowserStream stream;
  constexpr std::string_view packet =
      R"({"kind":"audio","view":1,"claim":13,"layer":7,"ticks":9,"pcm":""})";
  auto rejected = [&](std::string_view json) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(json)).error(),
              PageError::kInvalid);
  };
  rejected(packet);
  stream.Apply(State("1", "0", "false"));
  rejected(packet);
  stream.Apply(State("1"));
  EXPECT_TRUE(std::get<AudioPacket>(stream.Apply(packet)).pcm.empty());
  rejected(
      R"({"kind":"audio","view":1,"claim":13,"player":-1,"ticks":10,"pcm":""})");
  rejected(
      R"({"kind":"audio","view":1,"claim":13,"layer":7,"player":0,"ticks":10,"pcm":""})");
  rejected(packet);
  rejected(
      R"({"kind":"audio","view":1,"claim":13,"layer":7,"ticks":10,"pcm":"AA=="})");
  rejected(
      R"({"kind":"audio","view":1,"claim":14,"layer":7,"ticks":10,"pcm":""})");
  auto standalone = stream.Apply(
      R"({"kind":"audio","view":1,"claim":13,"player":0,"ticks":10,"pcm":"AAAAAA=="})");
  EXPECT_EQ(std::get<AudioPacket>(standalone).player, 0);
  stream.Apply(State("2"));
  rejected(
      R"({"kind":"audio","view":1,"claim":13,"layer":7,"ticks":11,"pcm":""})");
  rejected(
      R"({"kind":"audio","view":1,"claim":13,"player":0,"ticks":11,"pcm":""})");
}

TEST(BrowserTest, StandaloneGrantNeedsNoVideoOrImage) {
  BrowserStream stream;
  stream.Apply(State("1"));
  auto result = std::get<PageResult>(
      stream.Apply(base::StrCat({R"({"audioPlayer":0,)", kFirst.substr(1)})));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->audio_player, 0);
  EXPECT_EQ(result->video_layer, 0);
}

TEST(BrowserTest, StateMustPrecedeRenderAndTabSwitchDropsBaseline) {
  BrowserStream stream;
  auto first = kFirst;
  EXPECT_EQ(std::get<PageResult>(stream.Apply(first)).error(),
            PageError::kInvalid);
  auto state = std::get<BrowserState>(stream.Apply(State("1")));
  EXPECT_TRUE(state.forward);
  EXPECT_EQ(state.tabs.size(), 2u);
  EXPECT_TRUE(std::get<PageResult>(stream.Apply(first)).has_value());
  stream.Apply(State("1"));
  EXPECT_TRUE(std::get<PageResult>(
                  stream.Apply(
                      R"({"view":1,"commit":2,"base":1,"width":800,"height":600,
                  "layers":[],"assets":{}})"))
                  .has_value());
  stream.Apply(State("2"));
  EXPECT_EQ(std::get<PageResult>(stream.Apply(first)).error(),
            PageError::kInvalid);
  EXPECT_EQ(std::get<PageResult>(
                stream.Apply(
                    R"({"view":2,"commit":3,"base":2,"width":800,"height":600,
                  "layers":[],"assets":{}})"))
                .error(),
            PageError::kNeedReset);
  stream.Apply(State("1"));
  EXPECT_TRUE(std::get<PageResult>(stream.Apply(first)).has_value());
}

TEST(BrowserTest, WaitEndsPendingResetAndAcceptsOnlyAFreshBase) {
  BrowserStream stream;
  stream.Apply(State("1"));
  auto first = kFirst;
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(first)).has_value());
  EXPECT_EQ(std::get<PageResult>(
                stream.Apply(R"({"view":1,"commit":2,"error":"waiting"})"))
                .error(),
            PageError::kWaiting);
  EXPECT_EQ(std::get<PageResult>(
                stream.Apply(
                    R"({"view":1,"commit":3,"base":1,"width":800,"height":600,
                  "layers":[],"assets":{}})"))
                .error(),
            PageError::kNeedReset);
  EXPECT_TRUE(
      std::get<PageResult>(stream.Apply(
                               R"({"view":1,"commit":4,"base":0,"width":800,
                  "height":600,"order":[],"layers":[],"assets":{}})"))
          .has_value());
}

TEST(BrowserTest, InlineFrameCannotCrossResetNavigationOrView) {
  constexpr std::string_view body = R"(["image",1,1,"FrZq/w=="])";
  const auto hash = base::HexEncodeLower(crypto::hash::Sha256(body));
  auto full = [&](std::string_view commit, bool introduce) {
    const auto asset = introduce ? base::StrCat({"\"", hash, "\":", body}) : "";
    return base::StrCat({R"({"view":1,"commit":)", commit,
                         R"(,"base":0,"width":10,"height":10,"order":[1],
        "layers":[{"id":1,"geometry":[0,0,10,10,1,0,0,1,0,0,10,10,1],
        "ops":[["image",0,0,10,10,")",
                         hash, R"("]]}],"assets":{)", asset, "}}"});
  };
  BrowserStream stream;
  stream.Apply(State("1"));
  auto page = std::get<PageResult>(stream.Apply(full("1", true)));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(5, 5), 0xff16b66au);
  stream.Reset(1);
  auto late = stream.Apply(R"({"view":1,"commit":2,"base":1,"width":10,
      "height":10,"layers":[],"assets":{}})");
  EXPECT_EQ(std::get<PageResult>(late).error(), PageError::kWaiting);
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(full("3", true))).has_value());
  auto navigation = stream.Apply(R"({"view":1,"commit":4,"error":"waiting"})");
  EXPECT_EQ(std::get<PageResult>(navigation).error(), PageError::kWaiting);
  EXPECT_EQ(std::get<PageResult>(stream.Apply(full("5", false))).error(),
            PageError::kInvalid);
  stream.Apply(State("2"));
  EXPECT_EQ(std::get<PageResult>(stream.Apply(full("6", true))).error(),
            PageError::kInvalid);
}

TEST(BrowserTest, ImageCreditIsViewScopedAndDoesNotRequireControl) {
  BrowserStream stream;
  auto observer =
      std::get<BrowserState>(stream.Apply(State("1", "0", "false")));
  EXPECT_FALSE(EncodeCommand(observer, "imageAck"));
  EXPECT_FALSE(EncodeCommand(observer, "need"));
  ImageChunks batch{
      {1, "r0123456789abcdef0123456789abcdef"},
      1,
      1,
      base::DictValue().Set("t0123456789abcdef0123456789abcdef", "AAAA")};
  auto json = *batch.Encode();
  auto duplicate = "{\"commit\":1," + json.substr(1);
  stream.Reset(1);
  EXPECT_EQ(std::get<PageResult>(stream.Apply(duplicate)).error(),
            PageError::kInvalid);
  auto drained = std::get<ImageProgress>(stream.Apply(json));
  EXPECT_FALSE(drained.page);
  EXPECT_EQ(drained.credit.Encode(), batch.credit.Encode());
  EXPECT_EQ(std::get<PageResult>(stream.Apply(json)).error(),
            PageError::kInvalid);
  stream.Apply(State("2"));
  batch.credit.receipt.back() = '0';
  auto late = std::get<ImageProgress>(stream.Apply(*batch.Encode()));
  EXPECT_FALSE(late.page);
  EXPECT_EQ(late.credit.Encode(), batch.credit.Encode());
  auto stale =
      stream.Apply(R"({"kind":"images","view":1,"commit":1,"chunks":{}})");
  EXPECT_EQ(std::get<PageResult>(stale).error(), PageError::kInvalid);
}

TEST(BrowserTest, ClaimAndBaselineChangesDrainOnlyOldDelivery) {
  BrowserStream stream;
  stream.Apply(State("1"));
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(kFirst)).has_value());
  stream.Apply(State("1", "0", "false"));
  ImageChunks old{
      {1, "r0123456789abcdef0123456789abcdef"},
      1,
      1,
      base::DictValue().Set("t0123456789abcdef0123456789abcdef", "AAAA")};
  EXPECT_FALSE(std::get<ImageProgress>(stream.Apply(*old.Encode())).page);
  auto full = std::string(kFirst);
  full.replace(full.find("commit\":1"), 9, "commit\":2");
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(full)).has_value());
  old.credit.receipt.back() = '1';
  EXPECT_FALSE(std::get<ImageProgress>(stream.Apply(*old.Encode())).page);
  old.credit.receipt.back() = '2';
  old.generation = old.commit = 2;
  EXPECT_EQ(std::get<PageResult>(stream.Apply(*old.Encode())).error(),
            PageError::kInvalid);
}

TEST(BrowserTest, EmptySessionDropsPageAndAllowsOnlySessionCommands) {
  BrowserStream stream;
  stream.Apply(State("1"));
  auto page = kFirst;
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(page)).has_value());
  auto empty = std::get<BrowserState>(stream.Apply(
      R"({"kind":"state","view":0,"tabs":[],"url":"","title":"","back":false,
          "forward":false,"loading":false,"control":false,"claim":0})"));
  EXPECT_TRUE(empty.tabs.empty());
  EXPECT_EQ(std::get<PageResult>(stream.Apply(page)).error(),
            PageError::kInvalid);
  EXPECT_EQ(std::get<PageResult>(stream.Apply(R"({"view":0})")).error(),
            PageError::kInvalid);
  for (auto op : {"closeTab", "selectTab", "reset", "reload", "takeover"}) {
    EXPECT_FALSE(EncodeCommand(empty, op));
  }
  for (auto op : {"newTab", "destroySession"}) {
    auto command = EncodeCommand(empty, op);
    ASSERT_TRUE(command);
    auto decoded = base::JSONReader::ReadDict(*command, base::JSON_PARSE_RFC);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->FindInt("view"), 0);
    EXPECT_EQ(*decoded->FindString("op"), op);
  }
  stream.Apply(State("1"));
  EXPECT_TRUE(std::get<PageResult>(stream.Apply(page)).has_value());
}

TEST(BrowserTest, RemovedSelectionKeepsTabListWithoutAuthorityOrRender) {
  BrowserStream stream;
  stream.Apply(State("1"));
  ASSERT_TRUE(std::get<PageResult>(stream.Apply(kFirst)).has_value());
  auto missing = std::get<BrowserState>(stream.Apply(
      R"({"kind":"state","view":0,"url":"","title":"","back":false,
          "forward":false,"loading":false,"control":false,"claim":0,
          "tabs":[{"view":2,"title":"B","claimed":true}]})"));
  ASSERT_EQ(missing.tabs.size(), 1u);
  EXPECT_EQ(missing.tabs.front().title, "B");
  EXPECT_EQ(std::get<PageResult>(stream.Apply(kFirst)).error(),
            PageError::kInvalid);
  for (auto op : {"mouse", "key", "paste", "resize", "takeover", "reset"}) {
    EXPECT_FALSE(EncodeCommand(missing, op));
  }
  auto command =
      EncodeCommand(missing, "selectTab", base::DictValue().Set("target", 2));
  ASSERT_TRUE(command);
  auto decoded = base::JSONReader::ReadDict(*command, base::JSON_PARSE_RFC);
  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded->FindInt("view"), 0);
  EXPECT_EQ(decoded->FindInt("target"), 2);
  EXPECT_FALSE(decoded->contains("claim"));
}

TEST(BrowserTest, ReconnectBackoffIsCappedResettableAndCancellable) {
  base::test::TaskEnvironment tasks(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ReconnectTimer timer;
  int attempts = 0;
  auto retry = base::BindLambdaForTesting([&] { ++attempts; });
  for (int seconds : {1, 2, 4, 8, 16, 30, 30}) {
    const int before = attempts;
    timer.Schedule(retry);
    tasks.FastForwardBy(base::Seconds(seconds) - base::Milliseconds(1));
    EXPECT_EQ(attempts, before);
    tasks.FastForwardBy(base::Milliseconds(1));
    EXPECT_EQ(attempts, before + 1);
  }
  timer.Schedule(retry);
  timer.Reset();
  tasks.FastForwardBy(base::Minutes(1));
  EXPECT_EQ(attempts, 7);
  timer.Schedule(retry);
  tasks.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(attempts, 8);
}

TEST(BrowserTest, DestructionIsDistinctFromConnectionLossAndClearsView) {
  BrowserStream stream;
  stream.Apply(State("1"));
  EXPECT_TRUE(std::holds_alternative<SessionDestroyed>(
      stream.Apply(R"({"kind":"sessionDestroyed"})")));
  EXPECT_EQ(std::get<PageResult>(stream.Apply(R"({"view":1})")).error(),
            PageError::kInvalid);
}

TEST(BrowserTest, ValidatesSelectedViewAndClipboardIntent) {
  BrowserStream stream;
  for (auto view : {"0", "3", "false"}) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(State(view))).error(),
              PageError::kInvalid);
  }
  stream.Apply(State("1"));
  EXPECT_EQ(
      std::get<PageResult>(
          stream.Apply(R"({"kind":"clipboard","view":1,"text":"unsolicited"})"))
          .error(),
      PageError::kInvalid);
  auto reply = std::get<ClipboardText>(
      stream.Apply(R"({"kind":"clipboard","view":1,"intent":4,"text":"λ"})"));
  EXPECT_EQ(reply.intent, 4);
  EXPECT_EQ(reply.text, "λ");
}

TEST(BrowserTest, ValidatesClaimAndScopesCommandsToCurrentController) {
  BrowserStream stream;
  for (const auto& invalid : {State("1", "0"), State("1", "-1"),
                              State("1", "true"), State("1", "1", "false")}) {
    EXPECT_EQ(std::get<PageResult>(stream.Apply(invalid)).error(),
              PageError::kInvalid);
  }
  auto observer =
      std::get<BrowserState>(stream.Apply(State("1", "0", "false")));
  auto controller = std::get<BrowserState>(stream.Apply(State("1", "14")));
  for (std::string_view op :
       {"closeTab", "reload", "back", "forward", "mouse", "wheel", "key",
        "copy", "cut", "resize", "paste", "navigate"}) {
    base::DictValue fields;
    if (op == "resize") {
      fields.Set("width", 1);
      fields.Set("height", 2048);
    } else if (op == "paste") {
      fields.Set("text", "hello");
    } else if (op == "navigate") {
      fields.Set("url", "http://localhost/");
    }
    EXPECT_FALSE(EncodeCommand(observer, op, fields.Clone()));
    auto command = EncodeCommand(controller, op, fields.Clone());
    ASSERT_TRUE(command);
    auto decoded = base::JSONReader::ReadDict(*command, base::JSON_PARSE_RFC);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->FindInt("view"), 1);
    EXPECT_EQ(decoded->FindInt("claim"), 14);
  }
  for (std::string_view op :
       {"takeover", "reset", "selectTab", "newTab", "destroySession"}) {
    base::DictValue fields;
    if (op == "selectTab") {
      fields.Set("target", 2);
    }
    auto command = EncodeCommand(observer, op, std::move(fields));
    ASSERT_TRUE(command);
    auto decoded = base::JSONReader::ReadDict(*command, base::JSON_PARSE_RFC);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->FindInt("view"), 1);
    EXPECT_FALSE(decoded->contains("claim"));
  }
  for (int bad : {0, 2049}) {
    EXPECT_FALSE(
        EncodeCommand(controller, "resize",
                      base::DictValue().Set("width", bad).Set("height", 100)));
  }
}

TEST(BrowserTest, CommandsRespectControlViewAndTextLimits) {
  BrowserState state;
  EXPECT_FALSE(EncodeCommand(state, "reset"));
  state.view = 7;
  EXPECT_FALSE(EncodeCommand(state, "reload"));
  EXPECT_FALSE(EncodeCommand(state, "closeTab"));
  EXPECT_TRUE(EncodeCommand(state, "newTab"));
  EXPECT_TRUE(EncodeCommand(state, "destroySession"));
  EXPECT_TRUE(
      EncodeCommand(state, "selectTab", base::DictValue().Set("target", 2)));
  state.claim = 42;
  EXPECT_TRUE(EncodeCommand(state, "closeTab"));
  auto command = EncodeCommand(
      state, "navigate", base::DictValue().Set("url", "http://localhost/"));
  ASSERT_TRUE(command);
  auto decoded = base::JSONReader::ReadDict(*command, base::JSON_PARSE_RFC);
  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded->FindInt("view"), 7);
  EXPECT_EQ(*decoded->FindString("url"), "http://localhost/");
  EXPECT_FALSE(EncodeCommand(
      state, "navigate",
      base::DictValue().Set("url", std::string(kUrlLimit + 1, 'x'))));
  EXPECT_FALSE(EncodeCommand(
      state, "paste",
      base::DictValue().Set("text", std::string(kClipboardLimit + 1, 'x'))));
  EXPECT_FALSE(EncodeCommand(
      state, "paste",
      base::DictValue().Set("text", std::string(kClipboardLimit, '\n'))));
}

TEST(BrowserTest, MapsScaledImageAndClampsCapturedReleaseOnly) {
  gfx::Size viewport(800, 600);
  EXPECT_TRUE(FitPage(viewport, {1200, 1000}) == gfx::Size(1200, 900));
  EXPECT_TRUE(FitPage(viewport, {600, 300}) == gfx::Size(400, 300));
  EXPECT_TRUE(FitPage(viewport, {}).IsEmpty());
  gfx::Rect image(30, 20, 400, 300);
  EXPECT_FALSE(ViewportPoint(viewport, image, {29, 20}, false));
  EXPECT_FALSE(ViewportPoint(viewport, image, {430, 320}, false));
  EXPECT_TRUE(ViewportPoint(viewport, image, {230, 170}, false) ==
              gfx::Point(400, 300));
  EXPECT_TRUE(ViewportPoint(viewport, image, {0, 500}, true) ==
              gfx::Point(0, 598));
  EXPECT_FALSE(ViewportPoint(viewport, {}, {}, true));
}

}  // namespace
}  // namespace gallium
