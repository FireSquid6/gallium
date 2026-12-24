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
  Frame root = Example();
  Frame child = Example();

  bool Rejected() {
    return Compose(root, {{1, surface}}, {{surface, &child}})
        ->state.contains("error");
  }
};

TEST_F(ComposeTest, RequiresExactLiveSinkAndBothSequences) {
  for (const viz::SurfaceId& other :
       {viz::SurfaceId({1, 3}, {3, 4, token}),
        viz::SurfaceId({1, 2}, {2, 4, token}),
        viz::SurfaceId({1, 2}, {3, 5, token}),
        viz::SurfaceId({1, 2}, {3, 4, base::UnguessableToken::Create()})}) {
    EXPECT_TRUE(Compose(root, {{1, other}}, {{surface, &child}})
                    ->state.contains("error"));
  }
  EXPECT_TRUE(Compose(root, {{1, surface}}, {})->state.contains("error"));
  EXPECT_TRUE(Compose(root, {{2, surface}}, {{surface, &child}})
                  ->state.contains("error"));
  child.state.Set("width", 41);
  EXPECT_TRUE(Rejected());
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
  auto result = Compose(root, {{1, surface}}, {{surface, &child}});
  ASSERT_FALSE(result->state.contains("error"));
  EXPECT_EQ(*geometry,
            *result->state.FindListByDottedPath("layers.1.geometry"));
  const auto* paint = result->state.FindListByDottedPath("layers.1.ops");
  ASSERT_EQ(8u, paint->size());
  EXPECT_EQ((*ops)[0], (*paint)[5]);
  EXPECT_TRUE(root.state.FindListByDottedPath("layers.1.ops")->empty());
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
