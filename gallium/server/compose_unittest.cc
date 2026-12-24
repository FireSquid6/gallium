// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include "base/json/json_reader.h"
#include "base/unguessable_token.h"
#include "gallium/protocol/session.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {
Frame Example() {
  auto state = base::JSONReader::ReadDict(R"({
    "width":40,"height":30,"order":[1],"assets":{},
    "layers":{"1":{"id":1,"geometry":[0,0,40,30,1,0,0,1,0,0,40,30,1],"ops":[]}}
  })",
                                          base::JSON_PARSE_RFC);
  return {1, std::move(*state)};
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
    return Compose(main, root, {{1, surface}}, {{surface, {main, &child, {}}}})
        ->state.contains("error");
  }
};

TEST_F(ComposeTest, RequiresExactLiveSinkAndBothSequences) {
  for (const viz::SurfaceId& other :
       {viz::SurfaceId({1, 3}, {3, 4, token}),
        viz::SurfaceId({1, 2}, {2, 4, token}),
        viz::SurfaceId({1, 2}, {3, 5, token}),
        viz::SurfaceId({1, 2}, {3, 4, base::UnguessableToken::Create()})}) {
    EXPECT_TRUE(
        Compose(main, root, {{1, other}}, {{surface, {main, &child, {}}}})
            ->state.contains("error"));
  }
  EXPECT_TRUE(Compose(main, root, {{1, surface}}, {})->state.contains("error"));
  EXPECT_TRUE(
      Compose(main, root, {{2, surface}}, {{surface, {main, &child, {}}}})
          ->state.contains("error"));
  child.state.Set("width", 41);
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, HitRequiresCurrentComposedEdgeAndClippedTransform) {
  auto* geometry = root.state.FindListByDottedPath("layers.1.geometry");
  (*geometry)[4] = base::Value(2);
  (*geometry)[8] = base::Value(10);
  InputSlots slots;
  Compose(main, root, {{1, surface}}, {{surface, {main, &child, {}}}}, &slots);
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
                  .Append("FF00FF00"));
  auto result =
      Compose(main, root, {{1, surface}}, {{surface, {main, &child, {}}}});
  ASSERT_FALSE(result->state.contains("error"));
  EXPECT_EQ(*geometry,
            *result->state.FindListByDottedPath("layers.1.geometry"));
  const auto* paint = result->state.FindListByDottedPath("layers.1.ops");
  ASSERT_EQ(8u, paint->size());
  EXPECT_EQ((*ops)[0], (*paint)[5]);
  EXPECT_TRUE(root.state.FindListByDottedPath("layers.1.ops")->empty());
}

TEST_F(ComposeTest, MissingMediaRequiresOneWholeRootLayer) {
  auto* ops = child.state.FindListByDottedPath("layers.1.ops");
  ops->Append(base::ListValue().Append("missing-media"));
  auto rejected = [&] {
    return Compose(main, child, {}, {})->state.contains("error");
  };
  EXPECT_FALSE(rejected());
  EXPECT_TRUE(Rejected());  // The same layer inside a child frame.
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

TEST_F(ComposeTest, RequiresExactBrowserEdgeAtEveryHop) {
  Frame grandchild = Example();
  auto* paint = grandchild.state.FindListByDottedPath("layers.1.ops");
  paint->Append(base::ListValue()
                    .Append("rect")
                    .Append(0)
                    .Append(0)
                    .Append(10)
                    .Append(10)
                    .Append("FFFF0000"));
  std::map<viz::SurfaceId, ChildFrame> children{
      {surface, {main, &child, {{1, leaf}}}},
      {leaf, {surface, &grandchild, {}}}};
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
  children.emplace(extra, ChildFrame{leaf, &root, {}});
  paint->clear();
  EXPECT_TRUE(compose()->state.contains("error"));
  children.erase(leaf);
  EXPECT_TRUE(compose()->state.contains("error"));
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
  EXPECT_FALSE(ValidFrame(pending->state));
}

TEST_F(ComposeTest, NestedOmissionStillRequiresExactGeneration) {
  ChildFrame middle{main, &child, {{1, leaf}}};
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
    return Compose(main, root, {{1, surface}},
                   {{surface, {main, &child, {{1, leaf}}}},
                    {leaf, {surface, &grandchild, {}}}});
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

TEST_F(ComposeTest, RejectsClipEscapeAndChargesBrowserCommands) {
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  paint->Append(base::ListValue().Append("restore"));
  paint->Append(base::ListValue().Append("save"));
  EXPECT_TRUE(Rejected());
  paint->clear();
  for (size_t index = 0; index < kMaxPaintOps; ++index) {
    paint->Append(
        base::ListValue().Append("clip").Append(0).Append(0).Append(1).Append(
            1));
  }
  EXPECT_TRUE(Rejected());
}

TEST_F(ComposeTest, OnlyStaticBodiesExtendCaptureAndEachDrawCosts) {
  const std::string id(64, 'a');
  auto* assets = child.state.FindDict("assets");
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  EXPECT_FALSE(ValidCapture(child.state, kMaxSnapshotBytes + 1));
  const size_t encoded = (kMaxImageBytes + 2) / 3 * 4;
  assets->Set(id,
              base::ListValue().Append("static").Append(512).Append(512).Append(
                  std::string(encoded, 'A')));
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(1)
                  .Append(1)
                  .Append(id);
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
  auto* assets = child.state.FindDict("assets");
  assets->Set(
      "id",
      base::ListValue().Append("image").Append(512).Append(512).Append("data"));
  auto* paint = child.state.FindListByDottedPath("layers.1.ops");
  auto draw = base::ListValue()
                  .Append("image")
                  .Append(0)
                  .Append(0)
                  .Append(1)
                  .Append(1)
                  .Append("id");
  paint->Append(draw.Clone());
  EXPECT_FALSE(Rejected());
  root.state.FindDict("assets")->Set("id", base::ListValue());
  EXPECT_TRUE(Rejected());
  root.state.FindDict("assets")->clear();
  paint->Append(std::move(draw));
  EXPECT_TRUE(Rejected());
}
}  // namespace
}  // namespace gallium
