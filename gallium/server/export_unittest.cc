// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/export.h"

#include <array>
#include <limits>
#include <vector>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/discardable_memory_allocator.h"
#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/test/test_discardable_memory_allocator.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/draw_looper.h"
#include "cc/paint/gallium_draw.h"
#include "cc/paint/paint_image_builder.h"
#include "cc/paint/paint_image_generator.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/texture_backing.h"
#include "cc/trees/layer_tree_export.h"
#include "cc/trees/property_tree.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "gallium/server/compose.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/codec/SkGifDecoder.h"
#include "third_party/skia/include/core/SkBlurTypes.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkMaskFilter.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPictureRecorder.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkTextBlob.h"
#include "third_party/skia/include/utils/SkCustomTypeface.h"

namespace gallium {
namespace {

template <typename Draw>
std::string Encode(Draw draw,
                   const SkRRect* mask = nullptr,
                   std::optional<gfx::Rect> footprint = std::nullopt,
                   const base::UnguessableToken* document = nullptr) {
  auto list = base::MakeRefCounted<cc::DisplayItemList>();
  list->StartPaint();
  draw(*list);
  list->EndPaintOfUnpaired(gfx::Rect(96, 96));
  list->Finalize();
  return EncodePictureForTesting(*list, mask, footprint, nullptr, 0, document);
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
  base::DictValue bodies;
  for (auto [key, value] : *frame->FindDict("assets")) {
    auto& asset = value.GetList();
    if (asset[0] == "static") {
      asset[0] = base::Value("pending");
      std::string token = "t" + std::string(key.substr(0, 32));
      bodies.Set(token, std::move(asset[3]));
      asset[3] = base::Value(token);
    }
  }
  RenderStream stream;
  auto page = stream.Apply(*base::WriteJson(*frame));
  while (page.has_value() && page->misses.Take(1)) {
  }
  for (auto [key, value] : bodies) {
    std::string_view body = value.GetString();
    while (page.has_value() && !body.empty()) {
      const auto chunk = body.substr(0, kImageChunkBytes);
      body.remove_prefix(chunk.size());
      auto next = stream.Images({{1, "r0123456789abcdef0123456789abcdef"},
                                 1,
                                 1,
                                 base::DictValue().Set(key, chunk)});
      if (next) {
        page = std::move(*next);
      }
    }
  }
  return page;
}

TEST(ExportTest, RootMotionRequiresScrollAncestryAndNoOtherScroller) {
  cc::PropertyTrees trees;
  auto& transforms = trees.transform_tree_mutable();
  const int viewport = transforms.Insert(cc::TransformNode(), 0);
  const int root = transforms.Insert(cc::TransformNode(), viewport);
  const int picture = transforms.Insert(cc::TransformNode(), root);
  EXPECT_EQ(MovesWithRoot(transforms, picture, root), true);
  EXPECT_EQ(MovesWithRoot(transforms, viewport, root), false);
  auto& node = transforms.MutableNode(picture);
  node.sticky_position_constraint_id = 0;
  EXPECT_FALSE(MovesWithRoot(transforms, picture, root));
  node.sticky_position_constraint_id = -1;
  node.has_potential_animation = true;
  EXPECT_FALSE(MovesWithRoot(transforms, picture, root));
  cc::ScrollNode outer;
  outer.user_scrollable_vertical = true;
  outer.is_composited = true;
  EXPECT_TRUE(FlatRoot(outer, 4, false, false));
  EXPECT_FALSE(FlatRoot(outer, 5, false, false));
  EXPECT_FALSE(FlatRoot(outer, 4, true, false));
  EXPECT_FALSE(FlatRoot(outer, 4, false, true));
  outer.snap_container_data.emplace();
  EXPECT_FALSE(FlatRoot(outer, 4, false, false));
}

TEST(ExportTest, OnlyDefaultDocumentLayerMayShareRootPaint) {
  cc::ExportCoverage proof{gfx::Rect(640, 4096)};
  EXPECT_TRUE(proof.Include(true, false, true, true, true));
  EXPECT_TRUE(proof.Include(false, true, true, false, false));
  EXPECT_TRUE(proof.found_document);
  EXPECT_TRUE(proof.Include(false, false, false, false, false));
  EXPECT_FALSE(proof.Include(false, false, false, true, false));
  EXPECT_FALSE(proof.Include(false, false, true, false, false));
  EXPECT_FALSE(proof.Include(false, false, true, false, true));
  EXPECT_FALSE(proof.Include(false, true, true, false, false));
  proof.IntersectDocument(gfx::Rect(640, 3000), gfx::Rect(0, 200, 640, 3800));
  EXPECT_TRUE(proof.contents == gfx::Rect(0, 200, 640, 2800));
  EXPECT_TRUE(SelectBand({640, 480}, proof.contents, 960, 3616, 7, {}));
  EXPECT_FALSE(SelectBand({640, 480}, proof.contents, 0, 3616, 7, {}));
  EXPECT_FALSE(SelectBand({640, 480}, proof.contents, 2600, 3616, 7, {}));
}

TEST(ExportTest, CertifiedWindowThresholdReversalMissAndEdges) {
  const gfx::Rect painted(640, 4096);
  std::optional<ScrollBand> band;
  auto move = [&](float y) {
    band = SelectBand({640, 480}, painted, y, 3616, 7, band);
    return band;
  };
  EXPECT_EQ(move(0), (ScrollBand{0, 3616, 0, 960, 7}));
  EXPECT_EQ(SelectBand({640, 480}, gfx::Rect(640, 1000), 100, 3616, 7, band),
            (ScrollBand{100, 3616, 0, 960, 7}));
  EXPECT_EQ(SelectBand({640, 480}, gfx::Rect(640, 1000), 360, 3616, 7, band),
            (ScrollBand{360, 3616, 0, 1000, 7}));
  EXPECT_EQ(move(359)->hi, 960);
  EXPECT_EQ(move(360)->hi, 1320);
  EXPECT_EQ(move(360)->hi, 1320);
  EXPECT_EQ(move(960), (ScrollBand{960, 3616, 480, 1920, 7}));
  EXPECT_EQ(move(840)->lo, 480);
  EXPECT_EQ(move(600)->lo, 120);
  EXPECT_EQ(move(3616)->hi, 4096);
  EXPECT_EQ(move(3616)->lo, 3136);
  EXPECT_FALSE(move(-1));
  EXPECT_FALSE(move(0.5f));
  EXPECT_FALSE(move(INFINITY));
  EXPECT_FALSE(move(NAN));
  EXPECT_FALSE(SelectBand({640, 480}, painted, 0, INT_MAX / 2.0f, 7, {}));
  EXPECT_FALSE(SelectBand({640, 480}, gfx::Rect(640, 480), 0, 3616, 7, {}));
  EXPECT_EQ(
      SelectBand({640, 480}, gfx::Rect(0, 900, 640, 600), 960, 3616, 7, {}),
      (ScrollBand{960, 3616, 900, 1500, 7}));
  EXPECT_FALSE(SelectBand({640, 480}, gfx::Rect(639, 4096), 0, 3616, 7, {}));
}

TEST(ExportTest, BothOffscreenEndsReplayAndOptionalFailuresKeepVisible) {
  for (int failure : {0, 1, 2}) {
    auto display = base::MakeRefCounted<cc::DisplayItemList>();
    for (int row = 0; row < 64; ++row) {
      cc::PaintFlags fill;
      fill.setColor(SkColorSetRGB(row, 0, 0));
      display->StartPaint();
      if (row == 28 && failure == 1) {
        display->push<cc::RotateOp>(30.f);
      }
      for (int i = 0; i < (row == 28 && failure == 2 ? 8193 : 1); ++i) {
        display->push<cc::DrawRectOp>(SkRect::MakeXYWH(0, row * 64, 640, 64),
                                      fill);
      }
      display->EndPaintOfUnpaired(gfx::Rect(0, row * 64, 640, 64));
    }
    display->Finalize();
    cc::ExportCoverage proof{gfx::Rect(640, 4096)};
    ASSERT_TRUE(proof.Include(true, false, true, true, true));
    ASSERT_TRUE(proof.Include(false, true, true, false, false));
    proof.IntersectDocument(gfx::Rect(640, 4096), gfx::Rect(640, 4096));
    auto band = SelectBand({640, 480}, proof.contents, 960, 3616, 7, {});
    ASSERT_EQ(band, (ScrollBand{960, 3616, 480, 1920, 7}));
    auto json = EncodeBandForTesting(*display, {640, 480}, band);
    EXPECT_EQ(band.has_value(), !failure);
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->bitmap.getColor(10, 0), SkColorSetRGB(15, 0, 0));
    if (failure) {
      continue;
    }
    auto state = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(state);
    auto* picture = state->FindDict("layers")->FindDict("7");
    EXPECT_LT(picture->FindList("ops")->size(), 64u);
    for (int y : {840, 1080}) {
      (*picture->FindList("geometry"))[9] = base::Value(-y);
      auto result = Replay(*base::WriteJson(*state));
      ASSERT_TRUE(result.has_value());
      auto pose = band;
      pose->y = y;
      auto fresh =
          Replay(EncodeBandForTesting(*display, {640, 480}, pose, true));
      ASSERT_TRUE(fresh.has_value());
      ASSERT_EQ(result->bitmap.computeByteSize(),
                fresh->bitmap.computeByteSize());
      for (int pixel = 0; pixel < 640 * 480; ++pixel) {
        ASSERT_EQ(result->bitmap.getColor(pixel % 640, pixel / 640),
                  fresh->bitmap.getColor(pixel % 640, pixel / 640));
      }
      for (int line = 0; line < 480; ++line) {
        EXPECT_EQ(result->bitmap.getColor(10, line),
                  SkColorSetRGB((line + y) / 64, 0, 0));
      }
    }
  }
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

class NoDecodeGenerator : public cc::PaintImageGenerator {
 public:
  explicit NoDecodeGenerator(
      int size,
      std::vector<cc::FrameMetadata> frames = {cc::FrameMetadata()})
      : PaintImageGenerator(SkImageInfo::MakeN32Premul(size, size),
                            {},
                            std::move(frames)) {
    metadata_.image_type = cc::ImageType::kPNG;
  }
  sk_sp<const SkData> GetEncodedData() const override { return nullptr; }
  bool GetPixels(SkPixmap pixels,
                 size_t,
                 cc::PaintImage::GeneratorClientId,
                 uint64_t) override {
    ADD_FAILURE() << "Restricted image decoded";
    return false;
  }
  bool QueryYUVA(const SkYUVAPixmapInfo::SupportedDataTypes&,
                 SkYUVAPixmapInfo*) const override {
    return false;
  }
  bool GetYUVAPlanes(const SkYUVAPixmaps&,
                     size_t,
                     uint64_t,
                     cc::PaintImage::GeneratorClientId) override {
    return false;
  }
  const cc::ImageHeaderMetadata* GetMetadataForDecodeAcceleration()
      const override {
    return &metadata_;
  }

