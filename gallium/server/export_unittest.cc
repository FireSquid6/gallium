// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/export.h"

#include <array>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/ref_counted.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/paint_image_builder.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/texture_backing.h"
#include "gallium/client/snapshot.h"
#include "gallium/server/compose.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"

namespace gallium {
namespace {

template <typename Draw>
std::string Encode(Draw draw, const SkRRect* mask = nullptr) {
  auto list = base::MakeRefCounted<cc::DisplayItemList>();
  list->StartPaint();
  draw(*list);
  list->EndPaintOfUnpaired(gfx::Rect(96, 96));
  list->Finalize();
  return EncodePictureForTesting(*list, mask);
}

PageResult Replay(std::string_view json) {
  auto frame = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 12);
  if (!frame || !ValidCapture(*frame, json.size())) {
    return base::unexpected(PageError::kInvalid);
  }
  base::ListValue layers;
  for (auto [key, layer] : *frame->FindDict("layers")) {
    layers.Append(layer.Clone());
  }
  frame->Set("layers", std::move(layers));
  frame->Set("commit", 1);
  frame->Set("base", 0);
  return RenderStream().Apply(*base::WriteJson(*frame));
}

class UnreadableTexture final : public cc::TextureBacking {
 public:
  const SkImageInfo& GetSkImageInfo() override { return info_; }
  void Bind(scoped_refptr<cc::TextureBackingContext>) override {
    ADD_FAILURE();
  }
  void Unbind() override { ADD_FAILURE(); }
  gpu::Mailbox GetMailbox() const override {
    ADD_FAILURE();
    return {};
  }
  sk_sp<SkImage> GetSkImageViaReadback() override {
    ADD_FAILURE();
    return nullptr;
  }
  bool readPixels(const SkPixmap&, int, int) override {
    ADD_FAILURE();
    return false;
  }

