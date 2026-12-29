// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/export.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "cc/layers/painted_scrollbar_layer_impl.h"
#include "cc/layers/picture_layer_impl.h"
#include "cc/layers/render_surface_impl.h"
#include "cc/layers/surface_layer_impl.h"
#include "cc/layers/texture_layer_impl.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/draw_image.h"
#include "cc/paint/draw_looper.h"
#include "cc/paint/frame_metadata.h"
#include "cc/paint/gallium_draw.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer_iterator.h"
#include "cc/paint/paint_shader.h"
#include "cc/raster/raster_source.h"
#include "cc/trees/image_animation_controller.h"
#include "cc/trees/layer_tree_export.h"
#include "cc/trees/layer_tree_impl.h"
#include "cc/trees/layer_tree_settings.h"
#include "crypto/hash.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "gallium/server/export.mojom.h"
#include "media/base/segment_input.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "third_party/skia/include/codec/SkPngRustDecoder.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkBlurTypes.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColorFilter.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFourByteTag.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageFilter.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkStream.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "third_party/skia/include/utils/SkNoDrawCanvas.h"
#include "third_party/skia/src/core/SkMaskFilterBase.h"  // nogncheck
#include "third_party/skia/src/ports/fontations/src/ffi.rs.h"
#include "third_party/skia/src/shaders/SkShaderBase.h"  // nogncheck
#include "third_party/skia/src/shaders/gradients/SkGradientBaseShader.h"  // nogncheck
#include "third_party/zlib/zlib.h"
#include "ui/gfx/geometry/skia_conversions.h"
// Pinned Skia: the public Iter does not distinguish horizontal from full
// positioning, so its experimental point buffer is unsafe for shaped runs.
#include "third_party/skia/src/core/SkTextBlobPriv.h"  // nogncheck

namespace gallium {
std::optional<SkRect> BitmapGlyphDestination(
    const mojom::BitmapGlyphMetrics& metrics,
    int width,
    int height) {
  if (width <= 0 || height <= 0 || width > 1024 || height > 1024 ||
      static_cast<size_t>(width) * height > kMaxImageBytes / 4 ||
      !(metrics.size > 0 && metrics.size <= metrics.ppem &&
        metrics.ppem <= 255)) {
    return std::nullopt;
  }
  const float scale = metrics.size / metrics.ppem;
  auto dst = SkRect::MakeXYWH(metrics.origin_x + scale * metrics.bearing_x,
                              metrics.baseline - scale * metrics.bearing_y,
                              scale * width, scale * height);
  if (!dst.isFinite() || dst.isEmpty() ||
      !SkRect::MakeWH(kMaxViewportDimension, kMaxViewportDimension)
           .contains(dst)) {
    return std::nullopt;
  }
  return dst;
}

std::vector<uint8_t> SampleBitmapGlyph(const SkPixmap& pixels, SkRect dst) {
  // Translating to a tight tile changes Skia's inverse matrix rounding. Keep
  // the device origin, but paint only this glyph, never the page or layer.
  const auto box = dst.roundOut();
  SkBitmap scratch;
  auto image = SkImages::RasterFromPixmapCopy(pixels);
  if (!image || !scratch.tryAllocPixels(
                    SkImageInfo::MakeN32Premul(box.right(), box.bottom()))) {
    return {};
  }
  SkCanvas canvas(scratch);
  canvas.clipIRect(box);
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.drawImageRect(image, SkRect::Make(image->dimensions()), dst,
                       SkSamplingOptions(SkFilterMode::kLinear), nullptr,
                       SkCanvas::kStrict_SrcRectConstraint);
  const auto target = pixels.info().makeDimensions(box.size());
  std::vector<uint8_t> rgba(target.computeMinByteSize());
  if (!scratch.readPixels(target, rgba.data(), target.minRowBytes(), box.x(),
                          box.y())) {
    return {};
  }
  return rgba;
}

bool FlatRoot(const cc::ScrollNode& outer,
              size_t scroll_nodes,
              bool scroll_handlers,
              bool wheel_handlers) {
  // Sentinel, root, visual viewport and layout viewport only.
  return outer.user_scrollable_vertical && outer.is_composited &&
         outer.main_thread_repaint_reasons.empty() &&
         !outer.snap_container_data && scroll_nodes == 4 && !scroll_handlers &&
         !wheel_handlers;
}

std::optional<bool> MovesWithRoot(const cc::TransformTree& transforms,
                                  int transform,
                                  int root_scroll) {
  bool moving = false;
  for (int id = transform; id > 0;) {
    const auto& node = transforms.Node(id);
    if (node.sticky_position_constraint_id >= 0 ||
        node.anchor_position_scroll_data_id >= 0 ||
        node.has_potential_animation) {
      return std::nullopt;
    }
    moving |= id == root_scroll;
    id = node.parent_id;
  }
  return moving;
}

std::optional<ScrollBand> SelectBand(gfx::Size viewport,
                                     gfx::Rect painted,
                                     float offset,
                                     float maximum,
                                     int mover,
                                     std::optional<ScrollBand> prior) {
  const int height = viewport.height();
  if (viewport.IsEmpty() || viewport.width() > kMaxViewportDimension ||
      height > kMaxViewportDimension ||
      !(maximum > 0 && maximum <= 262144 - height) ||
      !(offset >= 0 && offset <= maximum) || std::trunc(offset) != offset ||
      std::trunc(maximum) != maximum || mover <= 1) {
    return std::nullopt;
  }
  const int y = static_cast<int>(offset);
  const int limit = static_cast<int>(maximum);
  const int margin = std::min(height, 512);
  const int bottom = limit + height;
  auto covered = [&](const ScrollBand& band) {
    return band.Valid(height) &&
           painted.Contains(
               gfx::Rect(0, band.lo, viewport.width(), band.hi - band.lo));
  };
  if (prior && prior->max == limit && prior->mover == mover &&
      covered(*prior)) {
    const int previous = std::exchange(prior->y, y);
    const bool refill =
        (y > previous && prior->hi < bottom &&
         prior->hi - y - height <= margin / 4) ||
        (y < previous && prior->lo && y - prior->lo <= margin / 4);
    if (!refill && covered(*prior)) {
      return prior;
    }
  }
  ScrollBand next{y, limit, std::max({0, y - margin, painted.y()}),
                  std::min({bottom, y + height + margin, painted.bottom()}),
                  mover};
  return covered(next) ? std::optional(next) : std::nullopt;
}

OpacityRuns::OpacityRuns() = default;
OpacityRuns::~OpacityRuns() = default;

OpacityRuns::Step OpacityRuns::Visit(int target) {
  int previous = std::exchange(active_, target);
  if (!target) {
    return Step::kRoot;
  }
  if (target == previous) {
    return Step::kContinue;
  }
  return seen_.insert(target).second ? Step::kStart : Step::kReentry;
}

namespace {

struct Layer {
  int id;
  float opacity;
  gfx::Transform transform;
  gfx::Rect clip;
  gfx::Size bounds;
  SkColor color;
  scoped_refptr<const cc::DisplayItemList> display;
  gfx::Rect visible;
  gfx::Rect thumb;
  SkColor thumb_color = SK_ColorGRAY;
  SkRRect mask = SkRRect::MakeEmpty();
  std::vector<Layer> children = {};
  cc::ScrollOffsetMap scroll_offsets = {};
  std::optional<sk_sp<SkImage>> media = std::nullopt;
  bool video = false;
  bool isolated_picture = false;
};

struct SelectedFrame {
  cc::PaintImage::FrameKey key;
  cc::PaintImage::AnimationSequenceId reset;
  cc::PaintImage::AnimationSequenceId sync;
  cc::PaintImage::Id target;
  bool operator==(const SelectedFrame&) const = default;
};

// The controller selects by stable ID, which can survive a content change.
// Keep the recording's frame identity local to this commit and picture.
using ImageFrames = std::map<std::pair<int, cc::PaintImage::Id>, SelectedFrame>;

std::optional<SelectedFrame> ReadableFrame(const cc::PaintImage& image,
                                           size_t index) {
  if (image.is_read_back_disallowed() || image.is_multipart() ||
      !image.GetImageHeaderMetadata() ||
      image.GetImageHeaderMetadata()->image_type != cc::ImageType::kGIF ||
      image.FrameCount() < 2 || image.FrameCount() > 4096 ||
      image.completion_state() != cc::PaintImage::CompletionState::kDone ||
      image.animation_type() != cc::PaintImage::AnimationType::kAnimated ||
      image.stable_id() == cc::PaintImage::kInvalidId ||
      index >= image.FrameCount() ||
      !image.GetFrameMetadata()[index].complete) {
    return std::nullopt;
  }
  auto key = image.GetKeyForFrame(index);
  if (key.content_id() == cc::PaintImage::kInvalidContentId) {
    return std::nullopt;
  }
  return SelectedFrame{key, image.reset_animation_sequence_id(),
                       image.sync_animation_sequence_id(),
                       image.sync_animation_target_id()};
}

bool CaptureFrame(ImageFrames& frames,
                  int layer,
                  const cc::PaintImage& image,
                  size_t index) {
  auto selected = ReadableFrame(image, index);
  if (!selected || frames.size() >= kMaxPaintOps) {
    return false;
  }
  const auto [it, inserted] =
      frames.emplace(std::make_pair(layer, image.stable_id()), *selected);
  return inserted || it->second == *selected;
}

struct Commit {
  viz::LocalSurfaceId surface;
  int number;
  gfx::Rect viewport;
  SkColor background;
  std::vector<Layer> layers;
  bool supported = true;
  size_t canvas_bytes = 0;
  int video_layer = 0;
  int player = -1;
  int video_request = -1;
  ImageFrames frames = {};
  base::flat_map<int, viz::SurfaceId> slots = {};
  cc::ExportPaint paint = {};
  uint64_t fence = 0;
  std::optional<ScrollBand> band = std::nullopt;
  int mover = 0;
  bool display = false;
  std::vector<mojom::DisplayDrawPtr> draws = {};
  gfx::PointF pose;
  gfx::PointF maximum;
};

// Check even layers culled from the current render pass. Never grant a window
// that could reveal another plane, a hit-test region or an unexported layer.
int RootPicture(cc::LayerTreeImpl& tree) {
  const auto* outer = tree.OuterViewportScrollNode();
  const auto* inner = tree.InnerViewportScrollNode();
  const auto& scrolls = tree.property_trees()->scroll_tree();
  if (tree.export_paint().contents.IsEmpty() || !inner || !outer ||
      tree.settings().is_for_embedded_frame ||
      tree.device_scale_factor() != 1 ||
      tree.page_scale_factor_for_scroll() != 1 ||
      tree.TotalScrollOffset().x() || tree.TotalMaxScrollOffset().x() ||
      !tree.GetDeviceViewport().origin().IsOrigin() ||
      !scrolls.MaxScrollOffset(inner->id).IsOrigin() ||
      !scrolls.GetElasticOverscroll(*outer).IsZero() ||
      !scrolls.GetElasticOverscroll(*inner).IsZero() ||
      !FlatRoot(
          *outer, scrolls.size(), tree.have_scroll_event_handlers(),
          tree.event_listener_properties(cc::EventListenerClass::kMouseWheel) !=
              cc::EventListenerProperties::kNone)) {
    return 0;
  }
  int mover = 0;
  const auto& transforms = tree.property_trees()->transform_tree();
  for (auto* layer : tree) {
    if (!layer->wheel_event_handler_region().IsEmpty() ||
        !layer->main_thread_scroll_hit_test_region().IsEmpty()) {
      return 0;
    }
    if (!layer->draws_content()) {
      continue;
    }
    if (mover || !layer->contributes_to_drawn_render_surface() ||
        layer->render_target() != tree.RootRenderSurface() ||
        !layer->draw_properties().mask_filter_info.IsEmpty()) {
      return 0;
    }
    auto moving = MovesWithRoot(transforms, layer->transform_tree_index(),
                                outer->transform_id);
    if (!moving) {
      return 0;
    }
    if (*moving) {
      if (layer->GetLayerType() != cc::mojom::LayerType::kPicture ||
          layer->id() == INT_MAX) {
        return 0;
      }
      mover = layer->id() + 1;
    } else if (layer->GetLayerType() != cc::mojom::LayerType::kSolidColor) {
      return 0;
    }
  }
  return mover;
}

Commit Capture(cc::LayerTreeImpl& tree) {
  Commit commit{tree.local_surface_id_from_parent(),
                tree.source_frame_number(),
                tree.GetDeviceViewport(),
                tree.background_color().toSkColor(),
                {}};
  // Even early producer failures must supersede the matching old grant.
  commit.paint = tree.export_paint();
  commit.display = tree.IsActiveTree() && !commit.paint.document.is_empty() &&
                   tree.device_scale_factor() == 1 &&
                   commit.viewport.origin().IsOrigin();
  commit.fence = tree.export_fence();
  bool has_animation = false;
  size_t paint_bytes = 0;
  size_t count = 0;
  OpacityRuns runs;
  for (auto* layer : tree) {
    if (!layer->draws_content() ||
        !layer->contributes_to_drawn_render_surface()) {
      continue;
    }
    const auto& effect =
        tree.property_trees()->effect_tree().Node(layer->effect_tree_index());
    const auto& mask = layer->draw_properties().mask_filter_info;
    const bool masked = !mask.IsEmpty();
    const auto* target = layer->render_target();
    if (!target) {
      commit.supported = false;
      break;
    }
    const bool root = target == tree.RootRenderSurface();
    const auto transform =
        root ? layer->ScreenSpaceTransform() : layer->DrawTransform();
    const bool flat = transform.Is2dTransform();
    if (++count > 128 || effect.blend_mode != SkBlendMode::kSrcOver || !flat ||
        (masked &&
         (!root || mask.HasGradientMask() || !mask.HasRoundedCorners() ||
          (layer->GetLayerType() != cc::mojom::LayerType::kSolidColor &&
           layer->GetLayerType() != cc::mojom::LayerType::kPicture)))) {
      LOG(ERROR) << "gallium unsupported layer count=" << commit.layers.size()
                 << " blend=" << static_cast<int>(effect.blend_mode)
                 << " mask=" << masked << " root=" << root << " 2d=" << flat;
      commit.supported = false;
      break;
    }
    // A surface must occupy exactly one contiguous run in paint order.
    const auto step = runs.Visit(root ? 0 : target->EffectTreeIndex());
    if (step == OpacityRuns::Step::kReentry ||
        (!root && step == OpacityRuns::Step::kRoot)) {
      commit.supported = false;
      break;
    }
    if (step == OpacityRuns::Step::kStart) {
      const auto reason = target->OwningEffectNode()->render_surface_reason;
      if (target->render_target() != tree.RootRenderSurface() ||
          (reason != cc::RenderSurfaceReason::kOpacity &&
           reason != cc::RenderSurfaceReason::kOpacityAnimation) ||
          target->BlendMode() != SkBlendMode::kSrcOver ||
          !target->Filters().IsEmpty() ||
          !target->BackdropFilters().IsEmpty() ||
          !target->mask_filter_info().IsEmpty() ||
          !target->draw_transform().Is2dTransform()) {
        LOG(ERROR) << "gallium unsupported render surface reason="
                   << static_cast<int>(reason);
        commit.supported = false;
        break;
      }
      commit.layers.push_back(
          {layer->id(),
           target->draw_opacity(),
           target->draw_transform(),
           target->is_clipped() ? target->clip_rect() : commit.viewport,
           {},
           SK_ColorTRANSPARENT,
           nullptr,
           target->content_rect(),
           {}});
    }
    const gfx::Rect target_bounds =
        root ? commit.viewport : target->content_rect();
    Layer item{layer->id(),
               layer->draw_opacity(),
               transform,
               layer->is_clipped() ? layer->clip_rect() : target_bounds,
               layer->bounds(),
               layer->background_color().toSkColor(),
               nullptr,
               layer->visible_layer_rect(),
               {}};
    if (layer->GetLayerType() == cc::mojom::LayerType::kPicture) {
      auto* picture = static_cast<cc::PictureLayerImpl*>(layer);
      auto* source = picture->GetRasterSource();
      if (!source || source->recording_scale_factor() != 1 ||
          !source->GetDisplayItemList()) {
        commit.supported = false;
        break;
      }
      item.display = source->GetDisplayItemList();
      if (picture->HasAnimatedImages()) {
        has_animation = true;
        auto draws = picture->GetDiscardableImagesInRect(item.visible);
        if (draws.size() > kMaxPaintOps) {
          commit.supported = false;
          return commit;
        }
        auto* controller = tree.image_animation_controller();
        for (const auto* draw : draws) {
          const auto& image = draw->paint_image();
          if (!image.ShouldAnimate()) {
            continue;
          }
          const auto id = image.stable_id();
          if (!controller || !controller->IsRegistered(id) ||
              !CaptureFrame(commit.frames, item.id, image,
                            controller->GetFrameIndexForImage(
                                id, cc::WhichTree::ACTIVE_TREE))) {
            commit.supported = false;
            return commit;
          }
        }
      }
      if (!item.display->raster_inducing_scrolls().empty()) {
        item.scroll_offsets = picture->GetRasterInducingValues().scroll_offsets;
      }
      paint_bytes += item.display->BytesUsed();
      if (paint_bytes > 8 * 1024 * 1024) {
        commit.supported = false;
        break;
      }
    } else if (layer->GetLayerType() ==
               cc::mojom::LayerType::kPaintedScrollbar) {
      // Use Gallium's own scrollbar theme with Chromium's live thumb geometry.
      const auto* bar = static_cast<cc::PaintedScrollbarLayerImpl*>(layer);
      item.color =
          bar->is_overlay_scrollbar() ? SK_ColorTRANSPARENT : 0xffeeeeee;
      item.thumb = bar->ComputeThumbQuadRect();
      if (bar->thumb_color()) {
        item.thumb_color = bar->thumb_color()->toSkColor();
      }
    } else if (layer->GetLayerType() == cc::mojom::LayerType::kTexture) {
      const auto* texture = static_cast<cc::TextureLayerImpl*>(layer);
      item.media = texture->canvas_export();
      if (!item.media || texture->uv_top_left() != gfx::PointF() ||
          texture->uv_bottom_right() != gfx::PointF(1, 1) ||
          texture->force_texture_to_opaque()) {
        LOG(ERROR) << "gallium unsupported texture: no eligible canvas";
        commit.supported = false;
        break;
      }
      if (!texture->blend_background_color()) {
        item.color = SK_ColorTRANSPARENT;
      }
    } else if (layer->GetLayerType() == cc::mojom::LayerType::kSurface) {
      const auto* surface = static_cast<cc::SurfaceLayerImpl*>(layer);
      item.media = surface->video_export();
      const bool video = item.media.has_value();
      item.video = video;
      // Player bridges require both flags; child-frame slots require neither.
      if (!root || tree.device_scale_factor() != 1 ||
          !surface->range().IsValid() || surface->is_reflection() ||
          surface->override_child_paint_flags() != video ||
          surface->stretch_content_to_fill_bounds() != video) {
        commit.supported = false;
        break;
      }
      if (!video) {
        commit.slots.emplace(layer->id() + 1, surface->range().end());
      } else {
        commit.video_layer =
            commit.video_layer || !*item.media ? -1 : layer->id();
        commit.player = surface->video_player();
        commit.video_request = surface->video_request();
      }
    } else if (layer->GetLayerType() != cc::mojom::LayerType::kSolidColor) {
      LOG(ERROR) << "gallium unsupported layer type="
                 << static_cast<int>(layer->GetLayerType());
      commit.supported = false;
      break;
    }
    const bool isolated = root && !masked && !effect.has_masking_child &&
                          effect.filters.IsEmpty() &&
                          effect.backdrop_filters.IsEmpty() &&
                          transform.IsInvertible() && !item.bounds.IsEmpty();
    // Browser composition wraps embedded pictures in an additional layer.
    item.isolated_picture =
        isolated && item.opacity == 1 && !tree.settings().is_for_embedded_frame;
    commit.display &=
        item.isolated_picture && transform.IsIdentityOrIntegerTranslation();
    if (item.media && !*item.media) {
      if (!isolated) {
        commit.supported = false;
        break;
      }
    } else if (item.media) {
      SkPixmap pixels;
      if (!(*item.media)->peekPixels(&pixels) ||
          pixels.computeByteSize() > 1024 * 1024 - commit.canvas_bytes) {
        commit.supported = false;
        break;
      }
      commit.canvas_bytes += pixels.computeByteSize();
    }
    if (root) {
      item.mask = static_cast<SkRRect>(mask.rounded_corner_bounds());
      commit.layers.push_back(std::move(item));
    } else {
      commit.layers.back().children.push_back(std::move(item));
    }
  }
  if (commit.video_layer < 0) {
    // Never serialize an ambiguous selection as ordinary image assets.
    for (auto& layer : commit.layers) {
      if (layer.video) {
        layer.media = nullptr;
      }
    }
    commit.video_layer = 0;
    commit.player = -1;
    commit.video_request = -1;
  }
  if (commit.supported && !commit.layers.empty() && commit.layers.size() <= 2 &&
      commit.layers.back().isolated_picture && commit.layers.back().display &&
      commit.layers.back().display->raster_inducing_scrolls().empty() &&
      !has_animation) {
    commit.mover = RootPicture(tree);
    commit.pose = tree.TotalScrollOffset();
    commit.maximum = tree.TotalMaxScrollOffset();
  }
  return commit;
}

template <typename... Args>
base::ListValue Command(const char* name, Args... args) {
  auto values = base::ListValue::with_capacity(1 + sizeof...(args));
  values.Append(name);
  (values.Append(std::move(args)), ...);
  return values;
}

std::string Color(SkColor color) {
  return base::StringPrintf("%08X", color);
}

class Encoder {
 public:
  explicit Encoder(std::optional<gfx::Rect> footprint = std::nullopt)
      : test_footprint_(footprint) {}

