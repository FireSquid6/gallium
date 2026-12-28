// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/snapshot.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

constexpr std::string_view kImage = R"(["image",1,1,"AAD//w=="])";
constexpr std::string_view kPath =
    R"(["path",[["M",0,0],["L",20,0],["Q",20,10,20,40],["C",10,40,5,40,0,40],["Z"]]])";
constexpr std::string_view kRed = R"(["rect",0,0,80,80,"ffff0000",true])";

std::string Id(std::string_view asset) {
  return "\"" + base::HexEncodeLower(crypto::hash::Sha256(asset)) + "\"";
}

std::string ImageOp(std::string_view asset) {
  return base::StrCat({R"(["image",50,50,10,10,)", Id(asset), "]"});
}

std::string Full(std::string_view ops, std::string_view assets = "") {
  return base::StrCat({R"({"commit":1,"base":0,"width":960,"height":540,
    "order":[1],"layers":[{"id":1,
    "geometry":[0,0,960,540,1,0,0,1,0,0,960,540,1],"ops":[)",
                       ops, R"(]}],"assets":{)", assets, "}}"});
}

TEST(SnapshotTest, ScrollProofIsStrictAndNeverInheritedAcrossDeltas) {
  const std::string full = R"({"commit":1,"base":0,"width":40,"height":30,
    "scroll":{"epoch":7,"claim":2,"window":8,"ack":0,"movers":[2],
              "y":0,"max":100,"lo":0,"hi":60},
    "order":[1,2],"layers":[{"id":1,"geometry":[0,0,40,30,1,0,0,1,0,0,40,30,1],
    "ops":[["rect",0,0,40,30,"FFFFFFFF",true]]},
    {"id":2,"geometry":[0,0,40,30,1,0,0,1,0,0,40,130,1],
    "ops":[["rect",0,0,40,60,"FF00FF00",true]]}],"assets":{}})";
  RenderStream stream;
  auto first = stream.Apply(full);
  ASSERT_TRUE(first.has_value());
  ASSERT_TRUE(first->scroll);
  EXPECT_EQ(first->scroll->window, 8);
  for (const char* movers : {"[2,2]", "[1]", "[3]", "[]", "null"}) {
    auto bad = full;
    bad.replace(bad.find("[2]"), 3, movers);
    EXPECT_FALSE(RenderStream().Apply(bad).has_value());
  }
  for (const char* value : {"29", "91", "2147483647", "45.5", "-1"}) {
    auto bad = full;
    bad.replace(bad.find("60"), 2, value);
    EXPECT_FALSE(RenderStream().Apply(bad).has_value());
  }
  auto next = stream.Apply(R"({"commit":2,"base":1,"width":40,"height":30,
    "layers":[],"assets":{}})");
  ASSERT_TRUE(next.has_value());
  EXPECT_FALSE(next->scroll);
  EXPECT_FALSE(stream
                   .Apply(R"({"commit":3,"base":2,"width":40,"height":30,
    "layers":[],"assets":{},"scroll":{"epoch":7,"claim":2,"window":8,"ack":1,
    "movers":[2],"y":0,"max":100,"lo":0,"hi":60}})")
                   .has_value());
  auto reset = full;
  reset.replace(reset.find("\"commit\":1"), 10, "\"commit\":4");
  EXPECT_FALSE(stream.Apply(reset).has_value());
}

TEST(SnapshotTest, UsesCapturedDimensionsAndRejectsInvalidSizes) {
  RenderStream stream;
  for (auto size :
       {"", R"("width":0,"height":1,)", R"("width":1,"height":2049,)",
        R"("width":2.5,"height":1,)", R"("width":1,)"}) {
    auto json = base::StrCat({R"({"commit":1,"base":0,)", size,
                              R"("order":[],"assets":{},"layers":[]})"});
    EXPECT_EQ(RenderStream().Apply(json).error(), PageError::kInvalid);
  }
  ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
  auto page = stream.Apply(R"({"commit":2,"base":0,"width":1,"height":2048,
                             "order":[],"assets":{},"layers":[]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.width(), 1);
  EXPECT_EQ(page->bitmap.height(), 2048);
  EXPECT_EQ(
      stream.Apply(R"({"commit":3,"error":"unsupported","width":1,"height":1})")
          .error(),
      PageError::kUnsupported);
}

TEST(SnapshotTest, RasterizesClippedTransformedPathsAndImageLocally) {
  RenderStream stream;
  auto ops = base::StrCat({kRed, R"(,["save"],["clip",10,10,20,20,true],
    ["matrix",0,1,-1,0,40,0],["path",10,0,"FF00FF00",)",
                           Id(kPath), R"(],["restore"],)", ImageOp(kImage)});
  auto assets =
      base::StrCat({Id(kImage), ":", kImage, ",", Id(kPath), ":", kPath});
  auto page = stream.Apply(Full(ops, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->bitmap.isImmutable());
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorGREEN);
  EXPECT_EQ(page->bitmap.getColor(35, 15), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(55, 55), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(90, 90), SK_ColorWHITE);
}

TEST(SnapshotTest, VideoRequiresExactlyOneBoundedZlibStream) {
  auto draw = [](std::string_view asset) {
    RenderStream stream;
    return stream.Apply(
        Full(ImageOp(asset), base::StrCat({Id(asset), ":", asset})));
  };
  // One independent stream of sixteen opaque red RGBA pixels.
  auto page = draw(R"(["video-zlib",4,4,"eAH7z8Dw/z8FGAAMbB/h"])");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(55, 55), SK_ColorRED);
  for (auto* invalid : {R"(["video-zlib",3,4,"eAH7z8Dw/z8FGAAMbB/h"])",
                        R"(["video-zlib",5,4,"eAH7z8Dw/z8FGAAMbB/h"])",
                        R"(["video-zlib",4,4,"eAH7z8Dw/z8FGAAMbB/hSg=="])",
                        R"(["video-zlib",4,4,"eAH7z8Dw/z8FGAAMbB8="])"}) {
    EXPECT_FALSE(draw(invalid).has_value());
  }
}

constexpr char kToken[] = "t0123456789abcdef0123456789abcdef";

ImageChunks Chunk(int commit, std::string_view part) {
  return {{1, "r0123456789abcdef0123456789abcdef"},
          1,
          commit,
          base::DictValue().Set(kToken, part)};
}

TEST(SnapshotTest, InlineAnimationAdvancesWhileStaticCreditIsHeld) {
  constexpr std::string_view red = R"(["image",1,1,"4DBA/w=="])";
  constexpr std::string_view amber = R"(["image",1,1,"/7Q1/w=="])";
  constexpr std::string_view green = R"(["image",1,1,"FrZq/w=="])";
  const auto id = Id(R"(["static",2,1,"/wAA/wD/AP8="])");
  const auto still = base::StrCat(
      {R"(["image",0,0,20,20,)", id, R"(,1,0,2,1,1,0,true,false])"});
  RenderStream stream;
  auto first =
      stream.Apply(Full(base::StrCat({still, ",", ImageOp(red)}),
                        base::StrCat({id, R"(:["pending",2,1,")", kToken,
                                      R"("],)", Id(red), ":", red})));
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->bitmap.getColor(55, 55), 0xffe03040u);
  ASSERT_TRUE(first->misses.Take(1));
  ASSERT_FALSE(stream.Images(Chunk(1, "/wAA")));

  // Skipped commits model captures coalesced before handoff. Each replacement
  // must retire the prior hash, even when the animation loops back to it.
  int commit = 1;
  auto replace = [&](std::string_view ops, std::string_view assets) {
    const int prior = commit;
    commit += 3;
    return stream.Apply(base::StrCat(
        {R"({"commit":)", base::NumberToString(commit), R"(,"base":)",
         base::NumberToString(prior), R"(,"width":960,"height":540,"layers":[
        {"id":1,"ops":[)",
         ops, R"(]}],"assets":{)", assets, "}}"}));
  };
  for (int i = 0; i < 32; ++i) {
    const auto frame = i % 2 ? green : amber;
    auto page = replace(base::StrCat({still, ",", ImageOp(frame)}),
                        base::StrCat({Id(frame), ":", frame}));
    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->bitmap.getColor(55, 55), i % 2 ? 0xff16b66au : 0xffffb435u);
    EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorLTGRAY);
    EXPECT_FALSE(page->misses.Take(1));
  }
  auto done = stream.Images(Chunk(commit, "/wD/AP8="));
  ASSERT_TRUE(done && done->has_value());
  EXPECT_EQ((*done)->bitmap.getColor(5, 5), SK_ColorGREEN);
  EXPECT_EQ((*done)->bitmap.getColor(55, 55), 0xff16b66au);
  EXPECT_EQ(first->bitmap.getColor(55, 55), 0xffe03040u);
  auto removed = replace("", "");
  ASSERT_TRUE(removed.has_value());
  EXPECT_EQ(removed->bitmap.getColor(55, 55), SK_ColorWHITE);
  EXPECT_EQ(replace(ImageOp(green), "").error(), PageError::kInvalid);
}