 protected:
  cc::ImageHeaderMetadata metadata_;
};

class SignalGenerator final : public NoDecodeGenerator {
 public:
  explicit SignalGenerator(std::unique_ptr<SkCodec> codec)
      : NoDecodeGenerator(
            96,
            std::vector<cc::FrameMetadata>(3,
                                           {true, base::Milliseconds(1500)})),
        codec_(std::move(codec)) {
    metadata_.image_type = cc::ImageType::kGIF;
  }

  bool GetPixels(SkPixmap pixels,
                 size_t index,
                 cc::PaintImage::GeneratorClientId,
                 uint64_t) override {
    decoded.push_back(index);
    if (lose_frame) {
      return false;
    }
    if (markers) {
      const auto left = SkIRect::MakeXYWH(32, 40, 1, 1);
      const auto right = SkIRect::MakeXYWH(33, 40, 1, 1);
      return pixels.erase(SkColors::kMagenta) &&
             pixels.erase(SkColors::kRed, &left) &&
             pixels.erase(SkColors::kBlue, &right);
    }
    SkCodec::Options options;
    options.fFrameIndex = index;
    return codec_->getPixels(pixels, &options) == SkCodec::kSuccess;
  }

  cc::PaintImage::ContentId GetContentIdForFrame(size_t index) const override {
    if (invalidate_on_decode && !decoded.empty()) {
      return cc::PaintImage::kInvalidContentId;
    }
    return PaintImageGenerator::GetContentIdForFrame(index);
  }

  bool markers = false;
  bool lose_frame = false;
  bool invalidate_on_decode = false;
  std::vector<size_t> decoded;