  std::string Encode(Commit& commit) {
    frames_ = std::move(commit.frames);
    commit.draws.clear();
    if (commit.display && commit.slots.empty() && !commit.video_layer) {
      document_ = commit.paint.document;
    }
    base::DictValue snapshot;
    if (commit.supported && Layers(commit)) {
      snapshot.Set("width", commit.viewport.width());
      snapshot.Set("height", commit.viewport.height());
      snapshot.Set("order", std::move(order_));
      snapshot.Set("layers", std::move(layers_));
      auto json = WriteSnapshot(snapshot);
      // Reserve space for the browser's commit and base fields.
      if (json && json->size() <= kCaptureLimit &&
          json->size() <= kMaxSnapshotBytes - 64 + static_body_bytes_) {
        LOG(INFO) << "gallium export commit=" << commit.number
                  << " layers=" << commit.layers.size() << " glyphs=" << glyphs_
                  << " images=" << images_ << " bytes=" << json->size()
                  << " placeholders=" << placeholders_ << " ops=" << op_count_;
        commit.draws = std::move(draws_);
        return std::move(*json);
      }
    }
    LOG(ERROR) << "gallium unsupported commit=" << commit.number
               << " glyphs=" << glyphs_ << " verbs=" << verbs_
               << " images=" << images_ << " records=" << records_;
    return R"({"error":"unsupported"})";
  }

 private:
  void Rect(SkRect rect, SkColor color, bool antialias = true) {
    ops_.Append(Command("rect", rect.x(), rect.y(), rect.width(), rect.height(),
                        Color(color), antialias));
  }

  bool Layers(const Commit& commit) {
    const auto& view = commit.viewport;
    Rect(SkRect::MakeXYWH(view.x(), view.y(), view.width(), view.height()),
         commit.background);
    // cc IDs are positive; reserve 1 for the document backdrop.
    AddLayer(1, view, gfx::Transform(), view.size(), 1);
    for (const Layer& layer : commit.layers) {
      if (!layer.children.empty()) {
        if (!Surface(layer)) {
          return false;
        }
        AddLayer(layer.id + 1, layer.clip, gfx::Transform(), view.size(), 1);
      } else if (!layer.mask.isEmpty()) {
        // cc supplies rounded corners in target space, not local space.
        if (!Clip(SkPath::RRect(layer.mask), SkClipOp::kIntersect, true) ||
            !Matrix(gfx::TransformToFlattenedSkMatrix(layer.transform))) {
          return false;
        }
        ClipRect(gfx::Rect(layer.bounds));
        // The compositor clips a completed picture, not each overlapping draw.
        if (layer.display) {
          ops_.Append(Command("layer", layer.opacity,
                              static_cast<int>(SkBlendMode::kSrcOver)));
          ++layer_depth_;
        }
        if (!PaintLayer(layer)) {
          return false;
        }
        if (layer.display) {
          --layer_depth_;
          ops_.Append(Command("restore"));
        }
        AddLayer(layer.id + 1, layer.clip, gfx::Transform(), view.size(),
                 layer.display ? 1 : layer.opacity);
      } else {
        if (!commit.slots.contains(layer.id + 1) && !PaintLayer(layer)) {
          return false;
        }
        AddLayer(layer.id + 1, layer.clip, layer.transform, layer.bounds,
                 layer.opacity);
      }
      if (op_count_ > kMaxPaintOps) {
        LOG(ERROR) << "gallium unsupported total paint ops=" << op_count_;
        return false;
      }
    }
    return true;
  }

