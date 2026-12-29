// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/snapshot.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ref.h"
#include "base/process/memory.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "crypto/hash.h"
#include "gallium/protocol/session.h"
#include "third_party/skia/include/core/SkBlurTypes.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColorFilter.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkMaskFilter.h"
#include "third_party/skia/include/core/SkMatrix.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/effects/SkGradient.h"
#include "third_party/skia/include/effects/SkLumaColorFilter.h"
#include "third_party/skia/include/utils/SkNoDrawCanvas.h"
#include "third_party/zlib/zlib.h"

namespace gallium {
namespace {

constexpr size_t kMaxLayers = 129;
constexpr size_t kMaxAssets = 4096;
constexpr int kMaxSaveDepth = 64;
constexpr int kMaxImageDimension = 1024;
constexpr float kMaxCoordinate = 262144;
constexpr size_t kMaxLayerDepth = 8;

bool Coordinates(const base::ListValue& op,
                 base::span<float> values,
                 size_t offset = 1) {
  if (op.size() < values.size() + offset) {
    return false;
  }
  for (size_t index = 0; index < values.size(); ++index) {
    auto number = op[index + offset].GetIfDouble();
    if (!number || !std::isfinite(*number) ||
        std::abs(*number) > kMaxCoordinate) {
      return false;
    }
    values[index] = static_cast<float>(*number);
  }
  return true;
}

bool Geometry(const base::ListValue& geometry, std::array<float, 13>& values) {
  if (geometry.size() != values.size() || !Coordinates(geometry, values, 0)) {
    return false;
  }
  for (size_t index : {2, 3, 10, 11, 12}) {
    if (geometry[index].GetDouble() < 0) {
      return false;
    }
  }
  return geometry[12].GetDouble() <= 1;
}

bool Color(const base::Value& value, SkPaint& paint) {
  const auto* text = value.GetIfString();
  unsigned color;
  if (!text || text->size() != 8 ||
      !base::ContainsOnlyChars(*text, "0123456789abcdefABCDEF") ||
      !base::HexStringToUInt(*text, &color)) {
    return false;
  }
  paint.setColor(color);
  paint.setAntiAlias(true);
  return true;
}

struct Asset {
  SkPath path;
  sk_sp<SkImage> image;
  SkISize dimensions = SkISize::MakeEmpty();
  bool deferred = false;
  std::shared_ptr<Delivery> delivery;
  std::string pending;
  size_t cost = 0;
};
using Assets = std::map<std::string, Asset>;

bool DecodePath(const base::ListValue& verbs, bool even_odd, Asset& asset) {
  SkPathBuilder path;
  if (even_odd) {
    path.setFillType(SkPathFillType::kEvenOdd);
  }
  bool open = false;
  for (const auto& item : verbs) {
    const auto* verb = item.GetIfList();
    std::array<float, 6> points;
    if (!verb || verb->empty() || verb->size() > 7 ||
        !Coordinates(*verb, base::span(points).first(verb->size() - 1))) {
      return false;
    }
    const auto& name = verb->front();
    if (name == "M" && verb->size() == 3) {
      path.moveTo(points[0], points[1]);
      open = true;
    } else if (!open) {
      return false;
    } else if (name == "L" && verb->size() == 3) {
      path.lineTo(points[0], points[1]);
    } else if (name == "Q" && verb->size() == 5) {
      path.quadTo(points[0], points[1], points[2], points[3]);
    } else if (name == "K" && verb->size() == 6 && points[4] > 0 &&
               (*verb)[5].GetDouble() <= 128) {
      path.conicTo(points[0], points[1], points[2], points[3], points[4]);
    } else if (name == "C" && verb->size() == 7) {
      path.cubicTo(points[0], points[1], points[2], points[3], points[4],
                   points[5]);
    } else if (name == "Z" && verb->size() == 1) {
      path.close();
      open = false;
    } else {
      return false;
    }
  }
  asset.path = path.detach();
  asset.cost = verbs.size();
  return true;
}

bool DecodeAsset(const base::ListValue& data,
                 bool image,
                 size_t remaining,
                 Asset& asset,
                 bool capture = false) {
  if (!image) {
    bool even_odd = data.size() == 3 && data[2].GetIfBool().value_or(false);
    if ((data.size() != 2 && !even_odd) || data[0] != "path") {
      return false;
    }
    const auto* verbs = data[1].GetIfList();
    return verbs && !verbs->empty() && verbs->size() <= remaining &&
           DecodePath(*verbs, even_odd, asset);
  }
  if (!capture && !data.empty() && data[0] == "pending") {
    auto offer = PendingImage::Parse(data);
    if (!offer) {
      return false;
    }
    asset.dimensions = SkISize::Make(offer->width, offer->height);
    asset.cost = offer->width * offer->height * 4;
    asset.deferred = true;
    asset.delivery = std::make_shared<Delivery>(std::move(offer->id));
    return true;
  }
  const bool body = capture && data.size() == 4 && data[0] == "static";
  const bool compressed = data.size() == 4 && data[0] == "video-zlib";
  if (!body && !compressed && (data.size() != 4 || data[0] != "image")) {
    return false;
  }
  int width = data[1].GetIfInt().value_or(0);
  int height = data[2].GetIfInt().value_or(0);
  if (width <= 0 || width > kMaxImageDimension || height <= 0 ||
      height > kMaxImageDimension) {
    return false;
  }
  size_t bytes = width * height * 4;
  asset.dimensions = SkISize::Make(width, height);
  asset.cost = bytes;
  const auto* encoded = data[3].GetIfString();
  const size_t encoded_limit = (bytes + 2) / 3 * 4;
  if (bytes > (body ? kMaxImageBytes : remaining) || !encoded ||
      encoded->size() > encoded_limit ||
      (!compressed && encoded->size() != encoded_limit)) {
    return false;
  }
  auto rgba = base::Base64Decode(*encoded);
  if (compressed && rgba) {
    if (rgba->empty() || rgba->size() >= bytes || bytes > 1024 * 1024 ||
        width > 1024 || height > 1024) {
      return false;
    }
    std::vector<uint8_t> pixels(bytes);
    uLongf size = bytes;
    uLong input = rgba->size();
    if (uncompress2(pixels.data(), &size, rgba->data(), &input) != Z_OK ||
        input != rgba->size() || size != bytes) {
      return false;
    }
    rgba = std::move(pixels);
  }
  if (!rgba || rgba->size() != bytes) {
    return false;
  }
  if (capture) {
    asset.deferred = body;
    return true;
  }
  auto info = SkImageInfo::Make(width, height, kRGBA_8888_SkColorType,
                                kUnpremul_SkAlphaType);
  asset.image = SkImages::RasterFromPixmapCopy(
      SkPixmap(info, rgba->data(), info.minRowBytes()));
  return !!asset.image;
}

// Only referenced assets move into the next cache. Charge each draw, even
// for cache hits, so repeated references cannot amplify the work budget.
struct Replay {
  const raw_ref<Assets> previous;
  const raw_ref<const base::DictValue> incoming;
  Assets used;
  bool capture = false;
  bool composed = false;
  size_t static_bodies = 0;
  size_t outer_clip = 0;
  size_t introduced = 0;
  size_t ops = kMaxPaintOps;
  bool protected_images = false;
  bool missing_content = false;
  bool pending_images = false;
  size_t unique_verbs = 32768;
  size_t verbs = 131072;
  size_t image_bytes = kMaxImageBytes;
  size_t static_bytes = kStaticDrawBytes;
  size_t offscreen_pixels = 32 * 1024 * 1024;
  std::vector<int> layer_depths = {};
  int mask_depth = 0;
  int dst_in_depth = 0;