 private:
  std::unique_ptr<SkCodec> codec_;
};

cc::PaintImage MarkReadable(const cc::PaintImage& image,
                            const base::UnguessableToken& document,
                            SkRect src,
                            SkRect dst);

TEST(ExportTest, InlineAnimationBindsOnlySelectedReadableFrame) {
  base::TestDiscardableMemoryAllocator allocator;
  base::DiscardableMemoryAllocator::SetInstance(&allocator);
  const auto path =
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
          .AppendASCII("gallium/fixtures/animated-image/signal.gif");
  auto codec = SkGifDecoder::Decode(
      SkData::MakeFromFileName(path.value().c_str()), nullptr);
  ASSERT_TRUE(codec);
  ASSERT_EQ(codec->getFrameCount(), 3);
  auto signal = sk_make_sp<SignalGenerator>(std::move(codec));
  using Image = cc::PaintImage;
  using Builder = cc::PaintImageBuilder;
  const auto id = Image::GetNextId();
  auto make = [id](sk_sp<cc::PaintImageGenerator> generator) {
    return Builder::WithDefault()
        .set_id(id)
        .set_animation_type(Image::AnimationType::kAnimated)
        .set_repetition_count(cc::kAnimationLoopOnce)
        .set_paint_image_generator(std::move(generator))
        .TakePaintImage();
  };
  const auto original = make(signal);
  const auto full = SkRect::MakeWH(96, 96);
  const auto document = base::UnguessableToken::Create();
  const auto image = MarkReadable(original, document, full, full);
  auto encode = [&](const Image& draw, const Image* captured, size_t index,
                    int count = 1, const SkRRect* mask = nullptr) {
    auto list = base::MakeRefCounted<cc::DisplayItemList>();
    list->StartPaint();
    cc::PaintFlags flags;
    const auto rect = SkRect::MakeWH(96, 96);
    if (mask) {
      list->push<cc::ClipRectOp>(SkRect::MakeWH(48, 96), SkClipOp::kIntersect,
                                 false);
    }
    for (int repeat = 0; repeat < count; ++repeat) {
      list->push<cc::DrawImageRectOp>(draw, rect, rect, SkSamplingOptions(),
                                      &flags,
                                      SkCanvas::kStrict_SrcRectConstraint);
    }
    list->EndPaintOfUnpaired(gfx::Rect(96, 96));
    list->Finalize();
    return EncodePictureForTesting(*list, mask, std::nullopt, captured, index,
                                   &document);
  };
  constexpr std::array<SkColor, 3> colors = {0xffe03040, 0xffffb435,
                                             0xff16b66a};
  for (size_t index = 0; index < std::size(colors); ++index) {
    auto json = encode(image, &image, index);
    auto capture = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(capture && capture->FindDict("assets"));
    EXPECT_EQ(capture->FindDict("assets")->size(), 1u);
    EXPECT_EQ(json.find("\"static\""), std::string::npos);
    auto result = Replay(json);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->bitmap.getColor(48, 48), colors[index]);
  }
  EXPECT_EQ(signal->decoded, (std::vector<size_t>{0, 1, 2}));
  signal->markers = true;
  auto reference = base::JSONReader::ReadDict(encode(image, &image, 1),
                                              base::JSON_PARSE_RFC);
  ASSERT_TRUE(reference);
  auto& op = reference->FindListByDottedPath("layers.2.ops")->back().GetList();
  ASSERT_EQ(op[0], "image");
  ASSERT_EQ(op[11], 0);
  op[11] = base::Value(3);
  op[13] = base::Value(true);
  for (bool cropped : {false, true}) {
    auto list = base::MakeRefCounted<cc::DisplayItemList>();
    list->StartPaint();
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    const auto rect =
        cropped ? SkRect::MakeXYWH(32, 40, 2, 1) : SkRect::MakeWH(96, 96);
    list->push<cc::DrawImageRectOp>(
        MarkReadable(original, document, rect, rect), rect, rect,
        SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear), &flags,
        SkCanvas::kStrict_SrcRectConstraint);
    list->EndPaintOfUnpaired(gfx::Rect(96, 96));
    list->Finalize();
    auto json = EncodePictureForTesting(*list, nullptr, std::nullopt, &image, 1,
                                        &document);
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->bitmap.getColor(32, 40), SK_ColorRED);
    EXPECT_EQ(page->bitmap.getColor(33, 40), SK_ColorBLUE);
    auto capture = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(capture);
    if (cropped) {
      ASSERT_EQ(capture->FindDict("assets")->size(), 1u);
      for (auto [key, value] : *capture->FindDict("assets")) {
        EXPECT_EQ(value.GetList()[3], "/wAA/wAA//8=");
      }
      op[1] = base::Value(32);
      op[2] = base::Value(40);
      op[6] = base::Value(32);
      op[7] = base::Value(40);
      op[3] = base::Value(2);
      op[4] = base::Value(1);
      op[8] = base::Value(34);
      op[9] = base::Value(41);
    }
    auto native_sampling = Replay(*base::WriteJson(*reference));
    ASSERT_TRUE(native_sampling.has_value());
    for (int y = 0; y < 96; ++y) {
      for (int x = 0; x < 96; ++x) {
        ASSERT_EQ(page->bitmap.getColor(x, y),
                  native_sampling->bitmap.getColor(x, y));
      }
    }
  }
  signal->markers = false;
  auto mask = SkRRect::MakeRectXY(SkRect::MakeWH(96, 96), 20, 20);
  auto clipped = Replay(encode(image, &image, 2, 1, &mask));
  ASSERT_TRUE(clipped.has_value());
  EXPECT_EQ(clipped->bitmap.getColor(20, 48), colors[2]);
  EXPECT_EQ(clipped->bitmap.getColor(0, 0), SK_ColorWHITE);
  EXPECT_EQ(clipped->bitmap.getColor(70, 48), SK_ColorWHITE);
  signal->decoded.clear();
  constexpr auto* unsupported = R"({"error":"unsupported"})";
  EXPECT_EQ(encode(original, &original, 1), unsupported);
  EXPECT_EQ(encode(MarkReadable(original, base::UnguessableToken::Create(),
                                full, full),
                   &image, 1),
            unsupported);
  EXPECT_EQ(
      encode(MarkReadable(original, document, full, SkRect::MakeWH(95, 96)),
             &image, 1),
      unsupported);
  EXPECT_EQ(encode(image, nullptr, 0), unsupported);
  EXPECT_EQ(encode(image, &image, 3), unsupported);
  const auto replacement =
      make(sk_make_sp<NoDecodeGenerator>(96, image.GetFrameMetadata()));
  EXPECT_EQ(encode(replacement, &image, 1), unsupported);
  auto swapped = make(sk_make_sp<SignalGenerator>(SkGifDecoder::Decode(
      SkData::MakeFromFileName(path.value().c_str()), nullptr)));
  swapped.gallium_hint = image.gallium_hint;
  EXPECT_EQ(encode(swapped, &swapped, 1), unsupported);
  EXPECT_EQ(
      encode(
          Builder::WithCopy(image).set_id(Image::GetNextId()).TakePaintImage(),
          &image, 1),
      unsupported);
  EXPECT_EQ(encode(Builder::WithCopy(image)
                       .set_reset_animation_sequence_id(1)
                       .TakePaintImage(),
                   &image, 1),
            unsupported);
  EXPECT_EQ(
      encode(Builder::WithCopy(image).set_is_multipart(true).TakePaintImage(),
             &image, 1),
      unsupported);
  EXPECT_EQ(
      encode(Builder::WithCopy(image)
                 .set_completion_state(Image::CompletionState::kPartiallyDone)
                 .TakePaintImage(),
             &image, 1),
      unsupported);
  auto incomplete = image.GetFrameMetadata();
  incomplete[1].complete = false;
  auto partial = make(sk_make_sp<NoDecodeGenerator>(96, incomplete));
  EXPECT_EQ(encode(partial, &partial, 1), unsupported);
  auto denied = Builder::WithCopy(image)
                    .set_is_read_back_disallowed(true)
                    .TakePaintImage();
  denied.gallium_hint = base::MakeRefCounted<cc::GalliumImageHint>(image);
  denied.gallium_hint->revoked.Set();
  EXPECT_EQ(encode(denied, &image, 1), unsupported);
  EXPECT_TRUE(signal->decoded.empty());
  signal->lose_frame = true;
  EXPECT_EQ(encode(image, &image, 1), unsupported);
  signal->lose_frame = false;
  signal->decoded.clear();
  signal->invalidate_on_decode = true;
  EXPECT_EQ(encode(image, &image, 1), unsupported);
  EXPECT_EQ(signal->decoded, std::vector<size_t>{1});
  signal->invalidate_on_decode = false;
  signal->decoded.clear();
  constexpr size_t capacity = kMaxImageBytes / (96 * 96 * 4);
  EXPECT_EQ(encode(image, &image, 2, capacity + 1), unsupported);
  EXPECT_EQ(signal->decoded, std::vector<size_t>(capacity, 2));
  base::DiscardableMemoryAllocator::SetInstance(nullptr);
}