  void ClipRect(const gfx::Rect& rect) {
    ops_.Append(
        Command("clip", rect.x(), rect.y(), rect.width(), rect.height(), true));
  }

  bool Surface(const Layer& surface) {
    if (!Matrix(gfx::TransformToFlattenedSkMatrix(surface.transform))) {
      return false;
    }
    ClipRect(surface.visible);
    ops_.Append(Command("layer", surface.opacity,
                        static_cast<int>(SkBlendMode::kSrcOver)));
    for (const auto& child : surface.children) {
      ops_.Append(Command("save"));
      ClipRect(child.clip);
      if (!Matrix(gfx::TransformToFlattenedSkMatrix(child.transform))) {
        return false;
      }
      ClipRect(gfx::Rect(child.bounds));
      // A destination blend in one child's paint must not affect its siblings.
      ops_.Append(Command("layer", child.opacity,
                          static_cast<int>(SkBlendMode::kSrcOver)));
      ++layer_depth_;
      if (!PaintLayer(child)) {
        return false;
      }
      --layer_depth_;
      ops_.Append(Command("restore"));
      ops_.Append(Command("restore"));
    }
    ops_.Append(Command("restore"));
    return true;
  }

  bool PaintLayer(const Layer& layer) {
    if (layer.media && !*layer.media) {
      ++placeholders_;
      ops_.Append(Command("missing-media"));
      return true;
    }
    if (!layer.display) {
      Rect(SkRect::MakeWH(layer.bounds.width(), layer.bounds.height()),
           layer.color);
      if (layer.media) {
        return Canvas(**layer.media, layer.bounds, layer.video);
      }
      if (!layer.thumb.IsEmpty()) {
        const auto& thumb = layer.thumb;
        Rect(SkRect::MakeXYWH(thumb.x(), thumb.y(), thumb.width(),
                              thumb.height()),
             layer.thumb_color);
      }
    } else {
      picture_id_ = layer.id;
      isolated_picture_ = layer.isolated_picture;
      std::vector<size_t> offsets;
      layer.display->SearchOpsByRect(layer.visible, &offsets);
      if (!Record(cc::PaintOpBuffer::OffsetIterator(
                      layer.display->paint_op_buffer(), offsets),
                  layer.scroll_offsets, 0)) {
        return false;
      }
    }
    return true;
  }

  void AddLayer(int id,
                gfx::Rect clip,
                const gfx::Transform& matrix,
                gfx::Size bounds,
                float opacity) {
    order_.Append(id);
    base::DictValue layer;
    layer.Set("id", id);
    layer.Set("geometry", base::ListValue()
                              .Append(clip.x())
                              .Append(clip.y())
                              .Append(clip.width())
                              .Append(clip.height())
                              .Append(matrix.rc(0, 0))
                              .Append(matrix.rc(1, 0))
                              .Append(matrix.rc(0, 1))
                              .Append(matrix.rc(1, 1))
                              .Append(matrix.rc(0, 3))
                              .Append(matrix.rc(1, 3))
                              .Append(bounds.width())
                              .Append(bounds.height())
                              .Append(opacity));
    op_count_ += ops_.size();
    layer.Set("ops", std::exchange(ops_, {}));
    layers_.Set(base::NumberToString(id), std::move(layer));
  }

  std::optional<std::string> WriteSnapshot(
      const base::DictValue& snapshot) const {
    auto fields = base::WriteJson(snapshot);
    if (!fields) {
      return std::nullopt;
    }
    // Reuse the exact JSON hashed by Asset(). Only hex IDs bypass WriteJson.
    std::string json = R"({"assets":{)";
    const char* separator = "";
    for (const auto& [id, asset] : assets_) {
      base::StrAppend(&json, {separator, "\"", id, "\":", asset});
      separator = ",";
    }
    json += "},";
    json.append(*fields, 1);  // Skip the opening brace of the remaining fields.
    return json;
  }

  std::string Asset(base::ListValue asset) {
    auto json = base::WriteJson(asset);
    if (!json) {
      return {};
    }
    std::string id = base::HexEncodeLower(crypto::hash::Sha256(*json));
    if (!assets_.contains(id) && asset[0] == "static") {
      static_body_bytes_ += asset[3].GetString().size();
    }
    if (!assets_.contains(id) && asset[0] == "path") {
      unique_verbs_ += asset[1].GetList().size();
      if (unique_verbs_ > 32768) {
        return {};
      }
    }
    assets_.insert_or_assign(id, std::move(*json));
    return id;
  }

  bool Placeholder(const char* kind,
                   SkRect bounds,
                   float alpha,
                   bool allow_opacity = false) {
    // Paint() already requires plain SrcOver for these draws.
    if (mask_depth_ || (layer_depth_ && !allow_opacity) || alpha != 1 ||
        !bounds.isFinite() || bounds.isEmpty()) {
      LOG(ERROR) << "gallium unsupported " << kind << " depth=" << layer_depth_
                 << " mask_depth=" << mask_depth_ << " alpha=" << alpha;
      return false;
    }
    ++placeholders_;
    ops_.Append(
        Command(kind, bounds.x(), bounds.y(), bounds.width(), bounds.height()));
    return true;
  }

  bool Canvas(const SkImage& image, const gfx::Size& bounds, bool video) {
    const auto info =
        SkImageInfo::Make(image.width(), image.height(), kRGBA_8888_SkColorType,
                          kUnpremul_SkAlphaType, SkColorSpace::MakeSRGB());
    SkPixmap source;
    if (!image.peekPixels(&source) ||
        info.computeMinByteSize() > 1024 * 1024 - image_bytes_) {
      return false;
    }
    image_bytes_ += info.computeMinByteSize();
    std::vector<uint8_t> pixels(info.computeMinByteSize());
    if (!source.readPixels(info, pixels.data(), info.minRowBytes())) {
      return false;
    }
    const auto dst = SkRect::MakeWH(bounds.width(), bounds.height());
    if (video) {
      // Independent per frame. Never expand an incompressible image on wire.
      std::vector<uint8_t> compressed(pixels.size());
      uLongf size = compressed.size();
      if (compress2(compressed.data(), &size, pixels.data(), pixels.size(),
                    Z_BEST_SPEED) == Z_OK &&
          size < pixels.size()) {
        compressed.resize(size);
        return ImageAsset(info, dst, compressed, "video-zlib");
      }
      return ImageAsset(info, dst, pixels, "image");
    }
    return InlineDraw(mojom::kCanvasDraw, 0, info,
                      SkIRect::MakeWH(info.width(), info.height()), dst,
                      pixels);
  }

  bool InlineDraw(int purpose,
                  int64_t version,
                  const SkImageInfo& source,
                  SkIRect crop,
                  SkRect dst,
                  const std::vector<uint8_t>& pixels) {
    // The browser also requires integral device translation. At unit scale
    // sample centers coincide (LOD zero); nearest cannot mix in masked pixels.
    if (draws_.size() >= 32 || dst != SkRect::Make(dst.round()) ||
        dst.round().size() != crop.size()) {
      return false;
    }
    const auto index = op_count_ + ops_.size();
    if (!ImageAsset(source.makeDimensions(crop.size()), dst, pixels, "image", 0,
                    0, crop.width(), crop.height(), 1, 0, true, false)) {
      return false;
    }
    draws_.push_back(mojom::DisplayDraw::New(
        index, purpose, 0, version, source.width(), source.height(), crop.x(),
        crop.y(), crop.width(), crop.height(), mojom::ImageInput::kInline,
        nullptr));
    return true;
  }

  // Only the identity test picture calls this. A consumer must bind the fresh
  // pre-serialization op and immutable version to fully visible, unoccluded
  // output with identity CTM, no decode scale adjustment or enclosing effects.
  // Local dst alone proves none of that.
  bool Rendition(const cc::DrawImageRectOp& draw, const gfx::Rect& footprint) {
    const auto& image = draw.image;
    const auto& sampling = draw.sampling;
    const float alpha = draw.flags.getAlphaf();
    if (!isolated_picture_ || mask_depth_ || layer_depth_ || !draw.IsValid() ||
        !image || image.is_read_back_disallowed() || image.gallium_hint ||
        image.IsTextureBacked() || image.IsLazyGenerated() ||
        image.IsDeferredPaintRecord() || image.HasGainmapInfo() ||
        image.is_multipart() ||
        image.animation_type() != cc::PaintImage::AnimationType::kStatic ||
        image.completion_state() != cc::PaintImage::CompletionState::kDone ||
        !draw.flags.CanConvertToCorePaintFlags() ||
        draw.flags.getBlendMode() != SkBlendMode::kSrcOver ||
        draw.flags.useDarkModeForImage() || draw.flags.isDither() ||
        draw.flags.isAntiAlias() || !(alpha > 0 && alpha <= 1) ||
        draw.constraint != SkCanvas::kStrict_SrcRectConstraint ||
        sampling.useCubic || sampling.isAniso() ||
        sampling.mipmap != SkMipmapMode::kNone ||
        (sampling.filter != SkFilterMode::kNearest &&
         sampling.filter != SkFilterMode::kLinear)) {
      return false;
    }

    constexpr int kMaxAxis = 1024;
    const auto source = image.GetSkImageInfo();
    if (source.isEmpty() || source.width() > kMaxAxis ||
        source.height() > kMaxAxis ||
        source.colorType() != kRGBA_8888_SkColorType ||
        source.alphaType() != kPremul_SkAlphaType || !source.colorSpace() ||
        !source.colorSpace()->isSRGB() ||
        !SkRect::Make(source.dimensions()).contains(draw.src) ||
        draw.src != SkRect::Make(draw.src.round()) || footprint.IsEmpty() ||
        draw.dst != gfx::RectToSkRect(footprint)) {
      return false;
    }
    const auto crop = draw.src.round();
    if (footprint.width() > crop.width() ||
        footprint.height() > crop.height()) {
      return false;
    }
    const auto target = source.makeWH(footprint.width(), footprint.height());
    if ((crop.size() != target.dimensions() &&
         crop.size() !=
             SkISize::Make(2 * target.width(), 2 * target.height())) ||
        target.computeMinByteSize() > kMaxImageBytes ||
        target.computeMinByteSize() > kStaticDrawBytes - static_draw_bytes_) {
      return false;
    }
    // No decoder, encoded data, readback or page raster. Restrict the kernel
    // itself to the subset; row padding never enters the tightly packed body.
    auto raster = image.GetSwSkImage();
    SkPixmap pixels, subset;
    if (!raster || raster->isLazyGenerated() || !raster->peekPixels(&pixels) ||
        pixels.info() != source || pixels.rowBytes() > 4 * kMaxAxis ||
        !pixels.extractSubset(&subset, crop)) {
      return false;
    }
    static_draw_bytes_ += target.computeMinByteSize();
    return PackRendition(subset, target, sampling, draw.dst, alpha);
  }

  bool PackRendition(const SkPixmap& subset,
                     const SkImageInfo& target,
                     SkSamplingOptions sampling,
                     SkRect dst,
                     float alpha) {
    std::vector<uint8_t> premul(target.computeMinByteSize());
    SkPixmap output(target, premul.data(), target.minRowBytes());
    std::vector<uint8_t> rgba(premul.size());
    if (!subset.scalePixels(output, sampling) ||
        !output.readPixels(target.makeAlphaType(kUnpremul_SkAlphaType),
                           rgba.data(), target.minRowBytes())) {
      return false;
    }
    return ImageAsset(target, dst, rgba, "static", 0, 0, target.width(),
                      target.height(), alpha, /*nearest=*/0, /*strict=*/true,
                      /*antialias=*/false);
  }