TEST(SnapshotTest, PendingImageSurvivesPaintAndReplaysLatestOrder) {
  const auto id = Id(R"(["static",2,1,"/wAA/wD/AP8="])");
  const auto image = base::StrCat(
      {R"(["image",0,0,20,20,)", id, R"(,1,0,2,1,1,0,true,false])"});
  auto full =
      Full(image, base::StrCat({id, R"(:["pending",2,1,")", kToken, R"("])"}));
  RenderStream stream;
  auto preview = stream.Apply(full);
  ASSERT_TRUE(preview.has_value());
  EXPECT_EQ(preview->bitmap.getColor(5, 5), SK_ColorLTGRAY);
  auto need = preview->misses.Take(1);
  ASSERT_TRUE(need);
  EXPECT_EQ(need->generation, 1);
  EXPECT_EQ(need->ids, std::vector<std::string>{kToken});
  EXPECT_FALSE(stream.Images(Chunk(1, "/wAA")));
  auto delta = stream.Apply(base::StrCat({
      R"({"commit":2,"base":1,"width":960,"height":540,"assets":{},
          "layers":[{"id":1,"ops":[)",
      image, R"(,["rect",10,0,10,20,"ffff0000",true]]}]})"}));
  ASSERT_TRUE(delta.has_value());
  EXPECT_EQ(delta->bitmap.getColor(5, 5), SK_ColorLTGRAY);
  EXPECT_EQ(delta->bitmap.getColor(15, 5), SK_ColorRED);
  EXPECT_FALSE(delta->misses.Take(1));
  auto done = stream.Images(Chunk(2, "/wD/AP8="));
  ASSERT_TRUE(done && done->has_value());
  EXPECT_EQ((*done)->bitmap.getColor(5, 5), SK_ColorGREEN);
  EXPECT_EQ((*done)->bitmap.getColor(15, 5), SK_ColorRED);
  auto hit = stream.Apply(R"({"commit":3,"base":2,"width":960,"height":540,
    "layers":[],"assets":{}})");
  ASSERT_TRUE(hit.has_value());
  EXPECT_FALSE(hit->misses.Take(1));
  EXPECT_EQ(hit->bitmap.getColor(5, 5), SK_ColorGREEN);
  EXPECT_EQ(stream.Images(Chunk(3, "/wAA"))->error(), PageError::kInvalid);
}

TEST(SnapshotTest, BatchesOnlyLiveMissesAcrossCrossingPaint) {
  std::string ops, assets;
  for (size_t index = 0; index <= kMaxDeliveryIds; ++index) {
    const auto id = Id(std::to_string(index));
    const auto token = "t" + id.substr(1, 32);
    if (index) {
      ops += ',';
      assets += ',';
    }
    ops += base::StrCat(
        {R"(["image",0,0,1,1,)", id, R"(,0,0,1,1,1,0,true,false])"});
    assets += base::StrCat({id, R"(:["pending",1,1,")", token, R"("])"});
  }
  RenderStream stream;
  auto first = stream.Apply(Full(ops, assets));
  ASSERT_TRUE(first.has_value());
  auto crossing = stream.Apply(R"({"commit":2,"base":1,"width":960,"height":540,
    "layers":[],"assets":{}})");
  ASSERT_TRUE(crossing.has_value());
  auto batch = first->misses.Take(4);
  ASSERT_TRUE(batch && batch->Encode());
  EXPECT_EQ(batch->ids.size(), kMaxDeliveryIds);
  auto last = crossing->misses.Take(4);
  ASSERT_TRUE(last && last->Encode());
  EXPECT_EQ(last->generation, 1);
  ASSERT_EQ(last->ids.size(), 1u);
  EXPECT_FALSE(std::ranges::contains(batch->ids, last->ids.front()));
  EXPECT_FALSE(first->misses.Take(4));
  EXPECT_FALSE(crossing->misses.Take(4));
}

TEST(SnapshotTest, DeliveryIsBoundToOneLiveHashAndGeneration) {
  const auto id = Id(R"(["static",1,1,"AAD//w=="])");
  const auto image =
      base::StrCat({R"(["image",0,0,1,1,)", id, R"(,0,0,1,1,1,0,true,false])"});
  const auto offer =
      base::StrCat({id, R"(:["pending",1,1,")", kToken, R"("])"});
  auto full = Full(image, offer);
  EXPECT_FALSE(
      RenderStream().Apply(Full(image, offer + "," + offer)).has_value());
  EXPECT_FALSE(RenderStream().Apply(Full(kRed, offer)).has_value());
  auto other = image;
  other.replace(other.find(id), id.size(), Id("other"));
  auto collision = Full(image + "," + other,
                        offer + "," + Id("other") + offer.substr(id.size()));
  EXPECT_FALSE(RenderStream().Apply(collision).has_value());
  auto reject = [&](ImageChunks chunk, bool request = true) {
    RenderStream stream;
    auto page = stream.Apply(full);
    ASSERT_TRUE(page.has_value());
    if (request) {
      ASSERT_TRUE(page->misses.Take(1));
    }
    EXPECT_EQ(stream.Images(chunk)->error(), PageError::kInvalid);
  };
  reject(Chunk(1, "AAD//w=="), /*request=*/false);
  reject(Chunk(2, "AAD//w=="));
  auto future = Chunk(2, "AAD//w==");
  future.generation = 2;
  reject(std::move(future));
  auto unknown = Chunk(1, "AAD//w==");
  unknown.chunks =
      base::DictValue().Set("t11111111111111111111111111111111", "AAD//w==");
  reject(std::move(unknown));
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(full)->misses.Take(1));
  ASSERT_TRUE(stream.Images(Chunk(1, "AAD//w=="))->has_value());
  auto removed = stream.Apply(R"({"commit":2,"base":1,"width":960,"height":540,
    "layers":[{"id":1,"ops":[]}],"assets":{}})");
  ASSERT_TRUE(removed.has_value());
  EXPECT_FALSE(removed->misses.Take(1));
  auto again = base::StrCat({R"({"commit":3,"base":2,"width":960,"height":540,
    "layers":[{"id":1,"ops":[)",
                             image, R"(]}],"assets":{)", offer, "}}"});
  again.replace(again.find(kToken), 33, "t11111111111111111111111111111111");
  auto fresh = stream.Apply(again);
  ASSERT_TRUE(fresh.has_value());
  EXPECT_TRUE(fresh->pending_images);
  ASSERT_TRUE(fresh->misses.Take(1));
  EXPECT_EQ(stream.Images(Chunk(3, "AAD//w=="))->error(), PageError::kInvalid);
}

TEST(SnapshotTest, ChargesDeferredDrawsSeparatelyEvenOnCacheHits) {
  const auto id = Id("pending");
  const auto draw = base::StrCat(
      {R"(["image",0,0,20,20,)", id, R"(,0,0,512,512,1,0,true,false])"});
  const auto assets = base::StrCat({id, R"(:["pending",512,512,")", kToken,
                                    R"("],)", Id(kImage), ":", kImage});
  const auto ops = base::StrCat({draw, ",", draw, ",", ImageOp(kImage)});
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(ops, assets)).has_value());
  auto delta = base::StrCat({R"({"commit":2,"base":1,"width":960,"height":540,
      "layers":[{"id":1,"ops":[)",
                             draw, R"(],"suffix":3}],"assets":{}})"});
  EXPECT_EQ(stream.Apply(delta).error(), PageError::kInvalid);
  auto oversized =
      base::StrCat({id, R"(:["pending",513,512,")", kToken, R"("])"});
  EXPECT_EQ(RenderStream().Apply(Full(draw, oversized)).error(),
            PageError::kInvalid);
}

TEST(SnapshotTest, MatchingDigestCannotAuthorizeWrongDecodedSize) {
  const auto id = Id(R"(["static",1,1,"AAAAAAAA"])");
  const auto image =
      base::StrCat({R"(["image",0,0,1,1,)", id, R"(,0,0,1,1,1,0,true,false])"});
  auto full =
      Full(image, base::StrCat({id, R"(:["pending",1,1,")", kToken, R"("])"}));
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(full)->misses.Take(1));
  EXPECT_FALSE(stream.Images(Chunk(1, "AAAA")));
  EXPECT_EQ(stream.Images(Chunk(1, "AAAA"))->error(), PageError::kInvalid);
}