class AuthorizedGenerator final : public NoDecodeGenerator {
 public:
  explicit AuthorizedGenerator(int size) : NoDecodeGenerator(size) {}
  bool GetPixels(SkPixmap pixels,
                 size_t,
                 cc::PaintImage::GeneratorClientId,
                 uint64_t) override {
    return pixels.erase(SkColors::kGreen);
  }
};

cc::PaintImage Sprite(int size = 8) {
  SkBitmap bitmap;
  bitmap.allocPixels(SkImageInfo::Make(size, size, kRGBA_8888_SkColorType,
                                       kPremul_SkAlphaType,
                                       SkColorSpace::MakeSRGB()));
  bitmap.eraseColor(SK_ColorMAGENTA);
  for (int y = 2; y < 6; ++y) {
    for (int x = 2; x < 6; ++x) {
      const auto marker = (x < 4 && y < 4) ? SkColorSetARGB(128, 0, 255, 0)
                                           : SkColorSetRGB(16 * x, 16 * y, 0);
      bitmap.erase(marker, SkIRect::MakeXYWH(x, y, 1, 1));
    }
  }
  bitmap.setImmutable();
  return cc::PaintImageBuilder::WithDefault()
      .set_id(cc::PaintImage::GetNextId())
      .set_image(SkImages::RasterFromBitmap(bitmap),
                 cc::PaintImage::GetNextContentId())
      .TakePaintImage();
}

TEST(ExportTest, IsolatedRenditionBytesAndNativeReplay) {
  const auto image = Sprite();
  const auto full = SkRect::MakeWH(8, 8);
  const auto crop = SkRect::MakeXYWH(2, 2, 4, 4);
  constexpr auto strict = SkCanvas::kStrict_SrcRectConstraint;
  for (const auto filter : {SkFilterMode::kNearest, SkFilterMode::kLinear}) {
    const SkSamplingOptions sampling(filter);
    for (auto src : {full, crop}) {
      for (int divisor : {1, 2}) {
        const int size = src.round().width() / divisor;
        SCOPED_TRACE(testing::Message() << "filter=" << int(filter) << " src="
                                        << src.width() << " output=" << size);
        const gfx::Rect footprint(20, 30, size, size);
        const auto dst = SkRect::MakeXYWH(20, 30, size, size);
        const auto clip = SkRect::MakeXYWH(19, 29, size + 2, size + 2);
        const auto stripe = SkRect::MakeXYWH(20 + size, 0, 4, 96);
        cc::PaintFlags flags;
        flags.setAlphaf(0.5f);
        const auto json = Encode(
            [&](cc::DisplayItemList& display) {
              cc::PaintFlags fill;
              fill.setColor(SK_ColorBLUE);
              display.push<cc::ClipRectOp>(clip, SkClipOp::kIntersect, false);
              display.push<cc::DrawRectOp>(SkRect::MakeWH(96, 96), fill);
              display.push<cc::DrawImageRectOp>(image, src, dst, sampling,
                                                &flags, strict);
              fill.setColor(SK_ColorRED);
              display.push<cc::DrawRectOp>(stripe, fill);
            },
            nullptr, footprint);
        auto frame = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 12);
        ASSERT_TRUE(frame && frame->FindDict("assets")) << json;
        const auto& assets = *frame->FindDict("assets");
        ASSERT_EQ(assets.size(), 1u);
        const auto& body = assets.begin()->second.GetList();
        ASSERT_EQ(body.size(), 4u);
        EXPECT_EQ(body[0], "static");
        EXPECT_EQ(body[1], size);
        EXPECT_EQ(body[2], size);

        SkBitmap expected;
        expected.allocN32Pixels(size, size);
        expected.eraseColor(SK_ColorTRANSPARENT);
        SkCanvas(expected).drawImageRect(image.GetSwSkImage(), src,
                                         SkRect::MakeWH(size, size), sampling,
                                         nullptr, strict);
        const auto info = SkImageInfo::Make(size, size, kRGBA_8888_SkColorType,
                                            kUnpremul_SkAlphaType);
        std::vector<uint8_t> rgba(info.computeMinByteSize());
        ASSERT_TRUE(
            expected.readPixels(info, rgba.data(), info.minRowBytes(), 0, 0));
        EXPECT_EQ(body[3], base::Base64Encode(rgba));

        SkBitmap reference;
        reference.allocN32Pixels(96, 96);
        reference.eraseColor(SK_ColorWHITE);
        SkCanvas canvas(reference);
        canvas.clipRect(clip);
        canvas.drawColor(SK_ColorBLUE);
        SkPaint paint;
        paint.setAlphaf(0.5f);
        canvas.drawImageRect(image.GetSwSkImage(), src, dst, sampling, &paint,
                             strict);
        paint.setColor(SK_ColorRED);
        canvas.drawRect(stripe, paint);
        auto page = Replay(json);
        ASSERT_TRUE(page.has_value());
        for (int pixel = 0; pixel < 96 * 96; ++pixel) {
          ASSERT_EQ(page->bitmap.getColor(pixel % 96, pixel / 96),
                    reference.getColor(pixel % 96, pixel / 96))
              << pixel;
        }
      }
    }
  }
}