  bool Display(const cc::DrawImageRectOp& draw) {
    const auto& image = draw.image;
    if (document_.is_empty() || !isolated_picture_ || mask_depth_ ||
        layer_depth_ || draws_.size() >= 32 || !image || !image.gallium_hint ||
        image.gallium_hint->image || !image.is_read_back_disallowed() ||
        !image.IsLazyGenerated() || image.IsTextureBacked() ||
        image.IsDeferredPaintRecord() || image.HasGainmapInfo() ||
        image.is_multipart() ||
        image.animation_type() != cc::PaintImage::AnimationType::kStatic ||
        image.completion_state() != cc::PaintImage::CompletionState::kDone ||
        image.FrameCount() != 1 || !image.GetImageHeaderMetadata() ||
        (image.GetImageHeaderMetadata()->image_type != cc::ImageType::kJPEG &&
         image.GetImageHeaderMetadata()->image_type != cc::ImageType::kWEBP) ||
        image.width() <= 0 || image.height() <= 0 || image.width() > 512 ||
        image.height() > 512 || image.GetSkImageInfo().bytesPerPixel() != 4) {
      return false;
    }
    auto witness = cc::FindGalliumDraw(*image.gallium_hint);
    const auto& flags = draw.flags;
    const auto full = SkRect::MakeWH(image.width(), image.height());
    const auto crop = draw.src.round();
    const auto dst = draw.dst.round();
    const bool webp =
        image.GetImageHeaderMetadata()->image_type == cc::ImageType::kWEBP;
    if (webp && (draw.src != full ||
                 draw.constraint != SkCanvas::kStrict_SrcRectConstraint ||
                 draw.sampling != SkSamplingOptions(SkFilterMode::kLinear,
                                                    SkMipmapMode::kLinear) ||
                 !WebpThumbnail(gfx::Size(image.width(), image.height()),
                                gfx::Size(dst.width(), dst.height())))) {
      return false;
    }
    const bool half = draw.src.width() == 2 * draw.dst.width() &&
                      draw.src.height() == 2 * draw.dst.height();
    if (!witness || witness->document != document_ || !draw.IsValid() ||
        witness->frame != image.GetKeyForFrame(0) || witness->src != draw.src ||
        // Deserialization (the only non-identity scale adjustment) loses the
        // marker.
        witness->dst != draw.dst || !full.contains(draw.src) ||
        draw.src != SkRect::Make(crop) || draw.dst.isEmpty() ||
        draw.dst != SkRect::Make(dst) ||
        (!webp && !half && crop.size() != dst.size()) ||
        ((half || draw.src != full) &&
         draw.constraint != SkCanvas::kStrict_SrcRectConstraint) ||
        !flags.CanConvertToCorePaintFlags() || flags.getAlphaf() != 1 ||
        flags.getBlendMode() != SkBlendMode::kSrcOver ||
        flags.useDarkModeForImage() || flags.isDither() ||
        (draw.sampling != SkSamplingOptions(SkFilterMode::kNearest) &&
         draw.sampling != SkSamplingOptions(SkFilterMode::kLinear) &&
         draw.sampling !=
             SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear))) {
      return false;
    }
    // Integer 1:1 has LOD zero. All reductions require strict: SkCanvas's
    // clean_sampling_for_constraint uses the filter without mipmaps.
    const auto source =
        SkImageInfo::Make(image.width(), image.height(), kRGBA_8888_SkColorType,
                          kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    const auto target = source.makeDimensions(dst.size());
    if (source.computeMinByteSize() >
            kStaticDrawBytes - display_decode_bytes_ ||
        target.computeMinByteSize() > kStaticDrawBytes - static_draw_bytes_) {
      return false;
    }
    display_decode_bytes_ += source.computeMinByteSize();
    std::vector<uint8_t> decoded(source.computeMinByteSize());
    SkPixmap pixels(source, decoded.data(), source.minRowBytes()), subset;
    const auto index = op_count_ + ops_.size();
    if (!image.Decode(pixels, 0, cc::AuxImage::kDefault,
                      cc::PaintImage::kDefaultGeneratorClientId) ||
        !pixels.computeIsOpaque() || !pixels.extractSubset(&subset, crop)) {
      return false;
    }
    static_draw_bytes_ += target.computeMinByteSize();
    if (!PackRendition(subset, target, SkSamplingOptions(draw.sampling.filter),
                       draw.dst, 1)) {
      return false;
    }
    draws_.push_back(mojom::DisplayDraw::New(
        index, witness->request, witness->bytes, witness->frame.content_id(),
        image.width(), image.height(), crop.x(), crop.y(), crop.width(),
        crop.height(),
        webp ? mojom::ImageInput::kOpaqueWebp : mojom::ImageInput::kOpaqueJpeg,
        nullptr));
    return true;
  }