 private:
  const SkImageInfo info_ = SkImageInfo::MakeN32Premul(32, 32);
};

TEST(ExportTest, RedactsOnlySafeStaticNonGeneratorDraws) {
  using Builder = cc::PaintImageBuilder;
  using Image = cc::PaintImage;
  SkBitmap bitmap;
  bitmap.allocN32Pixels(32, 32);
  bitmap.eraseColor(SK_ColorGREEN);
  bitmap.setImmutable();
  auto image = Builder::WithDefault()
                   .set_id(Image::GetNextId())
                   .set_image(SkImages::RasterFromBitmap(bitmap),
                              Image::GetNextContentId())
                   .set_is_read_back_disallowed(true)
                   .TakePaintImage();
  ASSERT_FALSE(image.GetImageHeaderMetadata());
  auto crop = SkRect::MakeWH(32, 32);
  cc::PaintFlags flags;
  bool masked = false;
  auto encode = [&](const Image& source) {
    return Encode([&](cc::DisplayItemList& display) {
      cc::PaintFlags fill;
      fill.setColor(SK_ColorRED);
      display.push<cc::DrawRectOp>(SkRect::MakeWH(96, 96), fill);
      if (masked) {
        fill.setBlendMode(SkBlendMode::kDstIn);
        display.push<cc::SaveLayerOp>(fill);
        fill.setBlendMode(SkBlendMode::kSrcOver);
      }
      display.push<cc::DrawImageRectOp>(
          source, crop, SkRect::MakeXYWH(32, 0, 32, 32), SkSamplingOptions(),
          &flags, SkCanvas::kStrict_SrcRectConstraint);
      if (masked) {
        display.push<cc::RestoreOp>();
      }
      fill.setColor(SK_ColorBLUE);
      display.push<cc::DrawRectOp>(SkRect::MakeXYWH(64, 0, 32, 32), fill);
    });
  };
  const auto json = encode(image);
  EXPECT_NE(json.find(R"("assets":{})"), std::string::npos);
  auto page = Replay(json);
  ASSERT_TRUE(page.has_value()) << json;
  EXPECT_TRUE(page->protected_images);
  EXPECT_EQ(page->bitmap.getColor(31, 15), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(32, 15), SK_ColorLTGRAY);
  EXPECT_EQ(page->bitmap.getColor(64, 15), SK_ColorBLUE);
  constexpr auto* unsupported = R"({"error":"unsupported"})";
  EXPECT_EQ(encode(Builder::WithCopy(image)
                       .set_is_read_back_disallowed(false)
                       .TakePaintImage()),
            unsupported);
  EXPECT_EQ(encode(Builder::WithCopy(image)
                       .set_animation_type(Image::AnimationType::kVideo)
                       .TakePaintImage()),
            unsupported);
  EXPECT_EQ(
      encode(Builder::WithCopy(image).set_is_multipart(true).TakePaintImage()),
      unsupported);
  EXPECT_EQ(encode(Builder::WithDefault()
                       .set_id(Image::GetNextId())
                       .set_paint_record(cc::PaintRecord(), gfx::Rect(32, 32),
                                         Image::GetNextContentId())
                       .set_is_read_back_disallowed(true)
                       .TakePaintImage()),
            unsupported);
  EXPECT_EQ(encode(Builder::WithDefault()
                       .set_id(Image::GetNextId())
                       .set_texture_backing(sk_make_sp<UnreadableTexture>(),
                                            Image::GetNextContentId())
                       .set_is_read_back_disallowed(true)
                       .TakePaintImage()),
            unsupported);
  crop = SkRect::MakeWH(33, 32);
  EXPECT_EQ(encode(image), unsupported);
  crop = SkRect::MakeWH(32, 32);
  masked = true;
  EXPECT_EQ(encode(image), unsupported);
  masked = false;
  flags.setAlphaf(0.5f);
  EXPECT_EQ(encode(image), unsupported);
  flags.setAlphaf(1.f);
  EXPECT_EQ(encode(image), json);
}

TEST(ExportTest, SiblingRunsCannotReenterAnEarlierGroup) {
  using Step = OpacityRuns::Step;
  OpacityRuns runs;
  EXPECT_EQ(runs.Visit(2), Step::kStart);
  EXPECT_EQ(runs.Visit(2), Step::kContinue);
  EXPECT_EQ(runs.Visit(3), Step::kStart);
  EXPECT_EQ(runs.Visit(3), Step::kContinue);
  EXPECT_EQ(runs.Visit(2), Step::kReentry);
  EXPECT_EQ(runs.Visit(0), Step::kRoot);
  EXPECT_EQ(runs.Visit(3), Step::kReentry);
}

void ExpectEqualPixels(const SkBitmap& actual, const SkBitmap& reference) {
  for (int y = 0; y < 96; ++y) {
    for (int x = 0; x < 96; ++x) {
      ASSERT_EQ(actual.getColor(x, y), reference.getColor(x, y))
          << x << "," << y;
    }
  }
}

TEST(ExportTest, RoundedEdgeClipsCompletedPictureOnce) {
  const auto bounds = SkRect::MakeWH(96, 96);
  const auto mask = SkRRect::MakeRectXY(bounds, 32, 32);
  auto draw = [&](bool underpaint) {
    return Replay(Encode(
        [&](cc::DisplayItemList& display) {
          cc::PaintFlags flags;
          if (underpaint) {
            flags.setColor(SK_ColorRED);
            display.push<cc::DrawRectOp>(bounds, flags);
          }
          flags.setColor(SK_ColorBLUE);
          display.push<cc::DrawRectOp>(bounds, flags);
        },
        &mask));
  };
  auto blue = draw(false);
  auto over_red = draw(true);
  ASSERT_TRUE(blue.has_value() && over_red.has_value());
  EXPECT_EQ(blue->bitmap.getColor(0, 0), SK_ColorWHITE);
  EXPECT_EQ(blue->bitmap.getColor(48, 48), SK_ColorBLUE);
  ExpectEqualPixels(over_red->bitmap, blue->bitmap);
}

TEST(ExportTest, ExactOpaqueSweepMatchesSkiaIncludingRotationAndFloatStops) {
  const auto local = SkMatrix::MakeAll(0, 1, 0, -1, 0, 96, 0, 0, 1);
  std::array<SkColor4f, 4> colors = {SkColors::kRed,
                                     SkColor4f{0.501f, 0.232f, 0.126f, 1},
                                     SkColors::kBlue, SkColors::kBlue};
  std::array<float, 4> positions = {0, 0.4f, 0.4f, 1};
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  const auto bounds = SkRect::MakeXYWH(4.5f, 4.5f, 87, 87);
  auto encode = [&](float end) {
    flags.setShader(cc::PaintShader::MakeSweepGradient(
        43, 48, colors.data(), positions.data(), colors.size(),
        SkTileMode::kClamp, 0, end, {}, 0, &local));
    return Encode([&](cc::DisplayItemList& display) {
      display.push<cc::DrawRectOp>(bounds, flags);
    });
  };
  for (bool dither : {false, true}) {
    flags.setDither(dither);
    const auto json = encode(360);
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value()) << json;
    EXPECT_FALSE(page->missing_content);
    SkBitmap reference;
    reference.allocN32Pixels(96, 96);
    SkCanvas canvas(reference);
    canvas.clear(SK_ColorWHITE);
    canvas.drawRect(bounds, flags.ToSkPaint());
    ExpectEqualPixels(page->bitmap, reference);
  }
  EXPECT_FALSE(Replay(encode(180)).has_value());
  positions[2] = 0.3f;
  EXPECT_FALSE(Replay(encode(360)).has_value());
  positions[2] = 0.4f;
  colors[1].fA = 0.99f;
  EXPECT_FALSE(Replay(encode(360)).has_value());
}