TEST(ExportTest, IsolatedRenditionRejectsBeforeFallbackOrDecode) {
  constexpr auto* unsupported = R"({"error":"unsupported"})";
  const auto image = Sprite();
  const auto crop = SkRect::MakeXYWH(2, 2, 4, 4);
  const auto dst = SkRect::MakeXYWH(10, 20, 2, 2);
  const gfx::Rect footprint(10, 20, 2, 2);
  cc::PaintFlags flags;
  auto constraint = SkCanvas::kStrict_SrcRectConstraint;
  auto clip = dst;
  bool rotate = false;
  auto encode = [&](const cc::PaintImage& source, SkRect src, SkRect target,
                    SkSamplingOptions sampling = {},
                    const SkRRect* mask = nullptr) {
    return Encode(
        [&](cc::DisplayItemList& display) {
          display.push<cc::ClipRectOp>(clip, SkClipOp::kIntersect, false);
          if (rotate) {
            display.push<cc::RotateOp>(90.f);
          }
          display.push<cc::DrawImageRectOp>(source, src, target, sampling,
                                            &flags, constraint);
        },
        mask, footprint);
  };
  ASSERT_NE(encode(image, crop, dst), unsupported);
  auto denied = cc::PaintImageBuilder::WithCopy(image)
                    .set_is_read_back_disallowed(true)
                    .TakePaintImage();
  EXPECT_EQ(encode(denied, crop, dst), unsupported);
  denied.gallium_hint = base::MakeRefCounted<cc::GalliumImageHint>(image);
  EXPECT_EQ(encode(denied, crop, dst), unsupported);
  denied.gallium_hint->revoked.Set();
  EXPECT_EQ(encode(denied, crop, dst), unsupported);
  const auto texture =
      cc::PaintImageBuilder::WithDefault()
          .set_id(cc::PaintImage::GetNextId())
          .set_texture_backing(sk_make_sp<UnreadableTexture>(),
                               cc::PaintImage::GetNextContentId())
          .TakePaintImage();
  EXPECT_EQ(encode(texture, crop, dst), unsupported);
  EXPECT_EQ(
      encode(cc::PaintImageBuilder::WithDefault()
                 .set_id(cc::PaintImage::GetNextId())
                 .set_paint_image_generator(sk_make_sp<NoDecodeGenerator>(8))
                 .TakePaintImage(),
             crop, dst),
      unsupported);
  EXPECT_EQ(encode(Sprite(1025), crop, dst), unsupported);
  EXPECT_EQ(encode(image, crop.makeOffset(0.5f, 0), dst), unsupported);
  EXPECT_EQ(encode(image, crop.makeOffset(3, 0), dst), unsupported);
  EXPECT_EQ(encode(image, SkRect::MakeWH(3, 3), dst), unsupported);
  EXPECT_EQ(encode(image, SkRect::MakeWH(1, 1), dst), unsupported);
  EXPECT_EQ(encode(image, crop, dst.makeOffset(0, 0.5f)), unsupported);
  EXPECT_EQ(encode(image, crop, dst.makeOffset(1, 0)), unsupported);
  EXPECT_EQ(
      encode(image, crop, SkRect::MakeWH(std::numeric_limits<float>::max(), 2)),
      unsupported);
  EXPECT_EQ(
      encode(image, crop, dst, SkSamplingOptions(SkCubicResampler::Mitchell())),
      unsupported);
  EXPECT_EQ(
      encode(image, crop, dst,
             SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear)),
      unsupported);
  const auto mask = SkRRect::MakeRectXY(dst, 1, 1);
  EXPECT_EQ(encode(image, crop, dst, {}, &mask), unsupported);
  constraint = SkCanvas::kFast_SrcRectConstraint;
  EXPECT_EQ(encode(image, crop, dst), unsupported);
  constraint = SkCanvas::kStrict_SrcRectConstraint;
  clip = dst.makeOffset(1, 0);
  EXPECT_EQ(encode(image, crop, dst), unsupported);
  clip = dst;
  rotate = true;
  EXPECT_EQ(encode(image, crop, dst), unsupported);
  rotate = false;
  flags.setAntiAlias(true);
  EXPECT_EQ(encode(image, crop, dst), unsupported);
  flags.setAntiAlias(false);
  flags.setBlendMode(SkBlendMode::kDstIn);
  EXPECT_EQ(encode(image, crop, dst), unsupported);
}

TEST(ExportTest, IsolatedRenditionChargesRepeatedOutputBeforeAllocation) {
  const auto image = Sprite(128);
  const auto src = SkRect::MakeWH(128, 128);
  const auto dst = SkRect::MakeWH(64, 64);
  cc::PaintFlags flags;
  auto encode = [&](size_t count) {
    return Encode(
        [&](cc::DisplayItemList& display) {
          for (size_t i = 0; i < count; ++i) {
            display.push<cc::DrawImageRectOp>(
                image, src, dst, SkSamplingOptions(), &flags,
                SkCanvas::kStrict_SrcRectConstraint);
          }
        },
        nullptr, gfx::Rect(64, 64));
  };
  constexpr size_t limit = kStaticDrawBytes / (64 * 64 * 4);
  EXPECT_TRUE(Replay(encode(limit)).has_value());
  EXPECT_EQ(encode(limit + 1), R"({"error":"unsupported"})");
}