  template <typename Draw>
  bool Image(const Draw& draw,
             SkRect src,
             SkRect dst,
             SkCanvas::SrcRectConstraint constraint) {
    const auto& image = draw.image;
    const float alpha = draw.flags.getAlphaf();
    if (!src.isFinite() ||
        !SkRect::MakeWH(image.width(), image.height()).contains(src) ||
        !dst.isFinite() || dst.isEmpty() || !(alpha >= 0 && alpha <= 1)) {
      return false;
    }
    if (image.IsTextureBacked() || image.IsDeferredPaintRecord() ||
        image.animation_type() == cc::PaintImage::AnimationType::kVideo ||
        image.width() <= 0 || image.height() <= 0 || image.width() > 1024 ||
        image.height() > 1024) {
      LOG(ERROR) << "gallium unsupported image metadata="
                 << !!image.GetImageHeaderMetadata()
                 << " texture=" << image.IsTextureBacked()
                 << " protected=" << image.is_read_back_disallowed()
                 << " animated=" << image.ShouldAnimate()
                 << " size=" << image.width() << "x" << image.height();
      return false;
    }
    const bool is_static =
        image.animation_type() == cc::PaintImage::AnimationType::kStatic;
    const auto& sampling = draw.sampling;
    if (sampling.useCubic || sampling.isAniso() ||
        (sampling.filter == SkFilterMode::kNearest &&
         sampling.mipmap != SkMipmapMode::kNone) ||
        (constraint != SkCanvas::kStrict_SrcRectConstraint &&
         constraint != SkCanvas::kFast_SrcRectConstraint)) {
      LOG(ERROR) << "gallium unsupported image sampling cubic="
                 << sampling.useCubic
                 << " mipmap=" << static_cast<int>(sampling.mipmap);
      return false;
    }
    // Without a generator header a lazy image could be a paint record.
    // Only a complete static backing needs no decoder metadata to redact.
    const bool generator = image.GetImageHeaderMetadata() != nullptr;
    // A retry generator is not the selected resource, even at equal size.
    if (image.is_read_back_disallowed()) {
      VLOG(1) << "gallium protected image generator=" << generator
              << " size=" << image.width() << "x" << image.height();
      return is_static && !image.is_multipart() &&
             (generator || (!image.IsLazyGenerated() &&
                            image.completion_state() ==
                                cc::PaintImage::CompletionState::kDone)) &&
             Placeholder("protected-image", dst, alpha, /*allow_opacity=*/true);
    }
    if (!generator) {
      return false;
    }
    if (is_static) {
      const auto& hint = image.gallium_hint;
      auto witness =
          hint && !hint->image ? cc::FindGalliumDraw(*hint) : std::nullopt;
      if (!witness || document_.is_empty() || witness->document != document_ ||
          !witness->original ||
          witness->original.stable_id() != image.stable_id() ||
          witness->original.GetImageHeaderMetadata() !=
              image.GetImageHeaderMetadata() ||
          witness->src != src || witness->dst != dst || hint->revoked.IsSet() ||
          mask_depth_ || image.is_multipart() || image.HasGainmapInfo() ||
          image.completion_state() != cc::PaintImage::CompletionState::kDone ||
          image.FrameCount() != 1 || draws_.size() + failed_decodes_ >= 32 ||
          alpha != 1 || draw.flags.useDarkModeForImage() ||
          draw.flags.isDither() || src != SkRect::Make(src.round()) ||
          dst != SkRect::Make(dst.round()) ||
          (src != SkRect::MakeWH(image.width(), image.height()) &&
           constraint != SkCanvas::kStrict_SrcRectConstraint)) {
        return Placeholder("protected-image", dst, alpha, true);
      }
      const auto crop = src.round();
      const auto key = image.GetKeyForFrame(0);
      if (witness->frame != key) {
        return Placeholder("protected-image", dst, alpha, true);
      }
      using Input = mojom::ImageInput;
      Input input;
      switch (image.GetImageHeaderMetadata()->image_type) {
        case cc::ImageType::kPNG:
          input = witness->cors ? Input::kCorsPng : Input::kBasicPng;
          break;
        case cc::ImageType::kJPEG:
          input = witness->cors ? Input::kCorsJpeg : Input::kBasicJpeg;
          break;
        case cc::ImageType::kWEBP:
          input = witness->cors ? Input::kCorsWebp : Input::kBasicWebp;
          break;
        default:
          return Placeholder("protected-image", dst, alpha, true);
      }
      const auto source = SkImageInfo::Make(
          image.width(), image.height(), kRGBA_8888_SkColorType,
          kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
      const auto target = source.makeDimensions(dst.round().size());
      const size_t cost =
          std::max(target.computeMinByteSize(),
                   std::min(source.computeMinByteSize(), kMaxImageBytes));
      if (target.width() > 1024 || target.height() > 1024 ||
          cost > kMaxImageBytes ||
          cost > kStaticDrawBytes - static_draw_bytes_) {
        return Placeholder("budget-image", dst, alpha);
      }
      // Reserve work even if decoding fails. Only successful draws get stamps.
      static_draw_bytes_ += cost;
      ++failed_decodes_;
      std::vector<uint8_t> pixels(source.computeMinByteSize());
      SkPixmap decoded(source, pixels.data(), source.minRowBytes()), subset;
      if (key.content_id() == cc::PaintImage::kInvalidContentId ||
          !image.Decode(decoded, 0, cc::AuxImage::kDefault,
                        cc::PaintImage::kDefaultGeneratorClientId) ||
          key != image.GetKeyForFrame(0) || hint->revoked.IsSet() ||
          !decoded.extractSubset(&subset, crop)) {
        return Placeholder("protected-image", dst, alpha, true);
      }
      // As in client replay, strict subrects clamp without mipmaps. Only a
      // full image can sample a mip chain; never resize a sprite before crop.
      auto filter = sampling;
      if (crop.size() != source.dimensions()) {
        filter = SkSamplingOptions(sampling.filter);
      } else if (Draw::kType == cc::PaintOpType::kDrawImageRect &&
                 sampling.mipmap != SkMipmapMode::kNone) {
        filter = SkSamplingOptions(sampling.filter, SkMipmapMode::kLinear);
      }
      --failed_decodes_;
      draws_.push_back(mojom::DisplayDraw::New(
          op_count_ + ops_.size(), witness->request, witness->bytes,
          key.content_id(), image.width(), image.height(), crop.x(), crop.y(),
          crop.width(), crop.height(), input, nullptr));
      return PackRendition(subset, target, filter, dst, alpha);
    }
    const auto& hint = image.gallium_hint;
    auto witness =
        hint && !hint->image ? cc::FindGalliumDraw(*hint) : std::nullopt;
    if (!witness || document_.is_empty() || witness->document != document_ ||
        witness->cors || !witness->original || hint->revoked.IsSet() ||
        witness->request < 0 || witness->bytes <= 0 ||
        witness->original.stable_id() != image.stable_id() ||
        witness->original.GetImageHeaderMetadata() !=
            image.GetImageHeaderMetadata() ||
        witness->src != src || witness->dst != dst || alpha != 1 ||
        image.HasGainmapInfo() || draw.flags.useDarkModeForImage() ||
        draw.flags.isDither() || src != SkRect::Make(src.round()) ||
        (src != SkRect::MakeWH(image.width(), image.height()) &&
         constraint != SkCanvas::kStrict_SrcRectConstraint)) {
      return false;
    }
    size_t frame = 0;
    std::optional<SelectedFrame> selected;
    {
      // Disabled animations use Chromium's default frame.
      const auto it = frames_.find({picture_id_, image.stable_id()});
      if (image.ShouldAnimate() != (it != frames_.end())) {
        return false;
      }
      if (it != frames_.end()) {
        frame = it->second.key.frame_index();
      }
      selected = ReadableFrame(image, frame);
      if (!selected || (it != frames_.end() && *selected != it->second) ||
          witness->frame != image.GetKeyForFrame(0) ||
          ReadableFrame(witness->original, frame) != selected) {
        return false;
      }
    }
    auto info =
        SkImageInfo::Make(image.width(), image.height(), kRGBA_8888_SkColorType,
                          kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    if (info.computeMinByteSize() > kMaxImageBytes - image_bytes_) {
      return false;
    }
    image_bytes_ += info.computeMinByteSize();
    std::vector<uint8_t> pixels(info.computeMinByteSize());
    SkPixmap pixmap(info, pixels.data(), info.minRowBytes());
    if (!image.Decode(pixmap, frame, cc::AuxImage::kDefault,
                      cc::PaintImage::kDefaultGeneratorClientId)) {
      LOG(ERROR) << "gallium unsupported image decode";
      return false;
    }
    if (hint->revoked.IsSet() || ReadableFrame(image, frame) != selected ||
        witness->frame != image.GetKeyForFrame(0)) {
      return false;
    }
    const auto crop = src.round();
    const auto target =
        info.makeDimensions(crop.size()).makeAlphaType(kUnpremul_SkAlphaType);
    SkPixmap subset;
    std::vector<uint8_t> rgba(target.computeMinByteSize());
    if (!pixmap.extractSubset(&subset, crop) ||
        !subset.readPixels(target, rgba.data(), target.minRowBytes())) {
      return false;
    }
    if (!InlineDraw(witness->request, selected->key.content_id(), info, crop,
                    dst, rgba)) {
      return false;
    }
    auto& stamp = *draws_.back();
    stamp.input = mojom::ImageInput::kBasicGif;
    stamp.bytes = witness->bytes;
    stamp.gif = mojom::GifFrame::New(frame, image.FrameCount(), dst.round().x(),
                                     dst.round().y());
    return true;
  }

  template <typename... Args>
  bool ImageAsset(const SkImageInfo& info,
                  SkRect dst,
                  const std::vector<uint8_t>& pixels,
                  const char* kind,
                  Args... options) {
    auto id = Asset(
        Command(kind, info.width(), info.height(), base::Base64Encode(pixels)));
    if (id.empty()) {
      return false;
    }
    ++images_;
    ops_.Append(Command("image", dst.x(), dst.y(), dst.width(), dst.height(),
                        std::move(id), options...));
    return true;
  }

  static constexpr size_t kMaxVerbs = 131072;

  std::string Path(const SkPath& path) {
    if (path.isInverseFillType()) {
      return {};
    }
    SkPath::RawIter iter(path);
    base::ListValue segments;
    while (auto segment = iter.next()) {
      if (++verbs_ > kMaxVerbs) {
        return {};
      }
      auto points = segment->fPoints;
      // All curve verbs include the preceding point.
      if (!points.empty() && segment->fVerb != SkPathVerb::kMove) {
        points = points.subspan(1);
      }
      const bool conic = segment->fVerb == SkPathVerb::kConic;
      auto command =
          base::ListValue::with_capacity(1 + 2 * points.size() + conic);
      switch (segment->fVerb) {
        case SkPathVerb::kMove:
          command.Append("M");
          break;
        case SkPathVerb::kLine:
          command.Append("L");
          break;
        case SkPathVerb::kQuad:
          command.Append("Q");
          break;
        case SkPathVerb::kConic:
          command.Append("K");
          break;
        case SkPathVerb::kCubic:
          command.Append("C");
          break;
        case SkPathVerb::kClose:
          command.Append("Z");
          break;
        default:
          return {};
      }
      for (const auto& point : points) {
        command.Append(point.x());
        command.Append(point.y());
      }
      if (conic) {
        if (!(segment->conicWeight() > 0 && segment->conicWeight() <= 128)) {
          return {};
        }
        command.Append(segment->conicWeight());
      }
      segments.Append(std::move(command));
    }
    auto data = Command("path", std::move(segments));
    if (path.getFillType() == SkPathFillType::kEvenOdd) {
      data.Append(true);
    }
    return Asset(std::move(data));
  }

  bool Shape(const SkPath& path, const cc::PaintFlags& flags) {
    if (path.isEmpty()) {
      return true;
    }
    if (flags.getLooper()) {
      return Shadow(path, flags);
    }
    if (flags.getStrokeWidth() > 128 || flags.getStrokeMiter() > 128) {
      LOG(ERROR) << "gallium unsupported stroke width="
                 << flags.getStrokeWidth()
                 << " miter=" << flags.getStrokeMiter()
                 << " style=" << flags.getStyle();
      return false;
    }
    auto id = Path(path);
    if (id.empty()) {
      LOG(ERROR) << "gallium unsupported shape path unique=" << unique_verbs_;
      return false;
    }
    ops_.Append(
        Command("shape", id, Color(flags.getColor()),
                static_cast<int>(flags.getStyle()), flags.getStrokeWidth(),
                static_cast<int>(flags.getStrokeCap()),
                static_cast<int>(flags.getStrokeJoin()), flags.getStrokeMiter(),
                static_cast<int>(flags.getBlendMode()), flags.isAntiAlias()));
    return true;
  }

  bool Clip(const SkPath& path, SkClipOp op, bool antialias) {
    if (path.isInverseFillType()) {
      LOG(ERROR) << "gallium unsupported inverse clip";
      return false;
    }
    if (path.isEmpty()) {
      if (op == SkClipOp::kIntersect) {
        ops_.Append(Command("clip", 0, 0, 0, 0, antialias));
      }
      return true;
    }
    auto id = Path(path);
    if (id.empty()) {
      return false;
    }
    ops_.Append(
        Command("clipPath", id, op == SkClipOp::kDifference, antialias));
    return true;
  }

  bool Matrix(const SkMatrix& matrix) {
    if (!matrix.isFinite() || matrix.hasPerspective()) {
      return false;
    }
    ops_.Append(Command("matrix", matrix.getScaleX(), matrix.getSkewY(),
                        matrix.getSkewX(), matrix.getScaleY(),
                        matrix.getTranslateX(), matrix.getTranslateY()));
    return true;
  }

  bool BitmapGlyph(const SkFont& font, SkGlyphID id, SkPoint origin) {
    // Only a single CBDT strike is independent of the eventual device scale.
    const auto* face = font.getTypeface();
    constexpr auto kCblc = SkSetFourByteTag('C', 'B', 'L', 'C');
    constexpr std::array<uint8_t, 8> kSingleStrike = {0, 3, 0, 0, 0, 0, 0, 1};
    std::array<uint8_t, 8> header;
    if (!isolated_picture_ || layer_depth_ || mask_depth_ ||
        draws_.size() >= 32 || !face || font.getScaleX() != 1 ||
        font.getSkewX() != 0 || font.isEmbolden() ||
        !std::isfinite(font.getSize()) || font.getSize() <= 0 ||
        face->getTableData(kCblc, 0, header.size(), header.data()) !=
            header.size() ||
        header != kSingleStrike ||
        !face->getTableSize(SkSetFourByteTag('C', 'B', 'D', 'T')) ||
        face->getTableSize(SkSetFourByteTag('s', 'b', 'i', 'x')) ||
        face->getTableSize(SkSetFourByteTag('E', 'B', 'L', 'C')) ||
        face->getTableSize(SkSetFourByteTag('C', 'O', 'L', 'R'))) {
      return false;
    }

    // The Fontations reference, glyph and PNG all borrow the stream's bytes.
    int index = 0;
    auto stream = face->openExistingStream(&index);
    if (!stream || index < 0 || !stream->getMemoryBase() ||
        stream->getLength() > 32 * 1024 * 1024) {
      return false;
    }
    const auto* data = static_cast<const uint8_t*>(stream->getMemoryBase());
    auto ref =
        fontations_ffi::make_font_ref({data, stream->getLength()}, index);
    if (!fontations_ffi::font_ref_is_valid(*ref)) {
      return false;
    }
    auto glyph = fontations_ffi::bitmap_glyph(*ref, id, font.getSize());
    const auto png = fontations_ffi::png_data(*glyph);
    const auto& metrics = fontations_ffi::bitmap_metrics(*glyph);
    if (png.empty() || png.size() > 1024 * 1024 - glyph_png_bytes_ ||
        metrics.ppem_y <= 0 || metrics.ppem_x != metrics.ppem_y ||
        metrics.placement_origin_bottom_left || metrics.flip_horizontal) {
      return false;
    }
    glyph_png_bytes_ += png.size();
    auto codec = SkPngRustDecoder::Decode(
        std::make_unique<SkMemoryStream>(png.data(), png.size()), nullptr);
    if (!codec || codec->isAnimated() != SkCodec::IsAnimated::kNo) {
      return false;
    }
    const auto size = codec->dimensions();
    if (size.isEmpty() || size.width() > 1024 || size.height() > 1024) {
      return false;
    }
    auto placement = mojom::BitmapGlyphMetrics::New(
        origin.x(), origin.y(), metrics.inner_bearing_x,
        metrics.inner_bearing_y, font.getSize(), metrics.ppem_y);
    auto dst = BitmapGlyphDestination(*placement, size.width(), size.height());
    if (!dst) {
      return false;
    }
    const auto box = dst->roundOut();
    const auto info =
        SkImageInfo::Make(size, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType,
                          SkColorSpace::MakeSRGB());
    // Charge every occurrence, including duplicates and failed decodes.
    const size_t scratch = 4u * box.right() * box.bottom();
    const size_t cost = info.computeMinByteSize();
    if (box.width() > size.width() || box.height() > size.height() ||
        scratch > 32 * 1024 * 1024 - glyph_scratch_bytes_ ||
        cost > kMaxImageBytes - image_bytes_) {
      return false;
    }
    glyph_scratch_bytes_ += scratch;
    image_bytes_ += cost;
    std::vector<uint8_t> pixels(info.computeMinByteSize());
    SkCodec::Options options;
    options.fMaxDecodeMemory = 1024 * 1024;
    if (codec->getPixels(info, pixels.data(), info.minRowBytes(), &options) !=
        SkCodec::kSuccess) {
      return false;
    }
    // Replay treats the decoded sRGB bytes as untagged RGBA.
    auto rgba = SampleBitmapGlyph(SkPixmap(info.makeColorSpace(nullptr),
                                           pixels.data(), info.minRowBytes()),
                                  *dst);
    if (rgba.empty() ||
        !InlineDraw(mojom::kBitmapGlyphDraw, mojom::kBitmapGlyphVersion, info,
                    SkIRect::MakeSize(box.size()), SkRect::Make(box), rgba)) {
      return false;
    }
    draws_.back()->glyph = std::move(placement);
    return true;
  }

  bool Glyph(const SkFont& font,
             SkGlyphID glyph,
             SkPoint origin,
             SkColor color,
             bool allow_bitmap) {
    auto outline = outlines_.find(glyph);
    if (outline != outlines_.end()) {
      verbs_ += outline->second.verbs;
      if (verbs_ > kMaxVerbs) {
        return false;
      }
    } else {
      auto path = font.getPath(glyph);
      if (!path) {
        const float alpha = SkColor4f::FromColor(color).fA;
        if (allow_bitmap && alpha == 1 && BitmapGlyph(font, glyph, origin)) {
          return true;
        }
        const auto bounds = font.getBounds(glyph, nullptr);
        return bounds.isEmpty() ||
               Placeholder("missing-glyph", bounds.makeOffset(origin), alpha);
      }
      if (path->isEmpty()) {
        return true;
      }
      const size_t before = verbs_;
      auto id = Path(*path);
      if (id.empty()) {
        return false;
      }
      Outline asset{std::move(id), verbs_ - before};
      outline = outlines_.emplace(glyph, std::move(asset)).first;
    }
    ops_.Append(Command("path", origin.x(), origin.y(), Color(color),
                        outline->second.id));
    return true;
  }

  template <typename Op>
  bool Text(const Op& text) {
    if (!text.blob) {
      return false;
    }
    if (!text.flags.getLooper()) {
      return Glyphs(text, SkPoint(), text.flags.getColor());
    }
    return Loop(text.flags, [&](const SkMatrix& matrix, SkColor color,
                                float sigma, bool shadow) {
      const SkPoint offset(matrix.getTranslateX(), matrix.getTranslateY());
      if (sigma == 0) {
        return Glyphs(text, offset, color, shadow);
      }
      SkPathBuilder outline;
      if (!Glyphs(text, offset, color, shadow, &outline)) {
        return false;
      }
      const SkPath path = outline.detach();
      return path.isEmpty() || Blur(path, color, sigma);
    });
  }

  template <typename Op>
  bool Glyphs(const Op& text,
              SkPoint offset,
              SkColor color,
              bool shadow = false,
              SkPathBuilder* merged = nullptr) {
    for (SkTextBlobRunIterator run(text.blob.get()); !run.done(); run.next()) {
      const bool horizontal =
          run.positioning() == SkTextBlobRunIterator::kHorizontal_Positioning;
      if (!horizontal &&
          run.positioning() != SkTextBlobRunIterator::kFull_Positioning) {
        return false;
      }
      if (glyph_font_ != run.font()) {
        outlines_.clear();
        glyph_font_ = run.font();
      }
      SkSpan<const SkGlyphID> ids(run.glyphs(), run.glyphCount());
      SkSpan<const float> positions(run.pos(),
                                    ids.size() * run.scalarsPerGlyph());
      for (size_t index = 0; index < ids.size(); ++index) {
        if (++glyphs_ > kMaxPaintOps) {
          LOG(ERROR) << "gallium unsupported glyph budget";
          return false;
        }
        SkPoint origin = {text.x + positions[horizontal ? index : index * 2],
                          text.y + (horizontal ? run.offset().y()
                                               : positions[index * 2 + 1])};
        origin += offset;
        if (shadow) {
          const auto path = run.font().getPath(ids[index]);
          if (!path) {
            const auto bounds = run.font().getBounds(ids[index], nullptr);
            if (!bounds.isEmpty() &&
                !Placeholder("missing-glyph", bounds.makeOffset(origin), 1)) {
              return false;
            }
            continue;
          }
          if (merged) {
            merged->addPath(*path, origin.x(), origin.y());
            continue;
          }
        }
        if (!Glyph(run.font(), ids[index], origin, color,
                   !text.flags.getLooper())) {
          return false;
        }
      }
    }
    return true;
  }

  template <typename Buffer>
  bool Record(const Buffer& buffer,
              const cc::ScrollOffsetMap& offsets,
              int depth) {
    if (depth > 16) {
      LOG(ERROR) << "gallium unsupported record depth";
      return false;
    }
    for (const cc::PaintOp& op : buffer) {
      if (++records_ > 8192 || op_count_ + ops_.size() >= kMaxPaintOps) {
        LOG(ERROR) << "gallium unsupported paint budget records=" << records_
                   << " ops=" << ops_.size();
        return false;
      }
      if (!Paint(op, offsets, depth)) {
        LOG(ERROR) << "gallium unsupported paint="
                   << cc::PaintOpTypeToString(op.GetType());
        return false;
      }
    }
    return true;
  }

  bool RecordTile(const cc::DrawRectOp& draw,
                  const cc::ScrollOffsetMap& offsets,
                  int depth) {
    const auto& rect = draw.rect;
    const auto* shader = draw.flags.getShader();
    const auto* record = shader->paint_record();
    // Blink can use a repeating SVG background for exactly one icon tile.
    if (layer_depth_ || draw.flags.getLooper() || draw.flags.getAlphaf() != 1 ||
        rect.isEmpty() || !rect.isFinite() || rect.width() > 64 ||
        rect.height() > 64 || shader->tile() != rect ||
        !shader->GetLocalMatrix().isIdentity() ||
        shader->tx() != SkTileMode::kRepeat ||
        shader->ty() != SkTileMode::kRepeat || !record ||
        record->is_read_back_disallowed() ||
        shader->HasReadBackDisallowedContent()) {
      return false;
    }

    // Isolate the tile's blends from the page and charge normal replay limits.
    ops_.Append(Command("save"));
    ops_.Append(
        Command("clip", rect.x(), rect.y(), rect.width(), rect.height(), true));
    ops_.Append(Command("layer", 1.0, static_cast<int>(SkBlendMode::kSrcOver)));
    ++layer_depth_;
    if (!Record(*record, offsets, depth + 1)) {
      return false;
    }
    --layer_depth_;
    ops_.Append(Command("restore"));
    ops_.Append(Command("restore"));
    return true;
  }

  bool FinishGradient(base::ListValue command,
                      const cc::PaintFlags& flags,
                      SkTileMode tile,
                      bool premul,
                      const SkMatrix& matrix,
                      base::span<const SkColor4f> colors,
                      base::span<const float> positions) {
    std::array<float, 6> affine;
    if (colors.size() < 2 || colors.size() > 32 ||
        (!positions.empty() && positions.size() != colors.size()) ||
        !matrix.asAffine(affine.data()) || !ValidGradientMatrix(affine)) {
      return false;
    }
    base::ListValue local;
    for (float value : affine) {
      local.Append(value);
    }
    base::ListValue stops;
    float previous = 0;
    for (size_t index = 0; index < colors.size(); ++index) {
      const auto& color = colors[index];
      if (!(color.fR >= 0 && color.fR <= 1 && color.fG >= 0 && color.fG <= 1 &&
            color.fB >= 0 && color.fB <= 1 && color.fA >= 0 && color.fA <= 1)) {
        return false;
      }
      base::ListValue stop;
      if (!positions.empty()) {
        float offset = positions[index];
        if (!(offset >= previous && offset <= 1)) {
          return false;
        }
        stop.Append(offset);
        previous = offset;
      }
      stop.Append(color.fR);
      stop.Append(color.fG);
      stop.Append(color.fB);
      stop.Append(color.fA);
      stops.Append(std::move(stop));
    }
    command.Append(static_cast<int>(tile));
    command.Append(premul);
    command.Append(std::move(stops));
    command.Append(flags.getAlphaf());
    command.Append(flags.isAntiAlias());
    command.Append(flags.isDither());
    command.Append(std::move(local));
    ops_.Append(std::move(command));
    return true;
  }

  bool Sweep(const cc::DrawRectOp& draw) {
    const auto& flags = draw.flags;
    const auto& shader = *flags.getShader();
    const auto sweep = shader.GetSweepGradient();
    const auto& rect = draw.rect;
    using Space = SkGradient::Interpolation::ColorSpace;
    const auto space = sweep.interpolation.fColorSpace;
    if (!isolated_picture_ || layer_depth_ || flags.getLooper() ||
        flags.getAlphaf() != 1 || !rect.isFinite() || rect.isEmpty() ||
        !shader.IsValid() || sweep.colors.size() < 2 ||
        sweep.colors.size() > 32 || !shader.IsOpaque() ||
        !sweep.center.isFinite() ||
        !ValidSweepAngles(sweep.start_degrees, sweep.end_degrees) ||
        (space != Space::kDestination && space != Space::kSRGB)) {
      return false;
    }
    return FinishGradient(
        Command("sweep", rect.x(), rect.y(), rect.width(), rect.height(),
                sweep.center.x(), sweep.center.y(), sweep.start_degrees,
                sweep.end_degrees),
        flags, shader.tx(),
        sweep.interpolation.fInPremul ==
            SkGradient::Interpolation::InPremul::kYes,
        shader.GetLocalMatrix(), sweep.colors, sweep.positions);
  }

  bool Gradient(const SkRect& rect,
                const cc::PaintFlags& flags,
                bool oval,
                const SkPath* path = nullptr) {
    using Type = cc::PaintShader::Type;
    const auto type = flags.getShader()->shader_type();
    // Blink builds CSS radials with two circles. Only accept them when Skia
    // has reduced them to a genuine single-center radial shader.
    const bool radial =
        type == Type::kRadialGradient || type == Type::kTwoPointConicalGradient;
    const float alpha = flags.getAlphaf();
    const bool shaped = oval || path;
    if ((!radial && type != Type::kLinearGradient) || flags.getLooper() ||
        (shaped && mask_depth_) || !(alpha >= 0 && alpha <= 1)) {
      LOG(ERROR) << "gallium unsupported gradient type="
                 << static_cast<int>(type) << " alpha=" << alpha
                 << " looper=" << !!flags.getLooper()
                 << " depth=" << layer_depth_ << " size=" << rect.width() << "x"
                 << rect.height();
      return false;
    }
    const auto paint = flags.ToSkPaint();
    std::array<SkColor4f, 32> colors;
    std::array<float, 32> positions;
    SkShaderBase::GradientInfo info;
    info.fColorCount = colors.size();
    info.fColors = colors.data();
    info.fColorOffsets = positions.data();
    SkMatrix matrix = SkMatrix::I();
    if (!paint.getShader() ||
        as_SB(paint.getShader())->asGradient(&info, &matrix) !=
            (radial ? SkShaderBase::GradientType::kRadial
                    : SkShaderBase::GradientType::kLinear) ||
        info.fColorCount < 2 || info.fColorCount > 32) {
      LOG(ERROR) << "gallium unsupported gradient shader="
                 << !!paint.getShader()
                 << " matrix_type=" << static_cast<int>(matrix.getType())
                 << " stops=" << info.fColorCount;
      return false;
    }
    const auto* shader = as_SB(paint.getShader());
    auto inner = shader->makeAsALocalMatrixShader(nullptr);
    if (inner) {
      shader = as_SB(inner);
    }
    if (shader->type() != SkShaderBase::ShaderType::kGradientBase) {
      return false;
    }
    const auto* gradient = static_cast<const SkGradientBaseShader*>(shader);
    using Space = SkGradient::Interpolation::ColorSpace;
    const auto space = gradient->interpolation().fColorSpace;
    if ((space != Space::kDestination && space != Space::kSRGB) ||
        !gradient->colorSpace()->isSRGB()) {
      return false;
    }
    std::array<float, 6> affine;
    if (matrix.asAffine(affine.data()) && !ValidGradientMatrix(affine)) {
      float scale = 0;
      for (float value : base::span(affine).first<4>()) {
        scale = std::max(scale, std::abs(value));
      }
      if (!(scale > 0 && std::isfinite(scale))) {
        return false;
      }
      matrix.preScale(1 / scale, 1 / scale);
      info.fPoint[0] *= scale;
      info.fPoint[1] *= scale;
      info.fRadius[0] *= scale;
    }
    base::ListValue command;
    const auto start = info.fPoint[0];
    if (radial && !ValidRadialGradient(start.x(), start.y(), info.fRadius[0])) {
      return false;
    }
    if (path) {
      auto id = Path(*path);
      if (id.empty()) {
        return false;
      }
      command = Command(radial ? "radialPath" : "linearPath", id);
    } else {
      const char* name = radial ? (oval ? "radialOval" : "radial")
                                : (oval ? "linearOval" : "linear");
      command = Command(name, rect.x(), rect.y(), rect.width(), rect.height());
    }
    command.Append(start.x());
    command.Append(start.y());
    if (radial) {
      command.Append(info.fRadius[0]);
    } else {
      command.Append(info.fPoint[1].x());
      command.Append(info.fPoint[1].y());
    }
    const size_t count = info.fColorCount;
    return FinishGradient(
        std::move(command), flags, info.fTileMode, info.fPremulInterp, matrix,
        base::span(colors).first(count), base::span(positions).first(count));
  }

  bool GradientPath(const SkPath& path, const cc::PaintFlags& flags) {
    if (flags.getStyle() == cc::PaintFlags::kFill_Style) {
      return Gradient(path.getBounds(), flags, /*oval=*/false, &path);
    }
    SkPath outline;
    if (!flags.getFillPath(path, &outline)) {
      return false;
    }
    auto fill = flags;
    fill.setStyle(cc::PaintFlags::kFill_Style);
    return outline.isEmpty() ||
           Gradient(outline.getBounds(), fill, /*oval=*/false, &outline);
  }

  template <typename Draw>
  bool Loop(const cc::PaintFlags& flags, Draw draw) {
    // Inspect looper offsets and paint without drawing or allocating pixels.
    SkNoDrawCanvas canvas(1, 1);
    bool valid = true;
    flags.getLooper()->Apply(
        &canvas, flags.ToSkPaint(), [&](SkCanvas* state, const SkPaint& paint) {
          if (!valid || op_count_ + ops_.size() >= kMaxPaintOps) {
            valid = false;
            return;
          }
          SkMaskFilterBase::BlurRec blur{};
          if (paint.getMaskFilter() &&
              (!as_MFB(paint.getMaskFilter())->asABlur(&blur) ||
               blur.fStyle != kNormal_SkBlurStyle ||
               !(blur.fSigma > 0 && blur.fSigma <= kMaxShadowSigma))) {
            LOG(ERROR) << "gallium unsupported shadow sigma=" << blur.fSigma
                       << " style=" << static_cast<int>(blur.fStyle);
            valid = false;
            return;
          }
          auto color = paint.getColor4f();
          if (paint.getColorFilter()) {
            color =
                paint.getColorFilter()->filterColor4f(color, nullptr, nullptr);
          }
          valid = draw(state->getTotalMatrix(), color.toSkColor(), blur.fSigma,
                       !!paint.getColorFilter());
        });
    return valid;
  }

  bool Blur(const SkPath& path, SkColor color, float sigma) {
    auto id = Path(path);
    if (id.empty()) {
      LOG(ERROR) << "gallium unsupported shadow path unique=" << unique_verbs_;
      return false;
    }
    ops_.Append(Command("shadow", id, Color(color), sigma));
    return true;
  }

  bool Shadow(const SkPath& path, const cc::PaintFlags& flags) {
    return Loop(flags,
                [&](const SkMatrix& matrix, SkColor color, float sigma, bool) {
                  return Blur(path.makeTransform(matrix), color, sigma);
                });
  }

  bool IsInvert(const cc::PaintFlags& flags) {
    const auto& filter = flags.getImageFilter();
    if (flags.getBlendMode() != SkBlendMode::kSrcOver ||
        flags.getAlphaf() != 1 ||
        filter->type() != cc::PaintFilter::Type::kColorFilter ||
        filter->GetCropRect() ||
        static_cast<const cc::ColorFilterPaintFilter&>(*filter).input()) {
      return false;
    }
    SkColorFilter* raw = nullptr;
    auto paint = flags.ToSkPaint();
    if (!paint.getImageFilter() ||
        !paint.getImageFilter()->asAColorFilter(&raw)) {
      return false;
    }
    sk_sp<SkColorFilter> color(raw);
    std::array<float, 20> matrix;
    return color && color->asAColorMatrix(matrix.data()) &&
           matrix == kInvertRGB;
  }

  bool Paint(const cc::PaintOp& op,
             const cc::ScrollOffsetMap& offsets,
             int depth) {
    if (op.IsPaintOpWithFlags()) {
      const auto& flags = static_cast<const cc::PaintOpWithFlags&>(op).flags;
      // Blink clears an opaque document background with Src. With full
      // source alpha this is exactly SrcOver, including on covered edges.
      bool opaque_rect = (op.GetType() == cc::PaintOpType::kDrawRect ||
                          op.GetType() == cc::PaintOpType::kDrawIRect) &&
                         flags.getBlendMode() == SkBlendMode::kSrc &&
                         SkColorGetA(flags.getColor()) == 255;
      using enum cc::PaintOpType;
      bool shape = op.GetType() == kDrawRect || op.GetType() == kDrawRRect ||
                   op.GetType() == kDrawDRRect || op.GetType() == kDrawPath ||
                   op.GetType() == kDrawLine || op.GetType() == kDrawOval;
      bool text =
          op.GetType() == kDrawTextBlob || op.GetType() == kDrawTextSlugs;
      bool mask = flags.getBlendMode() == SkBlendMode::kDstIn &&
                  (op.GetType() == kSaveLayer || shape);
      bool multiply_layer = op.GetType() == kSaveLayer &&
                            flags.getBlendMode() == SkBlendMode::kMultiply;
      if ((!shape && flags.getStyle() != cc::PaintFlags::kFill_Style) ||
          (flags.getShader() && op.GetType() != kDrawRect &&
           op.GetType() != kDrawOval && op.GetType() != kDrawPath) ||
          ((flags.getShader() || flags.getLooper()) &&
           ((!shape && !text) ||
            (flags.getStyle() != cc::PaintFlags::kFill_Style &&
             !(flags.getShader() &&
               (op.GetType() == kDrawOval || op.GetType() == kDrawPath))) ||
            flags.getBlendMode() != SkBlendMode::kSrcOver)) ||
          (flags.getColorFilter() &&
           (op.GetType() != kSaveLayer || !dst_in_depth_ ||
            flags.getBlendMode() != SkBlendMode::kSrcOver ||
            flags.getAlphaf() != 1 || flags.getImageFilter() ||
            !flags.getColorFilter()->IsLuma())) ||
          (flags.getImageFilter() &&
           (op.GetType() != kSaveLayer || !IsInvert(flags))) ||
          (flags.getPathEffect() && op.GetType() != kDrawLine) ||
          (flags.getBlendMode() != SkBlendMode::kSrcOver && !opaque_rect &&
           !mask && !multiply_layer)) {
        LOG(ERROR) << "gallium unsupported paint flags style="
                   << flags.getStyle()
                   << " mode=" << static_cast<int>(flags.getBlendMode())
                   << " shader=" << !!flags.getShader()
                   << " color_filter=" << !!flags.getColorFilter()
                   << " image_filter=" << !!flags.getImageFilter()
                   << " path_effect=" << !!flags.getPathEffect()
                   << " looper=" << !!flags.getLooper();
        return false;
      }
    }
    using enum cc::PaintOpType;
    if (test_footprint_) {
      if (op.GetType() == kDrawImageRect) {
        return Rendition(static_cast<const cc::DrawImageRectOp&>(op),
                         *test_footprint_);
      }
      if (op.GetType() == kClipRect) {
        const auto& clip = static_cast<const cc::ClipRectOp&>(op);
        if (clip.op != SkClipOp::kIntersect || clip.antialias ||
            !clip.rect.isFinite() ||
            clip.rect != SkRect::Make(clip.rect.round()) ||
            !clip.rect.contains(gfx::RectToSkRect(*test_footprint_))) {
          return false;
        }
      } else if (op.GetType() != kDrawRect) {
        return false;
      }
    }
    switch (op.GetType()) {
      case kNoop:
      case kSetNodeId:
        break;
      case kSave:
        if (layer_depth_) {
          ++layer_depth_;
        }
        ops_.Append(Command("save"));
        break;
      case kRestore:
        if (layer_depth_) {
          if (layer_depth_ == dst_in_depth_) {
            dst_in_depth_ = 0;
          }
          if (layer_depth_ == mask_depth_) {
            mask_depth_ = 0;
          }
          --layer_depth_;
        }
        ops_.Append(Command("restore"));
        break;
      case kSaveLayer: {
        ++layer_depth_;
        const auto& flags = static_cast<const cc::SaveLayerOp&>(op).flags;
        if (!dst_in_depth_ && flags.getBlendMode() == SkBlendMode::kDstIn) {
          dst_in_depth_ = layer_depth_;
        }
        if (!mask_depth_ && (flags.getImageFilter() ||
                             flags.getBlendMode() != SkBlendMode::kSrcOver)) {
          mask_depth_ = layer_depth_;
        }
        if (flags.getColorFilter()) {
          ops_.Append(Command("luma"));
          break;
        }
        if (flags.getImageFilter()) {
          ops_.Append(Command("invert"));
          break;
        }
        ops_.Append(Command("layer", flags.getAlphaf(),
                            static_cast<int>(flags.getBlendMode())));
        break;
      }
      case kSaveLayerAlpha:
        ++layer_depth_;
        ops_.Append(Command("layer",
                            static_cast<const cc::SaveLayerAlphaOp&>(op).alpha,
                            static_cast<int>(SkBlendMode::kSrcOver)));
        break;
      case kScale: {
        const auto& scale = static_cast<const cc::ScaleOp&>(op);
        return Matrix(SkMatrix::Scale(scale.sx, scale.sy));
      }
      case kConcat: {
        const auto& matrix = static_cast<const cc::ConcatOp&>(op).matrix;
        return matrix == SkM44(matrix.asM33()) && Matrix(matrix.asM33());
      }
      case kClipPath: {
        const auto& clip = static_cast<const cc::ClipPathOp&>(op);
        return Clip(clip.path, clip.op, clip.antialias);
      }
      case kClipRRect: {
        const auto& clip = static_cast<const cc::ClipRRectOp&>(op);
        return Clip(SkPath::RRect(clip.rrect), clip.op, clip.antialias);
      }
      case kTranslate: {
        const auto& move = static_cast<const cc::TranslateOp&>(op);
        ops_.Append(Command("matrix", 1, 0, 0, 1, move.dx, move.dy));
        break;
      }
      case kClipRect: {
        const auto& clip = static_cast<const cc::ClipRectOp&>(op);
        if (clip.op != SkClipOp::kIntersect) {
          return Clip(SkPath::Rect(clip.rect), clip.op, clip.antialias);
        }
        const auto& rect = clip.rect;
        ops_.Append(Command("clip", rect.x(), rect.y(), rect.width(),
                            rect.height(), clip.antialias));
        break;
      }
      case kDrawScrollingContents: {
        const auto& draw = static_cast<const cc::DrawScrollingContentsOp&>(op);
        auto offset = offsets.find(draw.scroll_element_id);
        if (offset == offsets.end() || !draw.display_item_list) {
          return false;
        }
        ops_.Append(Command("save"));
        ops_.Append(Command("matrix", 1, 0, 0, 1, -offset->second.x(),
                            -offset->second.y()));
        if (!Record(draw.display_item_list->paint_op_buffer(), offsets,
                    depth + 1)) {
          return false;
        }
        ops_.Append(Command("restore"));
        return true;
      }
      case kDrawRecord: {
        const auto& draw = static_cast<const cc::DrawRecordOp&>(op);
        if (draw.local_ctm) {
          ops_.Append(Command("save"));
        }
        if (draw.record.is_read_back_disallowed() ||
            !Record(draw.record, offsets, depth + 1)) {
          return false;
        }
        if (draw.local_ctm) {
          ops_.Append(Command("restore"));
        }
        break;
      }
      case kDrawRect: {
        const auto& draw = static_cast<const cc::DrawRectOp&>(op);
        if (const auto* shader = draw.flags.getShader()) {
          if (shader->shader_type() == cc::PaintShader::Type::kPaintRecord) {
            return RecordTile(draw, offsets, depth);
          }
          if (shader->shader_type() == cc::PaintShader::Type::kSweepGradient) {
            return Sweep(draw);
          }
          return Gradient(draw.rect, draw.flags, /*oval=*/false);
        }
        if (draw.flags.getLooper() ||
            draw.flags.getStyle() != cc::PaintFlags::kFill_Style ||
            draw.flags.getBlendMode() == SkBlendMode::kDstIn) {
          return Shape(SkPath::Rect(draw.rect), draw.flags);
        }
        Rect(draw.rect, draw.flags.getColor(), draw.flags.isAntiAlias());
        break;
      }
      case kDrawPath: {
        const auto& draw = static_cast<const cc::DrawPathOp&>(op);
        if (draw.flags.getShader()) {
          return GradientPath(draw.path, draw.flags);
        }
        return Shape(draw.path, draw.flags);
      }
      case kDrawLine: {
        const auto& draw = static_cast<const cc::DrawLineOp&>(op);
        auto line = SkPath::Line({draw.x0, draw.y0}, {draw.x1, draw.y1});
        auto flags = draw.flags;
        flags.setStyle(cc::PaintFlags::kStroke_Style);
        if (flags.getPathEffect()) {
          SkPath outline;
          if (!flags.getFillPath(line, &outline)) {
            return false;
          }
          flags.setStyle(cc::PaintFlags::kFill_Style);
          return Shape(outline, flags);
        }
        return Shape(line, flags);
      }
      case kDrawOval: {
        const auto& draw = static_cast<const cc::DrawOvalOp&>(op);
        if (draw.flags.getShader()) {
          if (draw.flags.getStyle() != cc::PaintFlags::kFill_Style) {
            return GradientPath(SkPath::Oval(draw.oval), draw.flags);
          }
          return Gradient(draw.oval, draw.flags, /*oval=*/true);
        }
        return Shape(SkPath::Oval(draw.oval), draw.flags);
      }
      case kDrawRRect: {
        const auto& draw = static_cast<const cc::DrawRRectOp&>(op);
        return Shape(SkPath::RRect(draw.rrect), draw.flags);
      }
      case kDrawDRRect: {
        const auto& draw = static_cast<const cc::DrawDRRectOp&>(op);
        SkPathBuilder path(SkPathFillType::kEvenOdd);
        path.addRRect(draw.outer);
        path.addRRect(draw.inner);
        return Shape(path.detach(), draw.flags);
      }
      case kDrawIRect: {
        const auto& draw = static_cast<const cc::DrawIRectOp&>(op);
        Rect(SkRect::Make(draw.rect), draw.flags.getColor(),
             draw.flags.isAntiAlias());
        break;
      }
      case kDrawImageRect: {
        const auto& draw = static_cast<const cc::DrawImageRectOp&>(op);
        return Display(draw) ||
               Image(draw, draw.src, draw.dst, draw.constraint);
      }
      case kDrawImage: {
        const auto& draw = static_cast<const cc::DrawImageOp&>(op);
        auto full = SkRect::MakeWH(draw.image.width(), draw.image.height());
        return Image(draw, full, full.makeOffset(draw.left, draw.top),
                     SkCanvas::kFast_SrcRectConstraint);
      }
      case kDrawTextBlob:
        return Text(static_cast<const cc::DrawTextBlobOp&>(op));
      case kDrawTextSlugs:
        return Text(static_cast<const cc::DrawTextSlugsOp&>(op));
      default:
        return false;
    }
    return true;
  }

  const std::optional<gfx::Rect> test_footprint_;
  base::UnguessableToken document_;
  std::vector<mojom::DisplayDrawPtr> draws_;
  size_t display_decode_bytes_ = 0;
  base::ListValue order_;
  base::DictValue layers_;
  std::map<std::string, std::string> assets_;
  base::ListValue ops_;
  size_t op_count_ = 0;
  // Save depth relative to the outermost active saveLayer, zero outside.
  size_t layer_depth_ = 0;
  size_t mask_depth_ = 0;  // Outermost filtered or non-SrcOver group.
  size_t dst_in_depth_ = 0;
  size_t placeholders_ = 0;
  bool isolated_picture_ = false;
  size_t records_ = 0;
  size_t verbs_ = 0;
  size_t unique_verbs_ = 0;
  // Only within this export and one exact SkFont. Charge verbs per draw.
  struct Outline {
    std::string id;
    size_t verbs;
  };
  std::optional<SkFont> glyph_font_;
  std::map<SkGlyphID, Outline> outlines_;
  size_t glyphs_ = 0;
  size_t images_ = 0;
  size_t image_bytes_ = 0;
  size_t glyph_scratch_bytes_ = 0;
  size_t static_draw_bytes_ = 0;
  size_t failed_decodes_ = 0;
  size_t static_body_bytes_ = 0;
  size_t glyph_png_bytes_ = 0;
  int picture_id_ = 0;
  ImageFrames frames_;
};

std::string EncodeWithFallback(Commit& commit) {
  if (commit.band) {
    auto& mover = commit.layers.back();
    auto visible = mover.visible;
    mover.visible = gfx::Rect(0, commit.band->lo, commit.viewport.width(),
                              commit.band->hi - commit.band->lo);
    // Band candidates have no animated frames. Preflight even offscreen
    // commands and reserve the full worst-case envelope (one mover).
    auto json = Encoder().Encode(commit);
    mover.visible = visible;
    if (commit.draws.empty() && json.size() <= kMaxSnapshotBytes - 512) {
      auto state = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 12);
      if (state && ValidatePaint(*state, json.size(), false) &&
          ScrollPaint(*state, *commit.band)) {
        return json;
      }
    }
    commit.band.reset();
  }
  return Encoder().Encode(commit);
}

// Only immutable paint records leave the compositor sequence. Keep at most
// one waiting commit per view while the worker extracts outlines and image
// assets.
struct ExportQueue {
  base::Lock lock;
  std::deque<Commit> pending GUARDED_BY(lock);
  bool running GUARDED_BY(lock) = false;
  base::TimeTicks next_canvas GUARDED_BY(lock);
  const scoped_refptr<base::SequencedTaskRunner> worker =
      base::ThreadPool::CreateSequencedTaskRunner({});
  mojo::SharedRemote<mojom::PageExport> sink;
};

ExportQueue& Queue() {
  static base::NoDestructor<ExportQueue> queue;
  return *queue;
}

void EncodeLatest() {
  auto& queue = Queue();
  Commit commit;
  {
    base::AutoLock lock(queue.lock);
    if (queue.pending.empty()) {
      queue.running = false;
      return;
    }
    // Leave the slot replaceable while throttled, including the final draw.
    if (queue.pending.front().canvas_bytes) {
      const auto now = base::TimeTicks::Now();
      if (now < queue.next_canvas) {
        queue.worker->PostDelayedTask(FROM_HERE, base::BindOnce(&EncodeLatest),
                                      queue.next_canvas - now);
        return;
      }
      queue.next_canvas = now + base::Seconds(1) / 30;
    }
    commit = std::move(queue.pending.front());
    queue.pending.pop_front();
  }
  // Worker sequence only. Retain intervals, never a second paint history.
  static base::NoDestructor<
      std::map<viz::LocalSurfaceId, std::pair<cc::ExportPaint, ScrollBand>>>
      windows;
  auto found = windows->find(commit.surface);
  std::optional<ScrollBand> prior;
  if (found != windows->end() &&
      found->second.first.document == commit.paint.document &&
      found->second.first.generation == commit.paint.generation) {
    prior = found->second.second;
  }
  commit.band =
      SelectBand(commit.viewport.size(), commit.paint.contents, commit.pose.y(),
                 commit.maximum.y(), commit.mover, prior);
  auto json = EncodeWithFallback(commit);
  VLOG(1) << "gallium export generation=" << commit.paint.generation
          << " cull=" << commit.paint.contents.ToString()
          << " mover=" << commit.mover << " band=" << !!commit.band
          << " tag=" << commit.fence;
  windows->erase(commit.surface);
  if (commit.band) {
    if (windows->size() == 32) {
      windows->erase(windows->begin());
    }
    windows->emplace(commit.surface,
                     std::make_pair(commit.paint, *commit.band));
  }
  mojom::PaintStampPtr stamp;
  if (!commit.paint.document.is_empty()) {
    auto band = commit.band.value_or(ScrollBand{});
    stamp = mojom::PaintStamp::New(
        commit.paint.document, commit.paint.generation, commit.fence, band.y,
        band.max, band.lo, band.hi, band.mover, std::move(commit.draws));
  }
  queue.sink->Snapshot(commit.surface, commit.number, json, commit.slots,
                       commit.video_layer, commit.player, commit.video_request,
                       std::move(stamp), base::BindOnce(&EncodeLatest));
}

bool EnqueueAudio(int layer,
                  int player,
                  int standalone_request,
                  std::vector<int16_t> samples,
                  int64_t captured_us,
                  bool stop) {
  // Main sequence only. One live player per renderer, one in-flight packet
  // and a separate stop slot. Browser rechecks the grant on every packet.
  static int active = -1;
  static int claim = 0;
  static base::TimeTicks expires;
  static bool sending = false;
  static bool stopping = false;
  const auto now = base::TimeTicks::Now();
  if (now >= expires) {
    active = -1;
    claim = 0;
  }
  if (stopping || (active >= 0 && active != player)) {
    return false;
  }
  if (sending && !stop) {
    return active == player;
  }
  if (!claim) {
    samples.clear();
  }
  (stop ? stopping : sending) = true;
  // A reset can occur between Render and this drain. Never date old PCM at
  // send.
  const auto ticks =
      samples.empty() ? now.since_origin().InMicroseconds() : captured_us;
  Queue().sink->Audio(
      layer, player, standalone_request, claim, ticks, samples, stop,
      base::BindOnce(
          [](int player, bool stop, base::TimeTicks sent, int current) {
            (stop ? stopping : sending) = false;
            claim = stop ? 0 : current;
            active = claim ? player : -1;
            expires = sent + base::Milliseconds(100);
          },
          player, stop, now));
  return !stop && active == player;
}

void Enqueue(cc::LayerTreeImpl& tree) {
  if (!tree.IsActiveTree() || !tree.local_surface_id_from_parent().is_valid()) {
    return;
  }
  auto commit = Capture(tree);
  auto& queue = Queue();
  base::AutoLock lock(queue.lock);
  auto slot = std::ranges::find(
      queue.pending, commit.surface.embed_token(),
      [](const Commit& item) { return item.surface.embed_token(); });
  if (slot != queue.pending.end()) {
    if (slot->surface == commit.surface &&
        slot->paint.document == commit.paint.document &&
        slot->paint.generation == commit.paint.generation) {
      commit.fence = std::max(commit.fence, slot->fence);
    }
    *slot = std::move(commit);
  } else {
    if (queue.pending.size() == 32) {
      queue.pending.pop_front();
    }
    queue.pending.push_back(std::move(commit));
  }
  if (!queue.running) {
    queue.running = true;
    queue.worker->PostTask(FROM_HERE, base::BindOnce(&EncodeLatest));
  }
}

}  // namespace

std::string EncodePictureForTesting(const cc::DisplayItemList& display,
                                    const SkRRect* mask,
                                    std::optional<gfx::Rect> footprint,
                                    const cc::PaintImage* animation,
                                    size_t index,
                                    const base::UnguessableToken* document) {
  const gfx::Rect bounds(96, 96);
  if (footprint && (mask || !bounds.Contains(*footprint))) {
    return R"({"error":"unsupported"})";
  }
  Commit commit{{}, 1, bounds, SK_ColorWHITE, {}};
  if (document) {
    commit.display = true;
    commit.paint.document = *document;
  }
  Layer picture{1,
                1,
                gfx::Transform(),
                bounds,
                bounds.size(),
                SK_ColorTRANSPARENT,
                &display,
                bounds,
                {}};
  if (animation &&
      !CaptureFrame(commit.frames, picture.id, *animation, index)) {
    return R"({"error":"unsupported"})";
  }
  picture.isolated_picture = !mask;
  if (mask) {
    picture.mask = *mask;
  }
  commit.layers.push_back(std::move(picture));
  return Encoder(footprint).Encode(commit);
}

std::string EncodeBandForTesting(const cc::DisplayItemList& display,
                                 gfx::Size viewport,
                                 std::optional<ScrollBand>& band,
                                 bool visible_only) {
  Commit commit{{}, 1, gfx::Rect(viewport), SK_ColorWHITE, {}};
  if (!visible_only) {
    commit.band = band;
  }
  gfx::Transform transform;
  transform.Translate(0, -band->y);
  commit.layers.push_back(
      {band->mover - 1,
       1,
       transform,
       commit.viewport,
       gfx::Size(viewport.width(), viewport.height() + band->max),
       SK_ColorTRANSPARENT,
       &display,
       gfx::Rect(0, band->y, viewport.width(), viewport.height()),
       {}});
  auto json = EncodeWithFallback(commit);
  band = commit.band;
  return json;
}

class Control final : public mojom::ExportControl {
 public:
  void Fence(const viz::LocalSurfaceId& surface,
             const base::UnguessableToken& document,
             uint64_t fence) override {
    cc::FenceExport(surface, document, fence);
  }
  mojo::Receiver<mojom::ExportControl> receiver{this};
};

void StartExport(mojo::PendingRemote<mojom::PageExport> remote) {
  static_assert(mojom::kSegmentVideo == media::kSegmentVideo);
  Queue().sink.Bind(std::move(remote),
                    base::SequencedTaskRunner::GetCurrentDefault());
  static base::NoDestructor<Control> control;
  Queue().sink->Register(control->receiver.BindNewPipeAndPassRemote());
  media::SetSegmentObserver(
      [](const media::SegmentInput& input,
         const base::UnguessableToken& attachment, int index) {
        Queue().sink->SegmentAppend(input.frame, input.document, attachment,
                                    index, input.request,
                                    static_cast<int>(input.snapshot.size()));
      },
      [](const media::SegmentHistory& history, int player, int layer,
         base::OnceCallback<void(bool)> reply) {
        const bool start = !!reply;
        if (!start) {
          reply = base::BindOnce([](bool) {});
        }
        Queue().sink->SegmentOutput(history.frame(), history.document(),
                                    history.attachment(), player, layer, start,
                                    std::move(reply));
      });
  cc::InstallLayerTreeExport(&Enqueue, &EnqueueAudio);
}

}  // namespace gallium