TEST(ExportTest, RadialPathKeepsFloatStopsAndRejectsOutOfRangeColor) {
  SkColor4f colors[] = {{0.501f, 0.232f, 0.126f, 1}, SkColors::kBlack};
  const auto path = SkPath::Rect(SkRect::MakeWH(96, 96));
  cc::PaintFlags flags;
  auto encode = [&] {
    flags.setShader(cc::PaintShader::MakeRadialGradient(
        {20.5f, 20.5f}, 20, colors, nullptr, 2, SkTileMode::kClamp));
    return Encode([&](cc::DisplayItemList& display) {
      display.push<cc::DrawPathOp>(path, flags);
    });
  };
  for (bool dither : {false, true}) {
    flags.setDither(dither);
    auto page = Replay(encode());
    ASSERT_TRUE(page.has_value());
    SkBitmap reference;
    reference.allocN32Pixels(96, 96);
    SkCanvas canvas(reference);
    canvas.clear(SK_ColorWHITE);
    canvas.drawPath(path, flags.ToSkPaint());
    ExpectEqualPixels(page->bitmap, reference);
  }
  colors[0].fR = 2;
  EXPECT_EQ(encode(), R"({"error":"unsupported"})");
}

TEST(ExportTest, RetainsGradientSpacePaintAlphaAndCoverage) {
  const SkPoint points[] = {{0, 0}, {1, 0}};
  const SkColor4f colors[] = {SkColors::kRed, SkColors::kRed, SkColors::kBlue,
                              SkColors::kBlue};
  const float positions[] = {0, 0.5f, 0.5f, 1};
  const SkMatrix local = SkMatrix::MakeAll(0, -20, 40, 40, 0, 0, 0, 0, 1);
  SkGradient::Interpolation interpolation;
  auto encode = [&] {
    return Encode([&](cc::DisplayItemList& display) {
      cc::PaintFlags flags;
      flags.setAlphaf(0.5f);
      flags.setAntiAlias(true);
      flags.setShader(cc::PaintShader::MakeLinearGradient(
          points, colors, positions, 4, SkTileMode::kClamp, interpolation, 0,
          &local));
      display.push<cc::DrawRectOp>(SkRect::MakeXYWH(10.5f, 0, 40, 40), flags);
      flags.setShader(cc::PaintShader::MakeRadialGradient(
          {20, 60}, 10, colors, positions, 4, SkTileMode::kClamp));
      display.push<cc::DrawPathOp>(
          SkPath::Rect(SkRect::MakeXYWH(0, 40, 40, 40)), flags);
    });
  };
  auto json = encode();
  auto page = Replay(json);
  ASSERT_TRUE(page.has_value()) << json;
  EXPECT_EQ(page->bitmap.getColor(20, 10), 0xffff7f7fu);
  EXPECT_EQ(page->bitmap.getColor(20, 30), 0xff7f7fffu);
  EXPECT_GT(SkColorGetG(page->bitmap.getColor(10, 10)), 127u);
  EXPECT_EQ(page->bitmap.getColor(20, 60), 0xffff7f7fu);
  EXPECT_EQ(page->bitmap.getColor(30, 60), 0xff7f7fffu);
  interpolation.fColorSpace = SkGradient::Interpolation::ColorSpace::kOKLab;
  EXPECT_FALSE(Replay(encode()).has_value());
}

}  // namespace
}  // namespace gallium