TEST(ExportTest, RedactsRestrictedGeneratorBeforeDecode) {
  base::TestDiscardableMemoryAllocator allocator;
  base::DiscardableMemoryAllocator::SetInstance(&allocator);
  using Builder = cc::PaintImageBuilder;
  using Image = cc::PaintImage;
  auto make = [](int size) {
    return Builder::WithDefault()
        .set_id(Image::GetNextId())
        .set_paint_image_generator(sk_make_sp<NoDecodeGenerator>(size))
        .set_is_read_back_disallowed(true)
        .TakePaintImage();
  };
  const auto image = make(32);
  ASSERT_TRUE(image.GetImageHeaderMetadata());
  enum class Group { kNone, kOpacity, kMask };
  auto encode = [](const Image& source, Group group = Group::kNone,
                   bool crop = false) {
    return Encode([&](cc::DisplayItemList& display) {
      cc::PaintFlags flags;
      flags.setColor(SK_ColorRED);
      display.push<cc::DrawRectOp>(SkRect::MakeWH(96, 96), flags);
      if (group == Group::kOpacity) {
        display.push<cc::SaveLayerAlphaOp>(0.5f);
      } else if (group == Group::kMask) {
        flags.setBlendMode(SkBlendMode::kDstIn);
        display.push<cc::SaveLayerOp>(flags);
        flags.setBlendMode(SkBlendMode::kSrcOver);
      }
      display.push<cc::DrawImageRectOp>(
          source,
          crop ? SkRect::MakeXYWH(8, 0, 16, 32)
               : SkRect::MakeIWH(source.width(), source.height()),
          SkRect::MakeXYWH(32, 0, 32, 32), SkSamplingOptions(), &flags,
          SkCanvas::kStrict_SrcRectConstraint);
      if (group != Group::kNone) {
        display.push<cc::RestoreOp>();
      }
    });
  };
  constexpr std::string_view no_assets = R"("assets":{})";
  auto expect_redacted = [&](const std::string& json, bool opacity = false) {
    EXPECT_NE(json.find(no_assets), std::string::npos) << json;
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value()) << json;
    EXPECT_TRUE(page->protected_images);
    EXPECT_EQ(page->bitmap.getColor(31, 15), SK_ColorRED);
    if (!opacity) {
      EXPECT_EQ(page->bitmap.getColor(40, 15), SK_ColorLTGRAY);
    }
  };

  const auto full = encode(image);
  expect_redacted(full);
  EXPECT_EQ(encode(image, Group::kNone, /*crop=*/true), full);
  expect_redacted(encode(image, Group::kOpacity), /*opacity=*/true);
  expect_redacted(
      encode(Builder::WithCopy(image)
                 .set_completion_state(Image::CompletionState::kPartiallyDone)
                 .TakePaintImage()));

  constexpr auto* unsupported = R"({"error":"unsupported"})";
  EXPECT_EQ(encode(image, Group::kMask), unsupported);
  EXPECT_EQ(
      encode(Builder::WithCopy(image).set_is_multipart(true).TakePaintImage()),
      unsupported);
  EXPECT_EQ(encode(Builder::WithCopy(image)
                       .set_animation_type(Image::AnimationType::kAnimated)
                       .TakePaintImage()),
            unsupported);

  auto hinted = image;
  auto authorize = [&](int size) {
    hinted.gallium_hint = base::MakeRefCounted<cc::GalliumImageHint>(
        Builder::WithDefault()
            .set_id(Image::GetNextId())
            .set_paint_image_generator(sk_make_sp<AuthorizedGenerator>(size))
            .TakePaintImage());
  };
  hinted.gallium_hint = base::MakeRefCounted<cc::GalliumImageHint>(image);
  expect_redacted(encode(hinted));
  authorize(16);
  expect_redacted(encode(hinted));
  authorize(32);
  expect_redacted(encode(hinted, Group::kNone, /*crop=*/true));
  EXPECT_TRUE(hinted.is_read_back_disallowed());
  expect_redacted(encode(image));
  hinted.gallium_hint->revoked.Set();
  expect_redacted(encode(hinted));
  expect_redacted(encode(make(513)));
  base::DiscardableMemoryAllocator::SetInstance(nullptr);
}

class RejectingGenerator final : public NoDecodeGenerator {
 public:
  using NoDecodeGenerator::NoDecodeGenerator;
  bool GetPixels(SkPixmap,
                 size_t,
                 cc::PaintImage::GeneratorClientId,
                 uint64_t) override {
    ++attempts;
    return false;
  }
  int attempts = 0;
};

cc::PaintImage MarkReadable(const cc::PaintImage& image,
                            const base::UnguessableToken& document,
                            SkRect src,
                            SkRect dst) {
  auto marked = image;
  marked.gallium_hint =
      base::MakeRefCounted<cc::GalliumImageHint>(cc::PaintImage());
  cc::BindGalliumDraw(
      *marked.gallium_hint,
      {document, 7, 123, image.GetKeyForFrame(0), src, dst, image});
  return marked;
}

TEST(ExportTest, StaticMarkerRejectsSameSizeSubstitutionAndStaleDraw) {
  auto document = base::UnguessableToken::Create();
  const auto rect = SkRect::MakeWH(8, 8);
  auto make = [](sk_sp<cc::PaintImageGenerator> generator) {
    return cc::PaintImageBuilder::WithDefault()
        .set_id(42)
        .set_paint_image_generator(std::move(generator))
        .TakePaintImage();
  };
  auto original = make(sk_make_sp<AuthorizedGenerator>(8));
  auto marked = MarkReadable(original, document, rect, rect);
  auto count = [&](const cc::PaintImage& image, SkRect src) {
    const auto json = Encode(
        [&](cc::DisplayItemList& display) {
          cc::PaintFlags flags;
          display.push<cc::DrawImageRectOp>(
              image, src, rect, SkSamplingOptions(), &flags,
              SkCanvas::kStrict_SrcRectConstraint);
        },
        nullptr, std::nullopt, &document);
    auto frame = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    return frame->FindDict("assets")->size();
  };
  EXPECT_EQ(count(original, rect), 0u);
  EXPECT_EQ(count(marked, rect), 1u);
  EXPECT_EQ(count(marked, SkRect::MakeWH(4, 8)), 0u);
  auto other = make(sk_make_sp<NoDecodeGenerator>(8));
  other.gallium_hint = marked.gallium_hint;
  EXPECT_EQ(count(other, rect), 0u);
  document = base::UnguessableToken::Create();
  EXPECT_EQ(count(marked, rect), 0u);
}

TEST(ExportTest, FailedReadableDecodesConsumeWorkButEmitNoAssets) {
  const auto document = base::UnguessableToken::Create();
  auto make = [](sk_sp<cc::PaintImageGenerator> generator) {
    return cc::PaintImageBuilder::WithDefault()
        .set_id(cc::PaintImage::GetNextId())
        .set_paint_image_generator(std::move(generator))
        .TakePaintImage();
  };
  const auto small = make(sk_make_sp<AuthorizedGenerator>(8));
  for (int size : {400, 8}) {
    auto rejected = sk_make_sp<RejectingGenerator>(size);
    const auto image = make(rejected);
    const auto json = Encode(
        [&](cc::DisplayItemList& display) {
          cc::PaintFlags flags;
          auto draw = [&](const cc::PaintImage& source, int x) {
            const auto src = SkRect::MakeWH(source.width(), source.height());
            const auto dst = SkRect::MakeXYWH(x, 0, 8, 8);
            display.push<cc::DrawImageRectOp>(
                MarkReadable(source, document, src, dst), src, dst,
                SkSamplingOptions(), &flags,
                SkCanvas::kStrict_SrcRectConstraint);
          };
          for (int i = 0; i < 33; ++i) {
            draw(image, 0);
          }
          draw(small, 8);
        },
        nullptr, std::nullopt, &document);
    EXPECT_EQ(rejected->attempts, size == 400 ? 3 : 32);
    auto frame = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->FindDict("assets")->size(), size == 400 ? 1u : 0u);
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value());
    EXPECT_EQ(page->bitmap.getColor(0, 0), SK_ColorLTGRAY);
    EXPECT_EQ(page->bitmap.getColor(8, 0),
              size == 400 ? SK_ColorGREEN : SK_ColorLTGRAY);
    EXPECT_EQ(page->missing_content, size == 400);
  }
}