  bool ChargeClip(SkCanvas& canvas) {
    const auto clip = canvas.getDeviceClipBounds();
    size_t pixels =
        std::max(outer_clip, static_cast<size_t>(clip.width()) * clip.height());
    if (pixels > offscreen_pixels) {
      return false;
    }
    offscreen_pixels -= pixels;
    return true;
  }

  bool SaveLayer(SkCanvas& canvas, const SkPaint& paint) {
    if (layer_depths.size() >= kMaxLayerDepth || !ChargeClip(canvas)) {
      return false;
    }
    canvas.saveLayer(nullptr, &paint);
    layer_depths.push_back(canvas.getSaveCount());
    if (!dst_in_depth && paint.asBlendMode() == SkBlendMode::kDstIn) {
      dst_in_depth = canvas.getSaveCount();
    }
    if (!mask_depth && (paint.getColorFilter() ||
                        paint.asBlendMode() != SkBlendMode::kSrcOver)) {
      mask_depth = canvas.getSaveCount();
    }
    return true;
  }

  const Asset* Resolve(const base::Value& value, bool image) {
    const auto* id = value.GetIfString();
    if (!id || id->size() != 64) {
      return nullptr;
    }
    auto [entry, first] = used.try_emplace(*id);
    Asset& asset = entry->second;
    if (first) {
      auto cached = previous->extract(*id);
      if (cached) {
        asset = std::move(cached.mapped());
      } else {
        const auto* data = incoming->FindList(*id);
        size_t limit = image ? image_bytes : std::min(verbs, unique_verbs);
        if (!data || !DecodeAsset(*data, image, limit, asset, capture)) {
          return nullptr;
        }
        if (capture && asset.deferred) {
          static_bodies += (*data)[3].GetString().size();
        }
        if ((*data)[0] != "pending") {
          auto json = base::WriteJson(*data);
          if (!json ||
              base::HexEncodeLower(crypto::hash::Sha256(*json)) != *id) {
            return nullptr;
          }
        } else if (id->find_first_not_of("0123456789abcdef") !=
                   std::string::npos) {
          return nullptr;
        }
        ++introduced;
      }
    }
    size_t& remaining =
        asset.deferred ? static_bytes : (image ? image_bytes : verbs);
    if (used.size() > kMaxAssets || asset.dimensions.isEmpty() == image ||
        asset.cost > remaining) {
      return nullptr;
    }
    if (first && !image) {
      if (asset.cost > unique_verbs) {
        return nullptr;
      }
      unique_verbs -= asset.cost;
    }
    remaining -= asset.cost;
    return &asset;
  }
};

bool Transform(SkCanvas& canvas, base::span<const float, 6> matrix) {
  auto total = canvas.getTotalMatrix();
  total.preConcat(SkMatrix::MakeAll(matrix[0], matrix[2], matrix[4], matrix[1],
                                    matrix[3], matrix[5], 0, 0, 1));
  // Bound composed transforms too: individually small scales can overflow.
  for (int index = 0; index < 6; ++index) {
    float limit = index == 2 || index == 5 ? kMaxCoordinate : 128;
    if (!std::isfinite(total[index]) || std::abs(total[index]) > limit) {
      return false;
    }
  }
  canvas.setMatrix(total);
  return true;
}

bool Blend(const base::Value& value, SkPaint& paint, bool layer = false) {
  int mode = value.GetIfInt().value_or(-1);
  if (layer && mode == static_cast<int>(SkBlendMode::kMultiply)) {
    paint.setBlendMode(SkBlendMode::kMultiply);
    return true;
  }
  if (mode != 3 && mode != 6) {
    return false;
  }
  paint.setBlendMode(mode == 3 ? SkBlendMode::kSrcOver : SkBlendMode::kDstIn);
  return true;
}

bool ShapePaint(const base::ListValue& op, SkPaint& paint) {
  int style = op[3].GetIfInt().value_or(-1);
  double width = op[4].GetIfDouble().value_or(-1);
  int cap = op[5].GetIfInt().value_or(-1);
  int join = op[6].GetIfInt().value_or(-1);
  double miter = op[7].GetIfDouble().value_or(-1);
  if (style < 0 || style > 1 || !(width >= 0 && width <= 128) || cap < 0 ||
      cap > 2 || join < 0 || join > 2 || !(miter >= 0 && miter <= 128) ||
      !Color(op[2], paint) || !Blend(op[8], paint) || !op[9].is_bool()) {
    return false;
  }
  paint.setAntiAlias(op[9].GetBool());
  paint.setStyle(static_cast<SkPaint::Style>(style));
  paint.setStrokeWidth(width);
  paint.setStrokeCap(static_cast<SkPaint::Cap>(cap));
  paint.setStrokeJoin(static_cast<SkPaint::Join>(join));
  paint.setStrokeMiter(miter);
  return true;
}

bool Gradient(const base::ListValue& op, SkPaint& paint) {
  const bool sweep = op[0] == "sweep";
  const bool path = op[0] == "linearPath" || op[0] == "radialPath";
  const bool radial =
      op[0] == "radial" || op[0] == "radialOval" || op[0] == "radialPath";
  const size_t start = path ? 2 : 5;
  const size_t options = start + (radial ? 3 : 4);
  if (op.size() != options + 7) {
    return false;
  }
  const auto& tile = op[options];
  const auto& premul = op[options + 1];
  const auto* stops = op[options + 2].GetIfList();
  const double alpha = op[options + 3].GetIfDouble().value_or(-1);
  const auto& aa = op[options + 4];
  const auto& dither = op[options + 5];
  if (!tile.is_int() || tile.GetInt() < 0 || tile.GetInt() > (sweep ? 2 : 3) ||
      !premul.is_bool() || !aa.is_bool() || !dither.is_bool() ||
      !(alpha >= 0 && alpha <= 1) || (sweep && alpha != 1) || !stops ||
      stops->size() < 2 || stops->size() > 32) {
    return false;
  }
  std::vector<SkColor4f> colors;
  std::vector<float> positions;
  double previous = 0;
  for (const auto& entry : *stops) {
    const auto* stop = entry.GetIfList();
    if (!stop || (stop->size() != 4 && stop->size() != 5)) {
      return false;
    }
    if (stop->size() == 5) {
      double offset = stop->front().GetIfDouble().value_or(-1);
      if (!(offset >= previous && offset <= 1)) {
        return false;
      }
      previous = offset;
      positions.push_back(offset);
    }
    if (sweep && stop->back().GetIfDouble() != 1) {
      return false;
    }
    std::array<float, 4> rgba;
    for (size_t index = 0; index < rgba.size(); ++index) {
      double component =
          (*stop)[stop->size() - 4 + index].GetIfDouble().value_or(-1);
      if (!(component >= 0 && component <= 1)) {
        return false;
      }
      rgba[index] = component;
    }
    colors.push_back({rgba[0], rgba[1], rgba[2], rgba[3]});
  }
  if (!positions.empty() && positions.size() != colors.size()) {
    return false;
  }
  SkGradient::Interpolation interpolation;
  if (premul.GetBool()) {
    interpolation.fInPremul = SkGradient::Interpolation::InPremul::kYes;
  }
  SkGradient gradient(
      {colors, positions, static_cast<SkTileMode>(tile.GetInt())},
      interpolation);
  paint.setAlphaf(alpha);
  paint.setAntiAlias(aa.GetBool());
  paint.setDither(dither.GetBool());
  std::array<float, 6> affine;
  const auto* local = op.back().GetIfList();
  if (!local || local->size() != affine.size() ||
      !Coordinates(*local, affine, 0) || !ValidGradientMatrix(affine)) {
    return false;
  }
  SkMatrix matrix;
  matrix.setAffine(affine.data());
  if (sweep) {
    std::array<float, 4> params;
    if (!Coordinates(op, params, 5) ||
        !ValidSweepAngles(op[7].GetDouble(), op[8].GetDouble())) {
      return false;
    }
    paint.setShader(SkShaders::SweepGradient({params[0], params[1]}, params[2],
                                             params[3], gradient, &matrix));
  } else if (radial) {
    std::array<float, 3> circle;
    if (!Coordinates(op, circle, start) ||
        !ValidRadialGradient(circle[0], circle[1], circle[2])) {
      return false;
    }
    paint.setShader(SkShaders::RadialGradient({circle[0], circle[1]}, circle[2],
                                              gradient, &matrix));
  } else {
    std::array<float, 4> points;
    if (!Coordinates(op, points, start)) {
      return false;
    }
    const SkPoint endpoints[] = {{points[0], points[1]},
                                 {points[2], points[3]}};
    paint.setShader(SkShaders::LinearGradient(endpoints, gradient, &matrix));
  }
  return paint.getShader() != nullptr;
}

bool Draw(SkCanvas& canvas,
          const base::ListValue& op,
          int floor,
          Replay& replay) {
  const auto& name = op.front();
  if (name == "save" && op.size() == 1 &&
      canvas.getSaveCount() - floor < kMaxSaveDepth) {
    canvas.save();
    return true;
  }
  if (name == "restore" && op.size() == 1 && canvas.getSaveCount() > floor) {
    if (!replay.layer_depths.empty() &&
        replay.layer_depths.back() == canvas.getSaveCount()) {
      if (replay.dst_in_depth == canvas.getSaveCount()) {
        replay.dst_in_depth = 0;
      }
      if (replay.mask_depth == canvas.getSaveCount()) {
        replay.mask_depth = 0;
      }
      replay.layer_depths.pop_back();
    }
    canvas.restore();
    return true;
  }
  if (name == "matrix" && op.size() == 7) {
    std::array<float, 6> matrix;
    return Coordinates(op, matrix) && Transform(canvas, matrix);
  }
  SkPaint paint;
  if (name == "invert" && op.size() == 1 &&
      canvas.getSaveCount() - floor < kMaxSaveDepth) {
    paint.setColorFilter(SkColorFilters::Matrix(kInvertRGB.data()));
    return replay.SaveLayer(canvas, paint);
  }
  if (name == "luma" && op.size() == 1 && replay.dst_in_depth &&
      canvas.getSaveCount() - floor < kMaxSaveDepth) {
    paint.setColorFilter(SkLumaColorFilter::Make());
    return paint.getColorFilter() && replay.SaveLayer(canvas, paint);
  }
  if (name == "layer" && op.size() == 3) {
    double alpha = op[1].GetIfDouble().value_or(-1);
    if (!(alpha >= 0 && alpha <= 1) || !Blend(op[2], paint, /*layer=*/true) ||
        canvas.getSaveCount() - floor >= kMaxSaveDepth) {
      return false;
    }
    paint.setAlphaf(alpha);
    return replay.SaveLayer(canvas, paint);
  }
  if (name == "clipPath" && op.size() == 4 && op[2].is_bool() &&
      op[3].is_bool()) {
    const auto* asset = replay.Resolve(op[1], false);
    if (!asset) {
      return false;
    }
    canvas.clipPath(
        asset->path,
        op[2].GetBool() ? SkClipOp::kDifference : SkClipOp::kIntersect,
        op[3].GetBool());
    return true;
  }
  if (name == "shadow" && op.size() == 4 && Color(op[2], paint)) {
    double sigma = op[3].GetIfDouble().value_or(-1);
    const auto* asset = replay.Resolve(op[1], false);
    if (!asset || !(sigma >= 0 && sigma <= kMaxShadowSigma) ||
        !replay.ChargeClip(canvas)) {
      return false;
    }
    if (sigma > 0) {
      paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
      if (!paint.getMaskFilter()) {
        return false;
      }
    }
    canvas.drawPath(asset->path, paint);
    return true;
  }
  if ((name == "linearPath" || name == "radialPath") && !replay.mask_depth &&
      Gradient(op, paint)) {
    const auto* asset = replay.Resolve(op[1], false);
    if (!asset) {
      return false;
    }
    canvas.drawPath(asset->path, paint);
    return true;
  }
  if (name == "shape" && op.size() == 10 && ShapePaint(op, paint)) {
    const auto* asset = replay.Resolve(op[1], false);
    if (!asset) {
      return false;
    }
    canvas.drawPath(asset->path, paint);
    return true;
  }
  if (name == "path" && op.size() == 5) {
    std::array<float, 2> origin;
    const auto* asset = replay.Resolve(op[4], false);
    if (!asset || !Coordinates(op, origin) || !Color(op[3], paint)) {
      return false;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(origin[0], origin[1]);
    canvas.drawPath(asset->path, paint);
    return true;
  }
  std::array<float, 4> bounds;
  if (!Coordinates(op, bounds) || bounds[2] < 0 || bounds[3] < 0) {
    return false;
  }
  auto rect = SkRect::MakeXYWH(bounds[0], bounds[1], bounds[2], bounds[3]);
  if (name == "clip" && op.size() == 6 && op[5].is_bool()) {
    canvas.clipRect(rect, op[5].GetBool());
    return true;
  }
  const bool oval = name == "linearOval" || name == "radialOval";
  if (oval || name == "linear" || name == "radial" || name == "sweep") {
    if ((oval && replay.mask_depth) ||
        (name == "sweep" && (rect.isEmpty() || !replay.layer_depths.empty())) ||
        !Gradient(op, paint)) {
      return false;
    }
    if (oval) {
      canvas.drawOval(rect, paint);
    } else {
      canvas.drawRect(rect, paint);
    }
    return true;
  }
  if (name == "rect" && op.size() == 7 && Color(op[5], paint) &&
      op[6].is_bool()) {
    paint.setAntiAlias(op[6].GetBool());
    canvas.drawRect(rect, paint);
    return true;
  }
  if ((name == "protected-image" || name == "budget-image" ||
       name == "missing-glyph" || name == "missing-frame") &&
      op.size() == 5 && !rect.isEmpty()) {
    if (replay.mask_depth ||
        (name == "missing-frame" && replay.capture && !replay.composed) ||
        (name != "protected-image" && name != "missing-frame" &&
         !replay.layer_depths.empty() && replay.layer_depths.back() > floor)) {
      return false;
    }
    replay.protected_images |= name == "protected-image";
    replay.missing_content |= name != "protected-image";
    paint.setColor(name == "missing-glyph" ? SK_ColorGRAY : SK_ColorLTGRAY);
    canvas.drawRect(rect, paint);
    return true;
  }
  if (name != "image" || (op.size() != 6 && op.size() != 14) ||
      rect.isEmpty()) {
    return false;
  }
  const auto* asset = replay.Resolve(op[5], true);
  if (!asset) {
    return false;
  }
  auto src = SkRect::Make(asset->dimensions);
  auto filter = SkFilterMode::kLinear;
  auto mipmap = SkMipmapMode::kNone;
  auto constraint = SkCanvas::kStrict_SrcRectConstraint;
  if (op.size() == 14) {
    std::array<float, 4> crop;
    double alpha = op[10].GetIfDouble().value_or(-1);
    int mode = op[11].GetIfInt().value_or(-1);
    if (!Coordinates(op, crop, 6) || !(alpha >= 0 && alpha <= 1) || mode < 0 ||
        mode > 3 || !op[12].is_bool() || !op[13].is_bool()) {
      return false;
    }
    auto subset = SkRect::MakeLTRB(crop[0], crop[1], crop[2], crop[3]);
    if (!src.contains(subset)) {
      return false;
    }
    filter = mode == 0 ? SkFilterMode::kNearest : SkFilterMode::kLinear;
    if (mode >= 2) {
      mipmap = mode == 2 ? SkMipmapMode::kNearest : SkMipmapMode::kLinear;
    }
    // Like cc, allow mipmaps for a full image. Strict crops disable them.
    if (!op[12].GetBool() || subset == src) {
      constraint = SkCanvas::kFast_SrcRectConstraint;
    }
    src = subset;
    paint.setAlphaf(alpha);
    paint.setAntiAlias(op[13].GetBool());
  }
  if (asset->deferred && (replay.mask_depth || op.size() != 14)) {
    return false;
  }
  if (replay.capture) {
    return true;
  }
  if (!asset->image) {
    replay.pending_images = true;
    paint.setColor(SkColorSetA(SK_ColorLTGRAY, paint.getAlpha()));
    canvas.drawRect(rect, paint);
    return true;
  }
  canvas.drawImageRect(asset->image, src, rect,
                       SkSamplingOptions(filter, mipmap), &paint, constraint);
  return true;
}

struct Layer {
  std::array<float, 13> geometry;
  bool exact = false;
  base::ListValue ops;

  static bool Paint(SkCanvas& canvas,
                    Replay& replay,
                    const std::array<float, 13>& geometry,
                    const base::ListValue& paint_ops) {
    SkAutoCanvasRestore restore(&canvas, true);
    const auto& [x, y, w, h, a, b, c, d, e, f, width, height, opacity] =
        geometry;
    if (w < 0 || h < 0 || width < 0 || height < 0 || opacity < 0 ||
        opacity > 1 || paint_ops.size() > replay.ops) {
      return false;
    }
    replay.ops -= paint_ops.size();
    canvas.clipRect(SkRect::MakeXYWH(x, y, w, h), true);
    if (!Transform(canvas, std::array{a, b, c, d, e, f})) {
      return false;
    }
    canvas.clipRect(SkRect::MakeWH(width, height), true);
    replay.layer_depths.clear();
    if (opacity < 1) {
      SkPaint paint;
      paint.setAlphaf(opacity);
      if (!replay.SaveLayer(canvas, paint)) {
        return false;
      }
    }
    // A missing element replaces one entire root layer, never a nested draw.
    if (paint_ops.size() == 1 && paint_ops[0].is_list() &&
        paint_ops[0].GetList().size() == 1 &&
        paint_ops[0].GetList()[0] == "missing-media") {
      if (width <= 0 || height <= 0 || a * d == b * c) {
        return false;
      }
      replay.missing_content = true;
      canvas.drawColor(SK_ColorLTGRAY);
      return true;
    }
    int floor = canvas.getSaveCount();
    for (const auto& item : paint_ops) {
      const auto* op = item.GetIfList();
      if (!op || op->empty() || !Draw(canvas, *op, floor, replay)) {
        return false;
      }
    }
    return canvas.getSaveCount() == floor;
  }
};

}  // namespace

bool ValidatePaint(const base::DictValue& state, size_t bytes, bool composed) {
  const auto* assets = state.FindDict("assets");
  const auto* layers = state.FindDict("layers");
  const auto* order = state.FindList("order");
  const int width = state.FindInt("width").value_or(0);
  const int height = state.FindInt("height").value_or(0);
  if (state.size() != 5 || width <= 0 || width > kMaxViewportDimension ||
      height <= 0 || height > kMaxViewportDimension || bytes > kCaptureLimit ||
      !assets || assets->size() > kMaxAssets || !order || order->empty() ||
      !layers || layers->size() > kMaxLayers ||
      layers->EstimateMemoryUsage() > kDecodedPaintBytes ||
      order->size() != layers->size()) {
    return false;
  }
  SkNoDrawCanvas canvas(width, height);
  Assets empty;
  Replay replay{
      raw_ref(empty), raw_ref(*assets), {}, /*capture=*/true, composed};
  std::set<int> seen;
  for (const auto& item : *order) {
    const int id = item.GetIfInt().value_or(0);
    const auto* layer = layers->FindDict(base::NumberToString(id));
    if (id <= 0 || !seen.insert(id).second || !layer || layer->size() != 3 ||
        layer->FindInt("id") != id) {
      return false;
    }
    const auto* geometry = layer->FindList("geometry");
    const auto* ops = layer->FindList("ops");
    std::array<float, 13> values;
    if (!geometry || !ops || !Geometry(*geometry, values)) {
      return false;
    }
    if (composed) {
      // Keep charging the enclosing clip for every group in a flattened tree.
      replay.outer_clip =
          std::min(width, (*geometry)[2].GetIfInt().value_or(width)) *
          std::min(height, (*geometry)[3].GetIfInt().value_or(height));
    }
    if (!Layer::Paint(canvas, replay, values, *ops)) {
      return false;
    }
  }
  return replay.introduced == assets->size() &&
         bytes <= kMaxSnapshotBytes - 64 + replay.static_bodies;
}

namespace {

// Charge the pixel ref, not the cache entry: Views or a submitted subset may
// still own the old strip during replacement, even across a reconnect.
std::atomic<int> live_strips{0};

bool AllocateStrip(int width, int height, SkBitmap& strip) {
  if (++live_strips > 2) {
    --live_strips;
    return false;
  }
  const auto info = SkImageInfo::MakeN32Premul(width, height);
  void* pixels = nullptr;
  if (!base::UncheckedMalloc(info.computeMinByteSize(), &pixels)) {
    --live_strips;
    return false;
  }
  return strip.installPixels(
      info, pixels, info.minRowBytes(),
      [](void* data, void*) {
        base::UncheckedFree(data);
        --live_strips;
      },
      nullptr);
}

// A different integer origin can still change float rounding at a hard edge
// (e.g. 600 + 0.49998f). Keep translations and rect/clip edges on a grid
// exactly representable even at three times the decoder's coordinate bound.
bool StableEdges(const base::ListValue& ops) {
  for (const auto& item : ops) {
    const auto& op = item.GetList();
    if (op[0] != "matrix" && op[0] != "rect" && op[0] != "clip") {
      continue;
    }
    const bool matrix = op[0] == "matrix";
    if (matrix && (op[1].GetDouble() != 1 || op[2].GetDouble() ||
                   op[3].GetDouble() || op[4].GetDouble() != 1)) {
      return false;
    }
    for (size_t index = matrix ? 5 : 1; index < (matrix ? 7u : 5u); ++index) {
      const double scaled = op[index].GetDouble() * 16;
      if (std::trunc(scaled) != scaled) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

std::optional<ImageNeed> ImageMisses::Take(int view) {
  ImageNeed need{view, generation, {}};
  while (!pending.empty() && need.ids.size() < kMaxDeliveryIds) {
    auto delivery = std::move(pending.front());
    pending.pop_front();
    if (!delivery->requested.exchange(true)) {
      need.ids.push_back(delivery->id);
    }
  }
  if (need.ids.empty()) {
    return std::nullopt;
  }
  return need;
}

struct RenderStream::State {
  int generation = 0;
  std::map<std::string, std::string> hashes;
  int video_layer = 0;
  int audio_player = -1;
  int width = 0;
  int height = 0;
  std::vector<int> order;
  std::map<int, Layer> layers;
  Assets assets;
  std::optional<ScrollGrant> scroll;
  SkBitmap strip;

  // ScrollLayer has proven that the last backdrop is uniform and opaque.
  // Only the mover's outer viewport clip and integer origin change.
  SkBitmap RasterStrip() {
    const auto& band = scroll->band;
    const auto& mover = layers.at(band.mover);
    SkBitmap bitmap;
    if (!StableEdges(mover.ops) ||
        !AllocateStrip(width, band.hi - band.lo, bitmap)) {
      return {};
    }
    const auto& backdrop = layers.at(order[order.size() - 2]);
    auto geometry = mover.geometry;
    geometry[3] = bitmap.height();
    geometry[9] = -band.lo;
    SkPaint paint;
    if (!Color(backdrop.ops.front().GetList()[5], paint)) {
      return {};
    }
    {
      SkCanvas canvas(bitmap);
      canvas.clear(paint.getColor());
      const base::DictValue empty;
      Replay replay{raw_ref(assets), raw_ref(empty), {}};
      bool ok = Layer::Paint(canvas, replay, geometry, mover.ops);
      // Resolve moves path assets; restore even on optional replay failure.
      assets.merge(replay.used);
      if (!ok) {
        return {};
      }
    }
    bitmap.setImmutable();
    return bitmap;
  }

  bool Update(base::ListValue* ids, base::ListValue& changes) {
    if (ids) {
      if (ids->size() > kMaxLayers) {
        return false;
      }
      std::set<int> live;
      order.clear();
      for (const auto& value : *ids) {
        int id = value.GetIfInt().value_or(0);
        if (id <= 0 || !live.insert(id).second) {
          return false;
        }
        order.push_back(id);
      }
      std::erase_if(
          layers, [&](const auto& item) { return !live.contains(item.first); });
    }
    if (changes.size() > order.size()) {
      return false;
    }
    std::set<int> changed;
    for (auto& value : changes) {
      auto* change = value.GetIfDict();
      int id = change ? change->FindInt("id").value_or(0) : 0;
      if (id <= 0 || !changed.insert(id).second ||
          !std::ranges::contains(order, id)) {
        return false;
      }
      auto* geometry = change->FindList("geometry");
      auto* ops = change->FindList("ops");
      auto [entry, added] = layers.try_emplace(id);
      Layer& layer = entry->second;
      auto suffix = change->FindInt("suffix");
      if ((!geometry && !ops) || (added && (!geometry || !ops)) ||
          change->size() != 1u + !!geometry + !!ops + !!suffix) {
        return false;
      }
      if (geometry && !Geometry(*geometry, layer.geometry)) {
        return false;
      }
      if (geometry) {
        layer.exact = ExactGeometry(*geometry, layer.geometry);
      }
      if (suffix) {
        const size_t count = static_cast<size_t>(*suffix);
        if (!ops || *suffix <= 0 || count > layer.ops.size() ||
            ops->size() + count > kMaxPaintOps) {
          return false;
        }
        // Raster charges and validates the entire reconstructed list.
        ops->reserve(ops->size() + count);
        for (auto& op : base::span(layer.ops).last(count)) {
          ops->Append(std::move(op));
        }
      }
      if (ops) {
        layer.ops = std::move(*ops);
      }
    }
    return layers.size() == order.size();
  }
};

RenderStream::RenderStream() = default;
RenderStream::~RenderStream() = default;

void RenderStream::Reset() {
  state_.reset();
  waiting_ = true;
}

PageResult RenderStream::Apply(std::string_view json) {
  auto root = json.size() <= kMaxSnapshotBytes
                  ? base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 8)
                  : std::nullopt;
  return ApplyParsed(
      root && !root->contains("view") ? std::move(*root) : base::DictValue(),
      json);
}

PageResult RenderStream::ApplyParsed(base::DictValue root,
                                     std::string_view json) {
  const size_t bytes = json.size();
  const bool view = root.Remove("view");
  constexpr auto invalid = base::unexpected(PageError::kInvalid);
  // Move out the baseline: any early failure discards partial changes.
  auto state = std::move(state_);
  int commit = root.FindInt("commit").value_or(0);
  if (commit <= last_commit_) {
    return invalid;
  }
  int baseline = state ? last_commit_ : 0;
  last_commit_ = commit;
  int width = root.FindInt("width").value_or(0);
  int height = root.FindInt("height").value_or(0);
  bool valid_size = width > 0 && width <= kMaxViewportDimension && height > 0 &&
                    height <= kMaxViewportDimension;
  if (const auto* error = root.FindString("error");
      error && (*error == "unsupported" || *error == "waiting") &&
      (root.size() == 2 || (root.size() == 4 && valid_size)) &&
      std::cmp_equal(std::ranges::count(json, ':'), root.size() + view)) {
    waiting_ = false;
    return base::unexpected(*error == "waiting" ? PageError::kWaiting
                                                : PageError::kUnsupported);
  }
  int base_id = root.FindInt("base").value_or(-1);
  auto* order = root.FindList("order");
  auto* layers = root.FindList("layers");
  const auto* assets = root.FindDict("assets");
  const int video = root.FindInt("video").value_or(0);
  const int player = root.FindInt("audioPlayer").value_or(-1);
  if ((root.contains("video") && (video <= 0 || video == INT_MAX)) ||
      (root.contains("audioPlayer") && (player < 0 || video))) {
    return invalid;
  }
  const auto* record = root.FindDict("scroll");
  auto grant = record ? ScrollGrant::Parse(*record, height) : std::nullopt;
  if (root.contains("scroll") && (!grant || video)) {
    return invalid;
  }
  if (base_id < 0 || base_id >= commit || (!base_id && !order) || !layers ||
      !assets || assets->size() > kMaxAssets || !valid_size ||
      root.size() != 6u + !!order + !!video + (player >= 0) + !!grant) {
    return invalid;
  }
  // Valid paint strings contain no colons. Count the original members before
  // accepting a dictionary in which JSONReader may have collapsed duplicates.
  size_t members =
      root.size() + view + assets->size() + (record ? record->size() : 0);
  for (const auto& layer : *layers) {
    if (!layer.is_dict()) {
      return invalid;
    }
    members += layer.GetDict().size();
  }
  if (!std::cmp_equal(std::ranges::count(json, ':'), members)) {
    return invalid;
  }
  if (!base_id) {
    state = std::make_unique<State>();
    state->generation = commit;
  } else if (base_id != baseline) {
    if (waiting_) {
      return base::unexpected(PageError::kWaiting);
    }
    Reset();
    return base::unexpected(PageError::kNeedReset);
  }
  if (grant && (grant->epoch < last_epoch_ ||
                (grant->epoch == last_epoch_ && !state->scroll))) {
    return invalid;
  }
  if (grant && state->scroll && grant->epoch == state->scroll->epoch) {
    auto prior = *state->scroll;
    prior.band.y = grant->band.y;
    if (grant->claim != prior.claim || grant->ack < prior.ack ||
        grant->window < prior.window || grant->band.max != prior.band.max ||
        grant->band.mover != prior.band.mover || state->width != width ||
        state->height != height ||
        (grant->window == prior.window &&
         (order || !assets->empty() || grant->band != prior.band ||
          std::ranges::any_of(
              *layers,
              [](const auto& change) {
                return !change.is_dict() || change.GetDict().contains("ops");
              })))) {
      return invalid;
    }
  }
  if (grant) {
    last_epoch_ = grant->epoch;
  }
  if (!grant || !state->scroll || grant->epoch != state->scroll->epoch ||
      grant->window != state->scroll->window) {
    state->strip.reset();
  }
  state->scroll = grant;
  state->video_layer = video;
  state->audio_player = player;
  if (!state->Update(order, *layers) ||
      (video && !state->layers.contains(video + 1))) {
    return invalid;
  }
  if (grant &&
      (state->order.size() < 2 || state->order.size() > 3 ||
       state->order.front() != 1 || state->order.back() != grant->band.mover)) {
    return invalid;
  }
  state->width = width;
  state->height = height;
  return Raster(std::move(state), *assets, bytes, layers->size(), base_id);
}

std::optional<PageResult> RenderStream::Images(const ImageChunks& images) {
  if (waiting_ || (!state_ && images.generation <= last_commit_) ||
      (state_ && images.generation < state_->generation)) {
    return std::nullopt;
  }
  auto state = std::move(state_);
  constexpr auto invalid = base::unexpected(PageError::kInvalid);
  if (!state || images.generation != state->generation ||
      images.commit != last_commit_ || images.chunks.empty() ||
      images.chunks.size() > kMaxDeliveryIds) {
    return invalid;
  }
  bool changed = false;
  size_t remaining = kImageChunkBytes;
  for (auto [token, value] : images.chunks) {
    auto found = state->hashes.find(token);
    const auto* part = value.GetIfString();
    if (found == state->hashes.end() || !part || part->empty() ||
        part->size() > remaining) {
      return invalid;
    }
    remaining -= part->size();
    const auto& id = found->second;
    auto& asset = state->assets.at(id);
    const size_t expected = (asset.cost + 2) / 3 * 4;
    const size_t total = asset.pending.size() + part->size();
    if (asset.image || !asset.delivery->requested || total > expected ||
        (total < expected && part->ends_with('='))) {
      return invalid;
    }
    asset.pending.append(*part);
    if (asset.pending.size() == expected) {
      auto data = base::ListValue()
                      .Append("static")
                      .Append(asset.dimensions.width())
                      .Append(asset.dimensions.height())
                      .Append(std::move(asset.pending));
      auto json = base::WriteJson(data);
      if (!json || base::HexEncodeLower(crypto::hash::Sha256(*json)) != id) {
        return invalid;
      }
      data[0] = base::Value("image");
      if (!DecodeAsset(data, true, asset.cost, asset)) {
        return invalid;
      }
      changed = true;
    }
  }
  if (!changed) {
    state_ = std::move(state);
    return std::nullopt;
  }
  return Raster(std::move(state), {}, kImageChunkBytes - remaining, 0,
                last_commit_);
}

PageResult RenderStream::Raster(std::unique_ptr<State> state,
                                const base::DictValue& assets,
                                size_t bytes,
                                size_t changes,
                                int base_id) {
  constexpr auto invalid = base::unexpected(PageError::kInvalid);
  SkBitmap bitmap;
  if (!bitmap.tryAllocN32Pixels(state->width, state->height)) {
    return invalid;
  }
  Replay replay{raw_ref(state->assets), raw_ref(assets), {}};
  {
    SkCanvas canvas(bitmap);
    canvas.clear(SK_ColorWHITE);
    size_t remaining = kDecodedPaintBytes;
    for (int id : state->order) {
      const auto& layer = state->layers.at(id);
      const size_t retained = layer.ops.EstimateMemoryUsage();
      if (retained > remaining) {
        return invalid;
      }
      remaining -= retained;
      if (!Layer::Paint(canvas, replay, layer.geometry, layer.ops) ||
          (state->scroll &&
           (!layer.exact ||
            !ScrollLayer(state->scroll->band, state->width, state->height, id,
                         layer.geometry, layer.ops)))) {
        return invalid;
      }
    }
  }
  if (replay.introduced != assets.size()) {
    return invalid;
  }
  auto previous = std::exchange(state->hashes, {});
  ImageMisses misses{state->generation, {}};
  for (const auto& [hash, asset] : replay.used) {
    if (!asset.delivery) {
      continue;
    }
    const auto& token = asset.delivery->id;
    auto old = previous.find(token);
    if ((old != previous.end() && old->second != hash) ||
        !state->hashes.emplace(token, hash).second) {
      return invalid;
    }
    if (old == previous.end()) {
      asset.delivery->introduced = last_commit_;
    }
    if (!asset.delivery->requested) {
      misses.pending.push_back(asset.delivery);
    }
  }
  // Newly introduced low hashes must not starve older unsent misses.
  if (misses.pending.size() > kMaxDeliveryIds) {
    std::ranges::sort(misses.pending, {}, &Delivery::introduced);
  }
  state->assets = std::move(replay.used);
  if (state->scroll && state->strip.isNull()) {
    state->strip = state->RasterStrip();
  }
  fprintf(stderr,
          "gallium raster commit=%d bytes=%zu base=%d changes=%zu layers=%zu "
          "new_assets=%zu cached=%zu\n",
          last_commit_, bytes, base_id, changes, state->layers.size(),
          assets.size(), state->assets.size());
  state_ = std::move(state);
  waiting_ = false;
  bitmap.setImmutable();
  return Page{last_commit_,
              std::move(bitmap),
              replay.protected_images,
              replay.missing_content,
              replay.pending_images,
              state_->video_layer,
              state_->audio_player,
              state_->scroll,
              state_->strip,
              0,
              0,
              std::move(misses)};
}

}  // namespace gallium