TEST(SnapshotTest, PendingImageRejectsBadBytesAndDropsOnReset) {
  const auto id = Id(R"(["static",1,1,"AAD//w=="])");
  auto image = base::StrCat(
      {R"(["image",0,0,20,20,)", id, R"(,0,0,1,1,0.5,0,true,false])"});
  auto assets = base::StrCat({id, R"(:["pending",1,1,")", kToken, R"("])"});
  auto full = Full(image, assets);
  for (auto data :
       {"", "AAAAAA==", "AAD//w===", "!!!!!!!!", "AA==", "AAAAAAAAAAAA"}) {
    RenderStream stream;
    ASSERT_TRUE(stream.Apply(full)->misses.Take(1));
    EXPECT_EQ(stream.Images(Chunk(1, data))->error(), PageError::kInvalid);
  }
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(full)->misses.Take(1));
  EXPECT_FALSE(stream.Images(Chunk(1, "AAD/")));
  stream.Reset();
  EXPECT_FALSE(stream.Images(Chunk(1, "/w==")));
  ASSERT_TRUE(stream
                  .Apply(R"({"commit":2,"base":0,"width":1,"height":1,
                               "order":[],"assets":{},"layers":[]})")
                  .has_value());
  EXPECT_FALSE(stream.Images(Chunk(1, "AAD//w==")));
  EXPECT_EQ(RenderStream()
                .Apply(Full(
                    base::StrCat({R"(["invert"],)", image, R"(,["restore"])"}),
                    assets))
                .error(),
            PageError::kInvalid);
}

TEST(SnapshotTest, CropsAndSamplesEachDrawOfOneImageInOrder) {
  constexpr std::string_view sprite =
      R"(["image",4,1,"/wAA/wD/AP8AAP////8A/w=="])";
  auto id = Id(sprite);
  auto assets = base::StrCat({id, ":", sprite});
  auto ops = base::StrCat(
      {R"(["image",0,0,20,10,)", id, R"(,1,0,3,1,1,0,true,false],)",
       R"(["image",0,10,20,10,)", id, R"(,1,0,3,1,1,3,true,false],)",
       R"(["image",0,20,20,10,)", id, R"(,1,0,3,1,1,1,false,false],)",
       R"(["image",5,0,10,10,)", id, R"(,0,0,1,1,0.5,0,true,false])"});
  auto page = RenderStream().Apply(Full(ops, assets));
  ASSERT_TRUE(page.has_value());
  const auto& bitmap = page->bitmap;
  EXPECT_EQ(bitmap.getColor(0, 5), SK_ColorGREEN);
  EXPECT_EQ(bitmap.getColor(19, 5), SK_ColorBLUE);
  EXPECT_EQ(bitmap.getColor(0, 15), SK_ColorGREEN);
  EXPECT_GT(SkColorGetR(bitmap.getColor(0, 25)), 0u);
  EXPECT_GT(SkColorGetB(bitmap.getColor(9, 15)), 0u);
  auto overlap = bitmap.getColor(9, 5);
  EXPECT_NEAR(SkColorGetR(overlap), 128, 1);
  EXPECT_NEAR(SkColorGetG(overlap), 128, 1);
  EXPECT_EQ(SkColorGetB(overlap), 0u);
  for (auto invalid :
       {"-1,0,2,1,1,0,true,false", "0,0,5,1,1,1,true,true",
        "1,0,1,1,1,1,true,true", "0,0,1,1,1.1,1,true,true",
        "0,0,1,1,1,1,0,true", "0,0,1,1,1,1,true", "0,0,1,1,1,4,true,true"}) {
    auto op = base::StrCat({R"(["image",0,0,20,10,)", id, ",", invalid, "]"});
    EXPECT_EQ(RenderStream().Apply(Full(op, assets)).error(),
              PageError::kInvalid);
  }
}