class SplitGenerator : public NoDecodeGenerator {
 public:
  SplitGenerator() : NoDecodeGenerator(1024) {}
  bool GetPixels(SkPixmap pixels,
                 size_t,
                 cc::PaintImage::GeneratorClientId,
                 uint64_t) override {
    const auto right = SkIRect::MakeXYWH(pixels.width() / 2, 0,
                                         pixels.width() / 2, pixels.height());
    return pixels.erase(SkColors::kGreen) &&
           pixels.erase(SkColors::kBlue, &right);
  }
};

TEST(ExportTest, ShrinksOversizedStaticImagesWithinTheTotalBudget) {
  base::TestDiscardableMemoryAllocator allocator;
  base::DiscardableMemoryAllocator::SetInstance(&allocator);
  const auto image =
      cc::PaintImageBuilder::WithDefault()
          .set_id(cc::PaintImage::GetNextId())
          .set_paint_image_generator(sk_make_sp<SplitGenerator>())
          .TakePaintImage();
  const auto document = base::UnguessableToken::Create();
  const auto json = Encode(
      [&](cc::DisplayItemList& display) {
        cc::PaintFlags flags;
        auto draw = [&](SkRect src, float y) {
          const auto dst = SkRect::MakeXYWH(0, y, 96, 32);
          display.push<cc::DrawImageRectOp>(
              MarkReadable(image, document, src, dst), src, dst,
              SkSamplingOptions(), &flags, SkCanvas::kStrict_SrcRectConstraint);
        };
        draw(SkRect::MakeWH(1024, 1024), 0);
        draw(SkRect::MakeLTRB(512, 0, 1024, 1024), 32);
        draw(SkRect::MakeWH(1024, 1024), 64);
      },
      nullptr, std::nullopt, &document);
  EXPECT_NE(json.find(R"(["static",96,32,)"), std::string::npos);
  EXPECT_EQ(json.find(R"(["static",512,512,)"), std::string::npos);
  auto page = Replay(json);
  ASSERT_TRUE(page.has_value());
  EXPECT_EQ(page->bitmap.getColor(46, 16), SK_ColorGREEN);
  EXPECT_EQ(page->bitmap.getColor(50, 16), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(0, 48), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(95, 48), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(48, 80), SK_ColorLTGRAY);
  EXPECT_TRUE(page->missing_content);
  base::DiscardableMemoryAllocator::SetInstance(nullptr);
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

TEST(ExportTest, BitmapGlyphMatchesFractionalStrictReplay) {
  const auto info = SkImageInfo::Make(136, 128, kRGBA_8888_SkColorType,
                                      kUnpremul_SkAlphaType);
  std::vector<uint8_t> bytes(info.computeMinByteSize());
  unsigned seed = 42;
  for (auto& byte : bytes) {
    seed = 1664525 * seed + 1013904223;
    byte = seed >> 24;
  }
  SkPixmap source(info, bytes.data(), info.minRowBytes());
  auto image = SkImages::RasterFromPixmapCopy(source);
  for (float x : {29.359375f, 56.f, 116.f}) {
    for (int shift : {0, 2}) {
      const float baseline = (x < 50 ? 82 : 181) + shift;
      const float size = x < 50 ? 24 : 48;
      auto metrics =
          mojom::BitmapGlyphMetrics::New(x, baseline, 0, 101, size, 109);
      auto dst = BitmapGlyphDestination(*metrics, 136, 128);
      ASSERT_TRUE(dst);
      const float scale = size / 109;
      auto original =
          SkRect::MakeXYWH(x, baseline - scale * 101, scale * 136, scale * 128);
      EXPECT_EQ(*dst, original);
      const auto box = dst->roundOut();
      auto rgba = SampleBitmapGlyph(source, *dst);
      auto target = info.makeDimensions(box.size());
      ASSERT_EQ(rgba.size(), target.computeMinByteSize());
      for (size_t i = 0; i < rgba.size(); i += 4) {
        if (!rgba[i + 3]) {
          ASSERT_EQ(rgba[i] | rgba[i + 1] | rgba[i + 2], 0);
        }
      }
      auto result = SkImages::RasterFromPixmapCopy(
          SkPixmap(target, rgba.data(), target.minRowBytes()));
      for (SkColor background : {0u, 0xff000000u, 0xffffffffu, 0x80173953u}) {
        SkBitmap direct, packed;
        direct.allocN32Pixels(200, 200);
        packed.allocN32Pixels(200, 200);
        direct.eraseColor(background);
        packed.eraseColor(background);
        SkCanvas(direct).drawImageRect(
            image, SkRect::Make(image->dimensions()), original,
            SkSamplingOptions(SkFilterMode::kLinear), nullptr,
            SkCanvas::kStrict_SrcRectConstraint);
        SkCanvas(packed).drawImageRect(
            result, SkRect::Make(box),
            SkSamplingOptions(SkFilterMode::kNearest), nullptr);
        for (int row = 0; row < 200; ++row) {
          for (int col = 0; col < 200; ++col) {
            ASSERT_EQ(*direct.getAddr32(col, row), *packed.getAddr32(col, row))
                << x << "," << baseline << " at " << col << "," << row;
          }
        }
      }
    }
  }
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

TEST(ExportTest, ScalesBoundingBoxGradientsWithinMatrixLimits) {
  const SkColor4f colors[] = {SkColors::kRed, SkColors::kGreen,
                              SkColors::kBlue};
  const SkPoint points[] = {{0, 0}, {1, 1}};
  const auto path = SkPath::Circle(48, 48, 44);
  for (const auto& local :
       {SkMatrix::MakeAll(512, 0, -200, 0, 384, -150, 0, 0, 1),
        SkMatrix::MakeAll(0, -300, 200, 200, 0, -50, 0, 0, 1),
        SkMatrix::Scale(1.f / 512, 1.f / 512)}) {
    const float unit = local.getScaleX() == 1.f / 512 ? 512 * 96 : 1;
    const SkPoint ends[] = {points[0] * unit, points[1] * unit};
    for (bool radial : {false, true}) {
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setShader(radial ? cc::PaintShader::MakeRadialGradient(
                                   ends[1] * 0.5f, unit / 2, colors, nullptr, 3,
                                   SkTileMode::kClamp, {}, 0, &local)
                             : cc::PaintShader::MakeLinearGradient(
                                   ends, colors, nullptr, 3, SkTileMode::kClamp,
                                   {}, 0, &local));
      const auto json = Encode([&](cc::DisplayItemList& display) {
        display.push<cc::DrawPathOp>(path, flags);
      });
      auto page = Replay(json);
      ASSERT_TRUE(page.has_value()) << json;
      SkBitmap reference;
      reference.allocN32Pixels(96, 96);
      SkCanvas canvas(reference);
      canvas.clear(SK_ColorWHITE);
      canvas.drawPath(path, flags.ToSkPaint());
      for (int y = 0; y < 96; ++y) {
        for (int x = 0; x < 96; ++x) {
          const auto actual = page->bitmap.getColor4f(x, y);
          const auto expected = reference.getColor4f(x, y);
          for (int channel = 0; channel < 4; ++channel) {
            ASSERT_NEAR(actual[channel], expected[channel], 1.01f / 255)
                << x << "," << y << " radial=" << radial;
          }
        }
      }
    }
  }
  const auto flat = SkMatrix::Scale(512, 1);
  EXPECT_EQ(
      Encode([&](cc::DisplayItemList& display) {
        cc::PaintFlags flags;
        flags.setShader(cc::PaintShader::MakeLinearGradient(
            points, colors, nullptr, 3, SkTileMode::kClamp, {}, 0, &flat));
        display.push<cc::DrawPathOp>(path, flags);
      }),
      R"({"error":"unsupported"})");
}

TEST(ExportTest, TextShadowsDrawBeneathGlyphs) {
  base::TestDiscardableMemoryAllocator allocator;
  base::DiscardableMemoryAllocator::SetInstance(&allocator);
  SkCustomTypefaceBuilder builder;
  builder.setGlyph(0, 1, SkPath());
  builder.setGlyph(1, 1, SkPath::Rect(SkRect::MakeLTRB(0, -1, 0.8f, 0)));
  SkPictureRecorder recorder;
  recorder.beginRecording(1, 1)->drawColor(SK_ColorGREEN);
  builder.setGlyph(2, 1, recorder.finishRecordingAsDrawable(),
                   SkRect::MakeLTRB(0, -1, 0.8f, 0));
  const SkFont font(builder.detach(), 20);
  SkGlyphID glyphs[] = {1, 0, 1};
  const SkScalar x[] = {0, 20, 40};
  auto blob = SkTextBlob::MakeFromPosTextH(glyphs, sizeof(glyphs), x, 0, font,
                                           SkTextEncoding::kGlyphID);
  auto encode = [&](float sigma, SkColor4f shadow) {
    cc::DrawLooperBuilder looper;
    looper.AddUnmodifiedContent();
    looper.AddShadow({10, 30}, sigma, shadow, 0);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SK_ColorBLUE);
    flags.setLooper(looper.Detach());
    return Encode([&](cc::DisplayItemList& display) {
      display.push<cc::DrawTextBlobOp>(blob, 10.f, 40.f, flags);
    });
  };

  const auto sharp = encode(0, SkColors::kRed);
  EXPECT_EQ(sharp.find(R"("shadow")"), std::string::npos) << sharp;
  auto page = Replay(sharp);
  ASSERT_TRUE(page.has_value()) << sharp;
  EXPECT_EQ(page->bitmap.getColor(15, 30), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(55, 30), SK_ColorBLUE);
  EXPECT_EQ(page->bitmap.getColor(35, 30), SK_ColorWHITE);
  EXPECT_EQ(page->bitmap.getColor(25, 60), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(65, 60), SK_ColorRED);
  EXPECT_EQ(page->bitmap.getColor(45, 60), SK_ColorWHITE);

  const auto soft = encode(2, {1, 0, 0, 0.5f});
  page = Replay(soft);
  ASSERT_TRUE(page.has_value()) << soft;
  SkBitmap reference;
  reference.allocN32Pixels(96, 96);
  SkCanvas canvas(reference);
  canvas.clear(SK_ColorWHITE);
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(0x80FF0000);
  paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 2));
  SkPathBuilder outline;
  outline.addRect(SkRect::MakeLTRB(20, 50, 36, 70));
  outline.addRect(SkRect::MakeLTRB(60, 50, 76, 70));
  canvas.drawPath(outline.detach(), paint);
  paint.setMaskFilter(nullptr);
  paint.setColor(SK_ColorBLUE);
  canvas.drawRect(SkRect::MakeLTRB(10, 20, 26, 40), paint);
  canvas.drawRect(SkRect::MakeLTRB(50, 20, 66, 40), paint);
  ExpectEqualPixels(page->bitmap, reference);

  glyphs[2] = 2;
  blob = SkTextBlob::MakeFromPosTextH(glyphs, sizeof(glyphs), x, 0, font,
                                      SkTextEncoding::kGlyphID);
  for (float sigma : {0.f, 2.f}) {
    const auto mixed = encode(sigma, {1, 0, 0, 0.5f});
    page = Replay(mixed);
    ASSERT_TRUE(page.has_value()) << mixed;
    EXPECT_TRUE(page->missing_content);
    EXPECT_EQ(page->bitmap.getColor(15, 30), SK_ColorBLUE);
    EXPECT_EQ(page->bitmap.getColor(65, 60), SK_ColorGRAY);
  }

  EXPECT_EQ(encode(kMaxShadowSigma + 1, SkColors::kRed),
            R"({"error":"unsupported"})");
  base::DiscardableMemoryAllocator::SetInstance(nullptr);
}