TEST(SnapshotTest, DrawsLinearStopsAndBlurredPathLocally) {
  auto assets = base::StrCat({Id(kPath), ":", kPath});
  auto ops = base::StrCat(
      {R"(["linear",40,0,60,40,50,0,90,0,0,false,[[0,1,0,0,1],[1,0,0,1,1]],1,false,false,[1,0,0,1,0,0]],)",
       R"(["shadow",)", Id(kPath), R"(,"ff000000",2])"});
  auto page = RenderStream().Apply(Full(ops, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(45, 10), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(95, 10), SK_ColorBLUE);
  auto edge = page->bitmap.getColor(20, 10);
  EXPECT_NE(edge, SK_ColorBLACK);
  EXPECT_NE(edge, SK_ColorWHITE);
  auto preview =
      base::StrCat({R"(["shadow",)", Id(kPath), R"(,"ff000000",45])"});
  page = RenderStream().Apply(Full(preview, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_NE(page->bitmap.getColor(40, 10), SK_ColorWHITE);
  auto huge = base::StrCat({R"(["shadow",)", Id(kPath), R"(,"ff000000",49])"});
  EXPECT_EQ(RenderStream().Apply(Full(huge, assets)).error(),
            PageError::kInvalid);
  EXPECT_EQ(
      RenderStream()
          .Apply(Full(
              R"(["linear",0,0,10,10,0,0,10,0,0,true,[[1,1,1,1,1],[0,0,0,0,1]],1,false,false,[1,0,0,1,0,0]])"))
          .error(),
      PageError::kInvalid);
}

TEST(SnapshotTest, RadialUsesLocalEllipseAndPremultipliedAlpha) {
  auto page = RenderStream().Apply(Full(R"(
    ["radial",0,0,50,50,5,10,10,0,true,
      [[0,1,0,0,1],[1,0,0,1,0]],1,false,false,[0,2,-1,0,30.5,10.5]],
    ["radial",50,0,50,50,60.5,10.5,10,1,false,
      [[0,0,1,0,1],[0.5,0,1,0,1],[0.5,0,0,1,1],[1,0,0,1,1]],1,false,false,[1,0,0,1,0,0]])"));
  ASSERT_TRUE(page.has_value());
  const auto& bitmap = page->bitmap;
  EXPECT_EQ(bitmap.getColor(20, 20), SK_ColorRED);
  EXPECT_EQ(bitmap.getColor(30, 20), SK_ColorWHITE);
  EXPECT_EQ(bitmap.getColor(20, 40), SK_ColorWHITE);
  auto half = bitmap.getColor(25, 20);
  EXPECT_EQ(half, bitmap.getColor(20, 30));
  EXPECT_EQ(SkColorGetR(half), 255u);
  EXPECT_NEAR(SkColorGetG(half), 128, 1);
  EXPECT_EQ(SkColorGetG(half), SkColorGetB(half));
  EXPECT_EQ(bitmap.getColor(66, 10), SK_ColorBLUE);
  EXPECT_EQ(bitmap.getColor(72, 10), SK_ColorGREEN);
  struct InvalidCircle {
    const char* radius;
    const char* matrix;
  };
  const InvalidCircle invalid[] = {
      {"0", "[1,0,0,1,0,0]"},      {"-1", "[1,0,0,1,0,0]"},
      {"262145", "[1,0,0,1,0,0]"}, {"1", "[1,0,0,0,0,0]"},
      {"1", "[1,0,0,0.001,0,0]"},  {"1", "[129,0,0,1,0,0]"},
      {"1", "[1,0,0,1,0]"},        {"1", "[1,0,0,1,0,0,0]"}};
  for (const auto& [radius, matrix] : invalid) {
    auto op = base::StrCat(
        {R"(["radial",0,0,50,50,1,1,)", radius,
         R"(,0,true,[[0,1,0,0,1],[1,0,0,1,1]],1,false,false,)", matrix, "]"});
    EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, LinearPathKeepsCoverageMatrixAndPaintAlpha) {
  const auto assets = base::StrCat({Id(kPath), ":", kPath});
  auto draw = [](std::string_view options) {
    return base::StrCat({R"(["linearPath",)", Id(kPath),
                         R"(,0,0,1,0,0,true,[[0,1,0,0,1],[0.5,1,0,0,1],
                          [0.5,0,0,1,1],[1,0,0,1,1]],)",
                         options, "]"});
  };
  auto op = draw("0.5,true,false,[0,40,-20,0,20,0]");
  auto page = RenderStream().Apply(Full(op, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(10, 10), 0xffff7f7fu);
  EXPECT_EQ(page->bitmap.getColor(10, 30), 0xff7f7fffu);
  EXPECT_EQ(page->bitmap.getColor(25, 10), SK_ColorWHITE);
  EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  for (auto invalid :
       {draw("1,true,false,[0,0,0,1,0,0]"), draw("2,true,false,[1,0,0,1,0,0]"),
        draw("1,1,false,[1,0,0,1,0,0]"), draw("1,true,0,[1,0,0,1,0,0]"),
        base::StrCat({R"(["layer",1,6],)", op, R"(,["restore"])"})}) {
    EXPECT_EQ(RenderStream().Apply(Full(invalid, assets)).error(),
              PageError::kInvalid);
  }
}

TEST(SnapshotTest, RadialPathKeepsClipCenterAndAlpha) {
  constexpr std::string_view triangle =
      R"(["path",[["M",0,0],["L",40,0],["L",0,40],["Z"]]])";
  const auto assets = base::StrCat({Id(triangle), ":", triangle});
  auto draw = [&](std::string_view radius, std::string_view matrix) {
    return base::StrCat({R"(["radialPath",)", Id(triangle), ",5,10,", radius,
                         R"(,0,true,[[0,1,0,0,1],[1,0,0,1,1]],0.5,true,false,)",
                         matrix, "]"});
  };
  auto op = draw("5", "[2,0,0,1,0.5,0.5]");
  auto page = RenderStream().Apply(Full(op, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(10, 10), 0xffff7f7fu);
  EXPECT_EQ(page->bitmap.getColor(20, 10), 0xff7f7fffu);
  EXPECT_EQ(page->bitmap.getColor(10, 15), 0xff7f7fffu);
  EXPECT_EQ(page->bitmap.getColor(30, 30), SK_ColorWHITE);
  EXPECT_FALSE(RenderStream().Apply(Full(op)).has_value());
  for (const auto& invalid :
       {draw("0", "[1,0,0,1,0,0]"), draw("1", "[1,0,0,0,0,0]"),
        base::StrCat({R"(["layer",1,6],)", op, R"(,["restore"])"})}) {
    EXPECT_FALSE(RenderStream().Apply(Full(invalid, assets)).has_value());
  }
}

TEST(SnapshotTest, PreservesFractionalRectClipAndShapeCoverage) {
  auto assets = base::StrCat({Id(kPath), ":", kPath});
  auto ops = base::StrCat({R"(["rect",10.5,0,20,10,"ffff0000",false],
    ["rect",10.5,10,20,10,"ffff0000",true],
    ["save"],["clip",10.5,20,20,10,false],)",
                           kRed, R"(,["restore"],
    ["save"],["clip",10.5,30,20,10,true],)",
                           kRed, R"(,["restore"],
    ["matrix",1,0,0,1,10.5,40],["shape",)",
                           Id(kPath), R"(,"ffff0000",0,0,0,0,4,3,false],
    ["matrix",1,0,0,1,0,40],["shape",)",
                           Id(kPath), R"(,"ffff0000",0,0,0,0,4,3,true])"});
  auto page = RenderStream().Apply(Full(ops, assets));
  ASSERT_TRUE(page.has_value());
  for (int y : {5, 25, 45}) {
    auto edge = page->bitmap.getColor(10, y);
    EXPECT_TRUE(edge == SK_ColorRED || edge == SK_ColorWHITE);
    EXPECT_EQ(page->bitmap.getColor(11, y), SK_ColorRED);
  }
  for (int y : {15, 35, 85}) {
    auto edge = page->bitmap.getColor(10, y);
    EXPECT_NEAR(SkColorGetG(edge), 128, 2);
    EXPECT_EQ(page->bitmap.getColor(11, y), SK_ColorRED);
  }
}

TEST(SnapshotTest, GradientOvalsKeepLocalMatrixCoverageAndPaintAlpha) {
  auto page = RenderStream().Apply(Full(R"(
    ["linearOval",10.5,10.5,40,20,0,0,1,0,0,true,
     [[0,1,0,0,1],[0.5,1,0,0,1],[0.5,0,0,1,1],[1,0,0,1,1]],
     1,true,false,[0,20,-40,0,50.5,10.5]],
    ["radialOval",60,10,40,20,0,0,1,0,true,
     [[0,0,1,0,1],[1,0,0,1,1]],0.5,false,false,[20,0,0,10,80.5,20.5]],
    ["rect",110,10,10,10,"ffff0000",true])"));
  ASSERT_TRUE(page.has_value());
  const auto& bitmap = page->bitmap;
  EXPECT_EQ(bitmap.getColor(10, 10), SK_ColorWHITE);
  EXPECT_EQ(bitmap.getColor(30, 19), SK_ColorRED);
  EXPECT_EQ(bitmap.getColor(30, 21), SK_ColorBLUE);
  const auto edge = bitmap.getColor(30, 10);
  EXPECT_EQ(SkColorGetR(edge), 255u);
  EXPECT_GT(SkColorGetG(edge), 0u);
  EXPECT_LT(SkColorGetG(edge), 255u);
  EXPECT_EQ(bitmap.getColor(60, 10), SK_ColorWHITE);
  const auto center = bitmap.getColor(80, 20);
  EXPECT_NEAR(SkColorGetR(center), 128, 1);
  EXPECT_EQ(SkColorGetG(center), 255u);
  EXPECT_NEAR(SkColorGetB(center), 128, 1);
  EXPECT_EQ(bitmap.getColor(90, 20), bitmap.getColor(80, 25));
  EXPECT_EQ(bitmap.getColor(115, 15), SK_ColorRED);
  for (auto options :
       {"1,true,false", "1,true,false,[0,0,0,1,0,0]", "1,1,false,[1,0,0,1,0,0]",
        "1.1,true,false,[1,0,0,1,0,0]", "1,true,false,[1,0,0,1,0,0,0]"}) {
    auto op = base::StrCat({R"(["linearOval",0,0,20,20,0,0,1,0,0,true,)",
                            R"([[0,1,0,0,1],[1,0,0,1,1]],)", options, "]"});
    EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, ClipsAndStrokesEvenOddConics) {
  constexpr std::string_view path =
      R"(["path",[["M",0,40],["K",20,0,40,40,3],["Z"],)"
      R"(["M",15,22],["L",25,22],["L",25,32],["L",15,32],["Z"]],true])";
  auto id = Id(path);
  auto assets = base::StrCat({id, ":", path});
  auto ops = base::StrCat(
      {R"(["save"],["clipPath",)", id, ",false,true],", kRed,
       R"(,["restore"],["save"],["clipPath",)", id,
       R"(,true,false],["rect",0,0,40,40,"ff0000ff",true],["restore"],["shape",)",
       id, R"(,"ff00ff00",1,4,1,2,4,3,true])"});
  auto page = RenderStream().Apply(Full(ops, assets));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(20, 4), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(20, 10), SK_ColorGREEN);
  EXPECT_EQ(page->bitmap.getColor(20, 16), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(20, 26), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(20, 41), SK_ColorGREEN);
}

TEST(SnapshotTest, ClipsInTargetSpaceAndIsolatesTransformedChildren) {
  constexpr std::string_view corner =
      R"(["path",[["M",10,30],["K",10,10,30,10,0.70710678],["L",50,10],)"
      R"(["L",50,40],["L",10,40],["Z"]]])";
  auto ops =
      base::StrCat({R"(["save"],["clipPath",)", Id(corner), R"(,false,true],
        ["matrix",1,0,0,1,10,10],)",
                    kRed, R"(,["restore"],
        ["matrix",2,0,0,2,60,10],["clip",0,0,20,20,true],["layer",0.5,3],
        ["save"],["clip",0,0,12,20,true],["matrix",1,0,0,1,3,0],)",
                    kRed,
                    R"(,["restore"],["save"],["matrix",1,0,0,1,8,8],
        ["rect",0,0,20,20,"ff0000ff",true],["restore"],["restore"])"});
  auto page =
      RenderStream().Apply(Full(ops, base::StrCat({Id(corner), ":", corner})));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(11, 11), SK_ColorWHITE);
  EXPECT_EQ(page->bitmap.getColor(15, 30), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(52, 30), SK_ColorWHITE);
  EXPECT_EQ(page->bitmap.getColor(64, 15), SK_ColorWHITE);
  EXPECT_NEAR(SkColorGetG(page->bitmap.getColor(70, 15)), 127, 1);
  EXPECT_EQ(page->bitmap.getColor(86, 15), SK_ColorWHITE);
  EXPECT_EQ(page->bitmap.getColor(80, 30), page->bitmap.getColor(90, 30));
  EXPECT_EQ(SkColorGetB(page->bitmap.getColor(80, 30)), 255u);
  EXPECT_NEAR(SkColorGetR(page->bitmap.getColor(80, 30)), 127, 1);
  EXPECT_EQ(page->bitmap.getColor(101, 30), SK_ColorWHITE);
}

TEST(SnapshotTest, InvertsOnlyTheIsolatedSourceWithoutChangingAlpha) {
  auto page = RenderStream().Apply(Full(
      R"(["rect",0,0,80,80,"ff000000",true],["invert"],
      ["rect",0,0,20,20,"80ff0000",true],["restore"])"));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(10, 10), 0xff008080u);
  EXPECT_EQ(page->bitmap.getColor(30, 10), SK_ColorBLACK);
  for (auto ops : {R"(["invert",0],["restore"])", R"(["invert"])",
                   R"(["invert"],["protected-image",0,0,1,1],["restore"])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(ops)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, LumaMasksUsePremultipliedColorAndRestoreInOrder) {
  auto page = RenderStream().Apply(Full(R"(
    ["layer",1,3],["rect",0,0,80,40,"ffff0000",true],
    ["layer",1,6],["save"],["luma"],
    ["rect",0,0,20,40,"ff000000",true],["rect",20,0,20,40,"ffffffff",true],
    ["rect",40,0,20,40,"80ffffff",true],["rect",60,0,20,40,"ffff0000",true],
    ["restore"],["restore"],["restore"],["restore"],
    ["rect",0,0,10,10,"ff0000ff",true])"));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(10, 20), SK_ColorWHITE);
  EXPECT_EQ(page->bitmap.getColor(30, 20), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(50, 20), 0xffff7f7fu);
  EXPECT_EQ(page->bitmap.getColor(70, 20), 0xffffc9c9u);
}

TEST(SnapshotTest, LumaRequiresAnActiveDstInAndRejectsPlaceholders) {
  for (auto ops : {R"(["luma"],["restore"])",
                   R"(["invert"],["luma"],["restore"],["restore"])",
                   R"(["layer",1,24],["luma"],["restore"],["restore"])",
                   R"(["layer",1,6],["restore"],["luma"],["restore"])",
                   R"(["layer",1,6],["luma",1],["restore"],["restore"])",
                   R"(["layer",1,6],["luma"],["restore"])",
                   R"(["layer",1,6],["luma"],["protected-image",0,0,10,10],
                      ["restore"],["restore"])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(ops)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, CompositesMaskedLayersWithGroupAlpha) {
  auto ops = base::StrCat(
      {R"(["layer",0.5,3],)", kRed, ",", kRed,
       R"(,["layer",1,6],["rect",0,0,40,40,"ff0000ff",true],["restore"],["shape",)",
       Id(kPath), R"(,"00000000",0,0,0,0,0,6,true],["restore"])"});
  auto page =
      RenderStream().Apply(Full(ops, base::StrCat({Id(kPath), ":", kPath})));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(10, 10), SK_ColorWHITE);
  SkColor masked = page->bitmap.getColor(30, 10);
  EXPECT_EQ(SkColorGetR(masked), 255u);
  EXPECT_NEAR(SkColorGetB(masked), 127, 1);
  EXPECT_EQ(page->bitmap.getColor(50, 10), SK_ColorWHITE);
}

TEST(SnapshotTest, AppliesOnlyChangedFieldsInBackToFrontOrder) {
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
  auto page = stream.Apply(
      R"({"commit":4,"base":1,"width":960,"height":540,"order":[1,2],"assets":{},
    "layers":[{"id":2,"geometry":[0,0,80,80,1,0,0,1,0,0,80,80,1],
    "ops":[["rect",0,0,80,80,"ff0000ff",true],["rect",0,0,80,80,"ff0000ff",true]]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->commit, 4);
  EXPECT_EQ(page->bitmap.getColor(10, 10), SK_ColorBLUE);
  page = stream.Apply(
      R"({"commit":5,"base":4,"width":960,"height":540,"assets":{},"layers":[{"id":2,
    "geometry":[20,0,50,80,1,0,0,1,10,-10,40,40,0.5]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(15, 10), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(55, 10), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(25, 35), SK_ColorRED);
  SkColor overlap = page->bitmap.getColor(25, 10);
  EXPECT_NEAR(SkColorGetR(overlap), 127, 1);
  EXPECT_NEAR(SkColorGetB(overlap), 128, 1);
  page = stream.Apply(
      R"({"commit":6,"base":5,"width":960,"height":540,"assets":{},"layers":[],"order":[2,1]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(25, 10), SK_ColorRED);
  page = stream.Apply(
      R"({"commit":7,"base":6,"width":960,"height":540,"assets":{},"layers":[{"id":1,
    "ops":[["rect",0,0,80,80,"ff00ff00",true]]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(25, 10), SK_ColorGREEN);
  page = stream.Apply(
      R"({"commit":8,"base":7,"width":960,"height":540,"assets":{},"layers":[],"order":[2]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(15, 10), SK_ColorWHITE);
  EXPECT_NE(page->bitmap.getColor(25, 10), SK_ColorWHITE);
}

TEST(SnapshotTest, ReusesAssetsUntilLastReferenceRetires) {
  RenderStream stream;
  auto image = ImageOp(kImage);
  auto asset = base::StrCat({Id(kImage), ":", kImage});
  ASSERT_TRUE(stream.Apply(Full(image, asset)).has_value());
  auto page = stream.Apply(base::StrCat(
      {R"({"commit":2,"base":1,"width":960,"height":540,"assets":{},
    "layers":[{"id":1,"ops":[)",
       kRed, ",", image, "]}]}"}));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(55, 55), SK_ColorBLUE);
  ASSERT_TRUE(
      stream
          .Apply(R"({"commit":3,"base":2,"width":960,"height":540,"assets":{},
    "layers":[{"id":1,"ops":[]} ]})")
          .has_value());
  EXPECT_EQ(
      stream
          .Apply(base::StrCat(
              {R"({"commit":4,"base":3,"width":960,"height":540,"assets":{},
    "layers":[{"id":1,"ops":[)",
               image, "]}]}"}))
          .error(),
      PageError::kInvalid);
}

TEST(SnapshotTest, LostAndForcedBaselinesDiscardInFlightDeltasUntilReset) {
  for (bool force : {false, true}) {
    RenderStream stream;
    ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
    if (force) {
      stream.Reset();
    }
    EXPECT_EQ(
        stream
            .Apply(
                R"({"commit":3,"base":2,"width":960,"height":540,"assets":{},"layers":[]})")
            .error(),
        force ? PageError::kWaiting : PageError::kNeedReset);
    EXPECT_EQ(
        stream
            .Apply(
                R"({"commit":4,"base":3,"width":960,"height":540,"assets":{},"layers":[]})")
            .error(),
        PageError::kWaiting);
    auto page = stream.Apply(
        R"({"commit":6,"base":0,"width":960,"height":540,"order":[],"assets":{},"layers":[]})");
    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->bitmap.getColor(10, 10), SK_ColorWHITE);
    EXPECT_EQ(stream.Apply(R"({"commit":7,"error":"unsupported"})").error(),
              PageError::kUnsupported);
    EXPECT_EQ(
        stream
            .Apply(
                R"({"commit":8,"base":7,"width":960,"height":540,"assets":{},"layers":[]})")
            .error(),
        PageError::kNeedReset);
  }
}

std::string PaintDelta(std::string_view fields) {
  return base::StrCat({R"({"commit":2,"base":1,"width":960,"height":540,
    "assets":{},"layers":[{"id":1,)",
                       fields, "}]}"});
}

TEST(SnapshotTest, WaitDropsBaselineAndRequiresStrictShape) {
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
  EXPECT_EQ(stream.Apply(R"({"commit":3,"error":"waiting"})").error(),
            PageError::kWaiting);
  EXPECT_EQ(
      stream
          .Apply(
              R"({"commit":4,"base":2,"width":960,"height":540,"assets":{},"layers":[]})")
          .error(),
      PageError::kNeedReset);
  EXPECT_TRUE(
      stream
          .Apply(
              R"({"commit":5,"base":0,"width":960,"height":540,"order":[],"assets":{},"layers":[]})")
          .has_value());
  EXPECT_EQ(stream.Apply(R"({"commit":6,"error":"waiting"})").error(),
            PageError::kWaiting);
  EXPECT_EQ(stream.Apply(R"({"commit":7,"error":"unsupported"})").error(),
            PageError::kUnsupported);
  for (auto json :
       {R"({"commit":8,"error":"waiting","base":0})",
        R"({"commit":8,"error":"loading"})", R"({"commit":8,"error":true})",
        R"({"commit":8,"error":"waiting","width":1,"height":0})",
        R"({"commit":8,"waiting":true})"}) {
    RenderStream strict;
    EXPECT_EQ(strict.Apply(json).error(), PageError::kInvalid) << json;
  }
}

TEST(SnapshotTest, RetainedSuffixReplaysUnderNewClipAndTransform) {
  const auto assets = base::StrCat({Id(kPath), ":", kPath});
  const auto tail = base::StrCat(
      {R"(["path",0,0,"FF00FF00",)", Id(kPath), R"(],["restore"])"});
  RenderStream stream;
  ASSERT_TRUE(
      stream.Apply(Full(base::StrCat({kRed, R"(,["save"],)", tail}), assets))
          .has_value());
  constexpr std::string_view prefix =
      R"(["save"],["clip",8,8,10,12,true],["matrix",1,0,0,1,4,5])";
  auto actual = stream.Apply(
      PaintDelta(base::StrCat({R"("suffix":2,"ops":[)", prefix, "]"})));
  auto full =
      RenderStream().Apply(Full(base::StrCat({prefix, ",", tail}), assets));
  ASSERT_TRUE(actual.has_value());
  ASSERT_TRUE(full.has_value());
  EXPECT_EQ(actual->bitmap.getColor(10, 10), SK_ColorGREEN);
  for (int y = 0; y < full->bitmap.height(); ++y) {
    for (int x = 0; x < full->bitmap.width(); ++x) {
      ASSERT_EQ(actual->bitmap.getColor(x, y), full->bitmap.getColor(x, y));
    }
  }
}

TEST(SnapshotTest, RejectsMalformedOrUnbalancedSuffix) {
  for (auto fields : {R"("ops":[],"suffix":0)", R"("ops":[],"suffix":-1)",
                      R"("ops":[],"suffix":3)", R"("ops":[],"suffix":1.5)",
                      R"("ops":[],"suffix":1)",
                      R"("geometry":[0,0,1,1,1,0,0,1,0,0,1,1,1],"suffix":2)"}) {
    RenderStream stream;
    ASSERT_TRUE(stream.Apply(Full(R"(["save"],["restore"])")).has_value());
    EXPECT_EQ(stream.Apply(PaintDelta(fields)).error(), PageError::kInvalid);
  }
  EXPECT_EQ(RenderStream()
                .Apply(R"({"commit":1,"base":0,"width":1,"height":1,
    "order":[1],"assets":{},"layers":[{"id":1,"ops":[],"suffix":1,
    "geometry":[0,0,1,1,1,0,0,1,0,0,1,1,1]}]})")
                .error(),
            PageError::kInvalid);
}

TEST(SnapshotTest, RejectsStaleCommitsAndMalformedLayerUpdates) {
  for (
      auto json :
      {"{}", R"({"commit":1,"error":"unsupported"})",
       R"({"commit":2,"ops":[],"error":"unsupported"})",
       R"({"commit":2,"base":0,"width":960,"height":540,"layers":[],"assets":{}})",
       R"({"commit":2,"base":0,"width":960,"height":540,"order":[1],"layers":[],"assets":{}})",
       R"({"commit":2,"base":1,"width":960,"height":540,"order":[1,1],"layers":[],"assets":{}})",
       R"({"commit":2,"base":1,"width":960,"height":540,"order":[0],"layers":[],"assets":{}})",
       R"({"commit":2,"base":1,"width":960,"height":540,"layers":[{"id":2,"ops":[]}],"assets":{}})",
       R"({"commit":2,"base":1,"width":960,"height":540,"order":[1,2],"layers":[{"id":2,"ops":[]}],"assets":{}})",
       R"({"commit":2,"base":1,"width":960,"height":540,"layers":[{"id":1,"geometry":[0,0,1,1,1,0,0,1,0,0,1,1,2]}],"assets":{}})"}) {
    RenderStream stream;
    ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
    EXPECT_EQ(stream.Apply(json).error(), PageError::kInvalid) << json;
  }
}

TEST(SnapshotTest, RejectsUnusedMismatchedOrMalformedAssets) {
  auto asset = base::StrCat({Id(kImage), ":", kImage});
  EXPECT_EQ(RenderStream().Apply(Full(kRed, asset)).error(),
            PageError::kInvalid);
  auto wrong = base::StrCat({Id(kImage), R"(:["image",1,1,"/////w=="])"});
  EXPECT_EQ(RenderStream().Apply(Full(ImageOp(kImage), wrong)).error(),
            PageError::kInvalid);
  for (std::string_view data :
       {R"(["image",1,1,"!!!!!!!!"])", R"(["image",1,1,"AAAAAAAA"])",
        R"(["image",2147483647,2147483647,""])", R"(["path",[["L",1,1]]])",
        R"(["path",[["M",1,1],["C",2,3]]])", R"(["path",[["M",1,1]],false])",
        R"(["path",[["M",1,1]],1])", R"(["path",[["M",1,1],["K",1,2,3,4]]])",
        R"(["path",[["M",1,1],["K",1,2,3,4,0]]])",
        R"(["path",[["M",1,1],["K",1,2,3,4,129]]])"}) {
    auto op = data.starts_with(R"(["path")")
                  ? base::StrCat({R"(["path",0,0,"ffffffff",)", Id(data), "]"})
                  : ImageOp(data);
    auto json = Full(op, base::StrCat({Id(data), ":", data}));
    EXPECT_EQ(RenderStream().Apply(json).error(), PageError::kInvalid) << data;
  }
}

TEST(SnapshotTest, RejectsInvalidOpsAndUnbalancedState) {
  for (auto ops :
       {R"(["save"])", R"(["restore"])", R"(["unknown"])",
        R"(["matrix",100,0,0,1,0,0],["matrix",100,0,0,1,0,0])",
        R"(["rect",0,0,1,1,"0xffffff",true])", R"(["clip",0,0,-1,10,true])",
        R"(["clip",0,0,1,262145,true])", R"(["clip",0,null,1,2,true])",
        R"(["clip",0,0,1,2,1])", R"(["rect",0,0,1,1,"ff000000",0])",
        R"(["matrix",1,0,0,1,262144,0],["matrix",1,0,0,1,1,0])",
        R"(["layer",1,3])", R"(["layer",1,5],["restore"])",
        R"(["layer",-0.1,3],["restore"])", R"(["layer",1.1,3],["restore"])",
        R"(["clip",1e999,0,1,2,true])",
        R"(["image",1,1,1,1,1,1,"AAD//w=="])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(ops)).error(), PageError::kInvalid)
        << ops;
  }
}

TEST(SnapshotTest, RejectsMalformedShapeAndClipParameters) {
  auto assets = base::StrCat({Id(kPath), ":", kPath});
  for (auto params : {"2,1,0,0,4,3", "1,-1,0,0,4,3", "1,129,0,0,4,3",
                      "1,1,3,0,4,3", "1,1,0,-1,4,3", "1,1,0,0,129,3",
                      "1,1,0,0,-1,3", "0,1,0,0,4,5", "0,1,0,0,4"}) {
    auto op = base::StrCat(
        {R"(["shape",)", Id(kPath), R"(,"ff000000",)", params, ",true]"});
    EXPECT_EQ(RenderStream().Apply(Full(op, assets)).error(),
              PageError::kInvalid)
        << params;
  }
  for (auto params : {"0,true", "false,1", "true", "true,true,false"}) {
    auto op = base::StrCat({R"(["clipPath",)", Id(kPath), ",", params, "]"});
    EXPECT_EQ(RenderStream().Apply(Full(op, assets)).error(),
              PageError::kInvalid)
        << params;
  }
}

TEST(SnapshotTest, BoundsUniqueAndExpandedVerbsSeparately) {
  std::string segments = R"(["M",0,0])";
  for (int index = 1; index < 32768; ++index) {
    segments += R"(,["M",0,0])";
  }
  auto path = base::StrCat({R"(["path",[)", segments, "]]"});
  auto assets = base::StrCat({Id(path), ":", path});
  auto op = base::StrCat(
      {R"(["shape",)", Id(path), R"(,"ff000000",0,0,0,0,4,3,true])"});
  auto ops = base::StrCat({op, ",", op, ",", op, ",", op});
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(ops, assets)).has_value());
  EXPECT_EQ(
      stream.Apply(PaintDelta(base::StrCat({R"("suffix":4,"ops":[)", op, "]"})))
          .error(),
      PageError::kInvalid);
  EXPECT_EQ(RenderStream().Apply(Full(ops + "," + op, assets)).error(),
            PageError::kInvalid);
  auto clip = base::StrCat({R"(,["clipPath",)", Id(kPath), ",false,true]"});
  assets += base::StrCat({",", Id(kPath), ":", kPath});
  EXPECT_EQ(RenderStream().Apply(Full(op + clip, assets)).error(),
            PageError::kInvalid);
}

TEST(SnapshotTest, BoundsLayerDepthAndCumulativeOffscreenPixels) {
  std::string nested = R"(["clip",0,0,1,262144,true])";
  for (int index = 0; index < 8; ++index) {
    nested = R"(["layer",1,3],)" + nested + R"(,["restore"])";
  }
  ASSERT_TRUE(RenderStream().Apply(Full(nested)).has_value());
  nested = R"(["layer",1,3],)" + nested + R"(,["restore"])";
  EXPECT_EQ(RenderStream().Apply(Full(nested)).error(), PageError::kInvalid);
  std::string ops;
  for (int index = 0; index < 65; ++index) {
    ops += R"(["layer",1,3],["restore"],)";
  }
  ops += kRed;
  EXPECT_EQ(RenderStream().Apply(Full(ops)).error(), PageError::kInvalid);
}

TEST(SnapshotTest, MissingContentIsVisibleAndCannotSupplyAMask) {
  auto page = RenderStream().Apply(Full(base::StrCat(
      {kRed,
       R"(,["missing-glyph",10,10,10,20],["budget-image",30,10,20,20])"})));
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->missing_content);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorGRAY);
  EXPECT_EQ(page->bitmap.getColor(25, 15), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(35, 15), SK_ColorLTGRAY);
  for (auto op : {R"(["missing-glyph",1,2,0,10])",
                  R"(["layer",1,6],["budget-image",1,2,3,4],["restore"])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, MultipliesPreviewLayerWithoutAllowingPlaceholdersInIt) {
  auto page = RenderStream().Apply(Full(base::StrCat(
      {kRed,
       R"(,["layer",1,24],["rect",0,0,20,20,"ff0000ff",true],["restore"])"})));
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorBLACK);
  EXPECT_EQ(page->bitmap.getColor(25, 5), SK_ColorRED);
  EXPECT_EQ(
      RenderStream()
          .Apply(Full(
              R"(["layer",1,24],["protected-image",0,0,20,20],["restore"])"))
          .error(),
      PageError::kInvalid);
}

TEST(SnapshotTest, ProtectedCropAllowsOpacityButNeverAnEnclosingMask) {
  constexpr std::string_view opacity =
      R"(["layer",0.5,3],["protected-image",0,0,20,20],["restore"])";
  auto page = RenderStream().Apply(Full(
      base::StrCat({R"(["layer",1,6],["restore"],)", kRed, ",", opacity})));
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->protected_images);
  EXPECT_NE(page->bitmap.getColor(5, 5), SK_ColorLTGRAY);
  EXPECT_NE(page->bitmap.getColor(5, 5), SK_ColorRED);
  auto mask = base::StrCat(
      {R"(["layer",1,6],["save"],)", opacity, R"(,["restore"],["restore"])"});
  EXPECT_EQ(RenderStream().Apply(Full(mask)).error(), PageError::kInvalid);
}

TEST(SnapshotTest, MissingMediaReplacesOnlyCurrentLayerBounds) {
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(kRed)).has_value());
  auto page = stream.Apply(R"({"commit":2,"base":1,"width":960,"height":540,
    "assets":{},"layers":[{"id":1,"geometry":[0,0,25,25,1,0,0,1,10,10,20,20,1],
    "ops":[["missing-media"]]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->missing_content);
  EXPECT_FALSE(page->protected_images);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorLTGRAY);
  EXPECT_EQ(page->bitmap.getColor(5, 5), page->bitmap.getColor(90, 90));
  EXPECT_EQ(page->bitmap.getColor(26, 26), page->bitmap.getColor(90, 90));
  for (auto op : {R"(["missing-media",1])",
                  R"(["layer",1,3],["missing-media"],["restore"])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, SweepPreservesSectorsClipAndOrderAcrossReplacement) {
  RenderStream stream;
  auto page = stream.Apply(Full(R"(
    ["rect",0,0,80,80,"ffffb435",false],["save"],
    ["matrix",1,0,0,1,10,0],["clip",0,0,36,40,true],
    ["sweep",0,0,40,40,20,20,0,360,0,true,
      [[0,1,0,0,1],[0.4,1,0,0,1],[0.4,0,0,1,1],[1,0,0,1,1]],1,true,false,[0,-1,1,0,0,40]],
    ["restore"],["rect",20,0,5,5,"ff00ff00",false])"));
  ASSERT_TRUE(page.has_value());
  EXPECT_FALSE(page->missing_content);
  EXPECT_EQ(page->bitmap.getColor(5, 5), 0xffffb435u);
  EXPECT_EQ(page->bitmap.getColor(47, 5), 0xffffb435u);
  EXPECT_EQ(page->bitmap.getColor(22, 2), SK_ColorGREEN);
  EXPECT_EQ(page->bitmap.getColor(20, 10), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(40, 30), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(35, 30), SK_ColorBLUE);
  page =
      stream.Apply(PaintDelta(R"("ops":[["rect",0,0,80,80,"ffff0000",true]])"));
  ASSERT_TRUE(page.has_value());
  EXPECT_FALSE(page->missing_content);
  EXPECT_EQ(page->bitmap.getColor(20, 10), SK_ColorRED);
  page = stream.Apply(R"({"commit":3,"base":2,"width":960,"height":540,
    "assets":{},"layers":[{"id":1,"ops":[]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(20, 10), SK_ColorWHITE);
}

TEST(SnapshotTest, RejectsInvalidSweepDomainsStopsAndContexts) {
  auto draw = [](std::string_view args) {
    return base::StrCat({R"(["sweep",0,0,40,40,20,20,)", args, "]"});
  };
  for (auto args :
       {"0,180,0,true,[[1,0,0,1],[0,0,1,1]],1,true,false,[1,0,0,1,0,0]",
        "360,0,0,true,[[1,0,0,1],[0,0,1,1]],1,true,false,[1,0,0,1,0,0]",
        "0,360,0,true,[[1,0,0,1],[0,0,1,1]],1,1,false,[1,0,0,1,0,0]",
        "0,360,0,true,[[1,0,0,1],[0,0,1,1]],1,true,0,[1,0,0,1,0,0]",
        "0,360,0,true,[[1,0,0,1],[0,0,1,1]],1,true,false,[1,0,0,0,0,0]",
        "0,360,0,true,[[1,0,0,1],[0,0,1,1]],1,true,false,[1,0,0,0.001,0,0]",
        "0,360,0,true,[[1.00000001,0,0,1],[0,0,0,1]],1,true,false,[1,0,0,1,0,"
        "0]",
        "0,360,0,true,[[0,1,0,0,1],[1,0,0,1,0.5]],1,true,false,[1,0,0,1,0,0]",
        "0,360,0,true,[[1,0,0,1],[1,0,0,1,1]],1,true,false,[1,0,0,1,0,0]"}) {
    EXPECT_FALSE(RenderStream().Apply(Full(draw(args))).has_value()) << args;
  }
  std::string stops = "[1,0,0,1]";
  for (int count = 1; count < 32; ++count) {
    stops += ",[0,0,1,1]";
  }
  auto sweep = [&] {
    return draw("0,360,0,false,[" + stops + "],1,true,false,[1,0,0,1,0,0]");
  };
  ASSERT_TRUE(RenderStream().Apply(Full(sweep())).has_value());
  for (auto start : {R"(["layer",1,3],)", R"(["layer",1,24],)",
                     R"(["invert"],)", R"(["layer",1,6],)"}) {
    auto op = base::StrCat({start, sweep(), R"(,["restore"])"});
    EXPECT_FALSE(RenderStream().Apply(Full(op)).has_value());
  }
  stops += ",[0,0,1,1]";
  EXPECT_FALSE(RenderStream().Apply(Full(sweep())).has_value());
  EXPECT_FALSE(RenderStream()
                   .Apply(Full(R"(["missing-sweep",0,0,20,20,true])"))
                   .has_value());
}

TEST(SnapshotTest, IsolatedMissingFrameTracksRetainedPaint) {
  RenderStream stream;
  auto page = stream.Apply(Full(base::StrCat(
      {kRed,
       R"(,["layer",1,3],["clip",10,10,15,15,true],["missing-frame",0,0,30,30],["restore"])"})));
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->missing_content);
  EXPECT_FALSE(page->protected_images);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorLTGRAY);
  EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorRED);
  page = stream.Apply(R"({"commit":2,"base":1,"width":960,"height":540,
                         "assets":{},"layers":[]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->missing_content);
  page = stream.Apply(R"({"commit":3,"base":2,"width":960,"height":540,
    "assets":{},"layers":[{"id":1,"ops":[["rect",0,0,80,80,"ffff0000",true]]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_FALSE(page->missing_content);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorRED);
  for (auto op : {R"(["missing-frame",0,0,0,10])",
                  R"(["invert"],["missing-frame",0,0,10,10],["restore"])",
                  R"(["layer",1,6],["missing-frame",0,0,10,10],["restore"])"}) {
    EXPECT_EQ(RenderStream().Apply(Full(op)).error(), PageError::kInvalid);
  }
}

TEST(SnapshotTest, ProtectedImageWarningFollowsRetainedPaint) {
  RenderStream stream;
  auto page = stream.Apply(
      Full(base::StrCat({kRed, R"(,["protected-image",10,10,20,20])"})));
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->protected_images);
  EXPECT_EQ(page->bitmap.getColor(5, 5), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorLTGRAY);
  page = stream.Apply(R"({"commit":2,"base":1,"width":960,"height":540,
                         "assets":{},"layers":[]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_TRUE(page->protected_images);
  page = stream.Apply(R"({"commit":3,"base":2,"width":960,"height":540,
    "assets":{},"layers":[{"id":1,"ops":[["rect",0,0,80,80,"ffff0000",true]]}]})");
  ASSERT_TRUE(page.has_value());
  EXPECT_FALSE(page->protected_images);
  EXPECT_EQ(page->bitmap.getColor(15, 15), SK_ColorRED);
}

TEST(SnapshotTest, DecodedStorageIsChargedAcrossSuffixDeltas) {
  // Each small JSON number in a nested stop is a full decoded Value. Reach
  // the storage cap before either the operation count or packet size cap.
  std::string gradient = R"(["linear",0,0,1,1,0,0,1,0,0,false,[)";
  for (int i = 0; i < 31; ++i) {
    gradient += "[0,1,0,0,1],";
  }
  gradient += R"([1,0,0,1,1]],1,false,false,[1,0,0,1,0,0]])";
  std::string ops;
  for (int i = 0; i < 3200; ++i) {
    if (i) {
      ops += ',';
    }
    ops += gradient;
  }
  auto delta = PaintDelta(base::StrCat({R"("suffix":3200,"ops":[)", ops, "]"}));
  ASSERT_LT(delta.size(), 2097152u);
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(ops)).has_value());
  EXPECT_EQ(stream.Apply(delta).error(), PageError::kInvalid);
}

TEST(SnapshotTest, BoundsSizeDepthAndRetainedOperationCount) {
  EXPECT_EQ(RenderStream().Apply(std::string(2097153, ' ')).error(),
            PageError::kInvalid);
  std::string ops;
  for (int index = 0; index < 65; ++index) {
    ops += R"(["save"],)";
  }
  ops += kRed;
  for (int index = 0; index < 65; ++index) {
    ops += R"(,["restore"])";
  }
  EXPECT_EQ(RenderStream().Apply(Full(ops)).error(), PageError::kInvalid);
  ops.clear();
  for (int index = 0; index < 4096; ++index) {
    ops += R"(["save"],["restore"],)";
  }
  ops.pop_back();
  RenderStream retained;
  ASSERT_TRUE(retained.Apply(Full(ops)).has_value());
  EXPECT_EQ(retained
                .Apply(PaintDelta(
                    base::StrCat({R"("suffix":8192,"ops":[)", kRed, "]"})))
                .error(),
            PageError::kInvalid);
  RenderStream stream;
  ASSERT_TRUE(stream.Apply(Full(ops)).has_value());
  EXPECT_EQ(
      stream
          .Apply(
              R"({"commit":2,"base":1,"width":960,"height":540,"order":[1,2],"assets":{},
    "layers":[{"id":2,"geometry":[0,0,80,80,1,0,0,1,0,0,80,80,1],
    "ops":[["rect",0,0,80,80,"ff0000ff",true]]}]})")
          .error(),
      PageError::kInvalid);
}

}  // namespace
}  // namespace gallium