TEST(ExportTest, StrokesGradientsAsFilledOutlines) {
  const SkPoint points[] = {{0, 0}, {96, 0}};
  const SkColor4f colors[] = {SkColors::kRed, SkColors::kBlue};
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setShader(cc::PaintShader::MakeLinearGradient(points, colors, nullptr,
                                                      2, SkTileMode::kClamp));
  const auto oval = SkRect::MakeLTRB(16, 16, 80, 80);
  auto encode = [&](bool path) {
    return Encode([&](cc::DisplayItemList& display) {
      if (path) {
        display.push<cc::DrawPathOp>(SkPath::Oval(oval), flags);
      } else {
        display.push<cc::DrawOvalOp>(oval, flags);
      }
    });
  };
  EXPECT_EQ(encode(true), R"({"error":"unsupported"})");
  flags.setStrokeWidth(12);
  for (bool path : {false, true}) {
    const auto json = encode(path);
    auto page = Replay(json);
    ASSERT_TRUE(page.has_value()) << json;
    SkBitmap reference;
    reference.allocN32Pixels(96, 96);
    SkCanvas canvas(reference);
    canvas.clear(SK_ColorWHITE);
    auto paint = flags.ToSkPaint();
    paint.setStyle(SkPaint::kFill_Style);
    SkPath outline;
    ASSERT_TRUE(flags.getFillPath(SkPath::Oval(oval), &outline));
    canvas.drawPath(outline, paint);
    ExpectEqualPixels(page->bitmap, reference);
    EXPECT_EQ(page->bitmap.getColor(48, 48), SK_ColorWHITE);
    EXPECT_NE(page->bitmap.getColor(16, 48), SK_ColorWHITE);
  }
}

}  // namespace
}  // namespace gallium
