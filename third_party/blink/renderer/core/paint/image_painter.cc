// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/image_painter.h"

#include "cc/paint/gallium_draw.h"
#include "cc/paint/paint_op.h"
#include "cc/trees/layer_tree_export.h"
#include "third_party/blink/renderer/core/animation/css/css_image_animations.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/layout/adjust_for_absolute_zoom.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/layout/layout_replaced.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/gallium_image_retry.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/box_painter.h"
#include "third_party/blink/renderer/core/paint/outline_painter.h"
#include "third_party/blink/renderer/core/paint/paint_auto_dark_mode.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/paint/scoped_paint_state.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_detector.h"
#include "third_party/blink/renderer/platform/geometry/path.h"
#include "third_party/blink/renderer/platform/geometry/path_builder.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/image_node_animation_info.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item_cache_skipper.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_recorder.h"
#include "third_party/blink/renderer/platform/graphics/scoped_image_rendering_settings.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace blink {
namespace {

ReportPaintTiming ComputeReportPaintTiming(
    const LayoutImage& layout_image,
    const Image& image,
    const ImageResourceContent* image_content,
    const GraphicsContext& context,
    const gfx::Rect& image_border) {
  // Returns `ReportPaintTiming::kDoNotReport` since we expect all images to be
  // contentful and non-generated.
  if (!image_content) {
    return ReportPaintTiming::kDoNotReport;
  }
  PaintTimingDetector::NotifyImagePaint(
      layout_image, image.Size(), *image_content,
      context.GetPaintController().CurrentPaintChunkProperties(), image_border);
  return ReportPaintTiming::kReport;
}

bool SimpleImageProperties(const LayoutBox& layout,
                           const PaintController& controller,
                           const gfx::Rect& dst,
                           const PhysicalRect* thumbnail = nullptr) {
  const auto& fragment = layout.FirstFragment();
  const auto& state = controller.CurrentPaintChunkProperties();
  const auto& view = layout.GetDocument().GetLayoutView()->FirstFragment();
  if (!view.HasLocalBorderBoxProperties()) {
    return false;
  }
  const auto root = view.ContentsProperties();
  if (layout.PhysicalFragmentCount() != 1 ||
      layout.PhysicalContentBoxRect() + fragment.PaintOffset() !=
          (thumbnail ? *thumbnail : PhysicalRect(dst)) ||
      (fragment.HasLocalBorderBoxProperties() &&
       state != fragment.ContentsProperties()) ||
      &state.Effect() != &root.Effect() ||
      &state.Transform() != &root.Transform()) {
    return false;
  }
  if (thumbnail) {
    // The layout box and its pixel-snapped draw must each be fully clipped in.
    const auto& clip = state.Clip().Unalias();
    return &clip == &state.Clip() && clip.Parent() == &root.Clip() &&
           &clip.LocalTransformSpace() == &root.Transform() &&
           !clip.ClipPath() && !clip.PixelMovingFilter() &&
           !clip.IsForCompositeClipPathAnimation() &&
           !clip.PaintClipRect().IsRounded() &&
           clip.PreciseLayoutClipRect().IsTight() &&
           clip.PaintClipRect().Rect().Contains(gfx::RectF(dst)) &&
           clip.PreciseLayoutClipRect().Rect().Contains(gfx::RectF(*thumbnail));
  }
  if (&state.Clip() == &root.Clip()) {
    return true;
  }
  // Replaced content can have its own overflow clip even at natural size.
  const auto* properties = fragment.PaintProperties();
  const auto* clip = properties ? properties->OverflowClip() : nullptr;
  return clip && clip == &state.Clip() && clip->Parent() == &root.Clip() &&
         &clip->LocalTransformSpace() == &root.Transform() &&
         !clip->ClipPath() && !clip->PixelMovingFilter() &&
         !clip->IsForCompositeClipPathAnimation() &&
         !clip->PaintClipRect().IsRounded() &&
         clip->PaintClipRect().Rect() == gfx::RectF(dst) &&
         clip->PreciseLayoutClipRect().Rect() == gfx::RectF(dst);
}

bool SimpleImageDraw(const cc::DrawImageRectOp& draw, const gfx::Rect& dst) {
  const auto& flags = draw.flags;
  return draw.IsValid() &&
         draw.src == SkRect::MakeWH(draw.image.width(), draw.image.height()) &&
         draw.dst == gfx::RectFToSkRect(gfx::RectF(dst)) &&
         draw.constraint == SkCanvas::kStrict_SrcRectConstraint &&
         (draw.sampling == SkSamplingOptions(SkFilterMode::kNearest) ||
          draw.sampling == SkSamplingOptions(SkFilterMode::kLinear) ||
          draw.sampling == SkSamplingOptions(SkFilterMode::kLinear,
                                             SkMipmapMode::kLinear)) &&
         flags.getAlphaf() == 1 &&
         flags.getBlendMode() == SkBlendMode::kSrcOver && !flags.getShader() &&
         !flags.getLooper() && !flags.getImageFilter() &&
         !flags.getColorFilter() && !flags.getPathEffect() &&
         !flags.useDarkModeForImage();
}

const ImageResource* SelectedResource(HTMLImageElement& element,
                                      ImageResourceContent& content) {
  const auto* resource = CurrentGalliumImageResource(element, content);
  if (!resource || !resource->IsLoaded() || resource->ErrorOccurred() ||
      !resource->EncodedSize() || resource->EncodedSize() > 512 * 1024 ||
      (content.GetResponse().MimeType() != "image/jpeg" &&
       content.GetResponse().MimeType() != "image/webp")) {
    return nullptr;
  }
  const Document& document = element.GetDocument();
  const auto* origin = document.GetExecutionContext()->GetSecurityOrigin();
  const KURL& url = content.Url();
  if (!document.Url().ProtocolIsInHttpFamily() ||
      !url.ProtocolIsInHttpFamily() || origin->IsOpaque() ||
      origin->CanRequest(url) || url.GetString().length() > 2048 ||
      !url.User().empty() || !url.Pass().empty() ||
      url.HasFragmentIdentifier() ||
      document.CompleteURL(element.ImageSourceURL()) != url) {
    return nullptr;
  }
  return resource;
}

bool MatchesCurrentFrame(BitmapImage& bitmap,
                         const cc::PaintImage& image,
                         bool webp = false) {
  if (!image || !image.is_read_back_disallowed() ||
      (image.gallium_hint && image.gallium_hint->image) ||
      !image.IsLazyGenerated() || image.IsTextureBacked() ||
      image.IsDeferredPaintRecord() || image.is_multipart() ||
      image.HasGainmapInfo() || image.GetSkImageInfo().bytesPerPixel() != 4 ||
      image.completion_state() != cc::PaintImage::CompletionState::kDone ||
      image.animation_type() != cc::PaintImage::AnimationType::kStatic ||
      !image.GetImageHeaderMetadata() ||
      image.GetImageHeaderMetadata()->image_type !=
          (webp ? cc::ImageType::kWEBP : cc::ImageType::kJPEG) ||
      image.FrameCount() != 1 || image.stable_id() != bitmap.paint_image_id()) {
    return false;
  }
  // DecodingImageGenerator owns the metadata. Compare the live generator too,
  // not just the stable image id (which survives updates).
  const auto current = bitmap.PaintImageForCurrentFrame();
  return current &&
         current.GetImageHeaderMetadata() == image.GetImageHeaderMetadata() &&
         current.GetKeyForFrame(0) == image.GetKeyForFrame(0);
}

void BindDraw(const Document& document,
              const ImageResource& resource,
              const cc::PaintImage& image,
              SkRect src,
              SkRect dst,
              const cc::GalliumImageHint& marker) {
  const auto& response = resource.GetResponse();
  if (resource.IsLoaded() && !resource.ErrorOccurred() &&
      (response.MimeType() == "image/jpeg" ||
       (response.MimeType() == "image/webp" &&
        image.GetImageHeaderMetadata()->image_type == cc::ImageType::kWEBP)) &&
      response.RequestId() >= 0 && resource.EncodedSize() &&
      resource.EncodedSize() <= 512 * 1024) {
    cc::BindGalliumDraw(marker, {document.Token().value(), response.RequestId(),
                                 static_cast<int>(resource.EncodedSize()),
                                 image.GetKeyForFrame(0), src, dst});
  }
}

void ObserveImage(const ImagePainter::StaticDraw& draw) {
  const auto& op = draw.op;
  if (op.image.gallium_hint) {
    BindDraw(draw.document, draw.resource, op.image, op.src, op.dst,
             *op.image.gallium_hint);
  }
}
}  // namespace

void ImagePainter::ObserveReadable(Node& node,
                                   ImageResourceContent* content,
                                   Image& image,
                                   const gfx::RectF& src,
                                   const gfx::RectF& dst,
                                   ImageNodeAnimationInfo& animation,
                                   bool html_image) {
  if (!cc::GetLayerTreeExport() || animation.gallium_hint || !content ||
      !content->IsCorsSameOrigin() || !content->IsLoaded() ||
      content->ErrorOccurred() || content->GetImage() != &image ||
      !node.isConnected() || !node.GetLayoutObject()) {
    return;
  }
  auto& document = node.GetDocument();
  auto* bitmap = DynamicTo<BitmapImage>(image);
  if (!document.IsActive() || !document.IsInOutermostMainFrame() || !bitmap ||
      !bitmap->IsAllDataReceived() || !bitmap->FirstFrameIsComplete() ||
      !bitmap->HasDefaultOrientation() ||
      bitmap->Size() != bitmap->DensityCorrectedSize()) {
    return;
  }

  // The fetcher indexes by URL, but only the exact selected content can bind.
  const auto& url = content->Url();
  auto* resource =
      DynamicTo<ImageResource>(document.Fetcher()->CachedResource(url));
  if (!resource || resource->GetContent() != content || !resource->IsLoaded() ||
      resource->ErrorOccurred() || resource->RedirectChainSize() ||
      resource->IsCacheValidator() || resource->HasSuccessfulRevalidation() ||
      !resource->EncodedSize() || resource->EncodedSize() > 4 * 1024 * 1024 ||
      !url.ProtocolIsInHttpFamily() || content->IsAutomaticUpgrade()) {
    return;
  }
  const auto& request = resource->GetResourceRequest();
  const auto& response = resource->GetResponse();
  const bool cors =
      response.GetType() == network::mojom::FetchResponseType::kCors;
  const auto* origin = document.GetExecutionContext()->GetSecurityOrigin();
  if ((!cors &&
       response.GetType() != network::mojom::FetchResponseType::kBasic) ||
      origin->IsOpaque() || origin->CanRequest(url) == cors ||
      !request.RequestorOrigin() ||
      !request.RequestorOrigin()->IsSameOriginWith(origin) ||
      request.GetRequestDestination() !=
          network::mojom::RequestDestination::kImage ||
      request.GetWebBundleTokenParams() || response.RequestId() < 0 ||
      response.HttpStatusCode() != 200 ||
      response.WasFetchedViaServiceWorker() ||
      response.FromSyntheticResponse() || !response.NetworkAccessed() ||
      response.WasCached() || response.ResponseUrl() != url) {
    return;
  }
  auto current = bitmap->PaintImageForCurrentFrame();
  if (!current || current.gallium_hint || current.is_read_back_disallowed() ||
      !current.IsLazyGenerated() || !current.GetImageHeaderMetadata() ||
      current.completion_state() != cc::PaintImage::CompletionState::kDone) {
    return;
  }
  const auto type = current.GetImageHeaderMetadata()->image_type;
  if (current.animation_type() == cc::PaintImage::AnimationType::kAnimated) {
    if (!html_image || cors || current.FrameCount() < 2 ||
        type != cc::ImageType::kGIF || response.MimeType() != "image/gif") {
      return;
    }
  } else if (bitmap->MaybeAnimated() || current.FrameCount() != 1 ||
             current.animation_type() !=
                 cc::PaintImage::AnimationType::kStatic ||
             !((type == cc::ImageType::kPNG &&
                response.MimeType() == "image/png") ||
               (type == cc::ImageType::kJPEG &&
                response.MimeType() == "image/jpeg") ||
               (type == cc::ImageType::kWEBP &&
                response.MimeType() == "image/webp"))) {
    return;
  }
  animation.gallium_hint =
      base::MakeRefCounted<cc::GalliumImageHint>(cc::PaintImage());
  cc::BindGalliumDraw(*animation.gallium_hint,
                      {document.Token().value(), response.RequestId(),
                       static_cast<int>(resource->EncodedSize()),
                       current.GetKeyForFrame(0), gfx::RectFToSkRect(src),
                       gfx::RectFToSkRect(dst), std::move(current), cors});
}

void ImagePainter::ObserveBackground(Node& node,
                                     GraphicsContext& context,
                                     StyleImage& style,
                                     Image& image,
                                     const gfx::RectF& src,
                                     const gfx::RectF& dst,
                                     const cc::GalliumImageHint& marker) {
  auto& document = node.GetDocument();
  auto* layout = DynamicTo<LayoutBox>(node.GetLayoutObject());
  auto* content = style.CachedImage();
  auto* bitmap = DynamicTo<BitmapImage>(image);
  const auto& controller = context.GetPaintController();
  const auto rect = gfx::ToEnclosingRect(dst);
  if (!node.IsElementNode() || !node.isConnected() || !layout ||
      !document.GetLayoutView() || document.Printing() ||
      !style.IsImageResource() || !content || content->GetImage() != &image ||
      !bitmap || controller.CurrentEffectivelyInvisible() ||
      controller.IsSkippingCache() || controller.CurrentFragment() ||
      !SimpleImageProperties(*layout, controller, rect) ||
      gfx::RectF(rect) != dst || !bitmap->IsAllDataReceived() ||
      !bitmap->FirstFrameIsComplete() || !bitmap->HasDefaultOrientation() ||
      bitmap->MaybeAnimated() ||
      bitmap->Size() != bitmap->DensityCorrectedSize()) {
    return;
  }
  auto* resource = CurrentGalliumImageResource(document, *content);
  const auto current = bitmap->PaintImageForCurrentFrame();
  if (resource && MatchesCurrentFrame(*bitmap, current)) {
    BindDraw(document, *resource, current, gfx::RectFToSkRect(src),
             gfx::RectFToSkRect(dst), marker);
  }
}

ImagePainter::StaticDraw::StaticDraw(const Document& document,
                                     const LocalFrame& frame,
                                     const HTMLImageElement& element,
                                     const ImageResource& resource,
                                     const cc::DrawImageRectOp& op)
    : document(document),
      frame(frame),
      element(element),
      resource(resource),
      op(op) {}

class ImagePainter::Observation final : public DrawingRecorder::Observer {
  STACK_ALLOCATED();

 public:
  Observation(const LayoutImage& layout,
              const PaintInfo& info,
              const PhysicalRect& rect,
              DrawVisitor visitor)
      : layout_(layout), info_(info), rect_(rect), visitor_(visitor) {}

  void DidRecord(const PaintRecord& record) override {
    if (record.size() != 1 || record.is_read_back_disallowed() ||
        !record.has_read_back_disallowed_content() ||
        record.GetFirstOp().GetType() != cc::DrawImageRectOp::kType ||
        layout_.IsGeneratedContent() ||
        layout_.Style().Visibility() != EVisibility::kVisible ||
        info_.phase != PaintPhase::kForeground ||
        info_.GetPaintFlags() != PaintFlag::kNoFlag ||
        info_.context.NeedsDOMNodeId()) {
      return;
    }
    auto* element = DynamicTo<HTMLImageElement>(layout_.GetNode());
    auto* content = layout_.CachedImage();
    if (!element || !element->IsPrimaryContent() ||
        element->GetLayoutObject() != &layout_ || !content) {
      return;
    }
    Document& document = element->GetDocument();
    LocalFrame* frame = document.GetFrame();
    const auto& controller = info_.context.GetPaintController();
    const gfx::Rect dst = ToPixelSnappedRect(rect_);
    const bool webp = content->GetResponse().MimeType() == "image/webp";
    if (!frame || frame->GetDocument() != &document || document.Printing() ||
        !document.IsInOutermostMainFrame() || !document.GetLayoutView() ||
        !document.View() || !document.View()->LayoutViewport() ||
        controller.IsSkippingCache() || controller.CurrentFragment() ||
        controller.CurrentEffectivelyInvisible() ||
        !SimpleImageProperties(layout_, controller, dst,
                               webp ? &rect_ : nullptr) ||
        dst.IsEmpty() || dst.width() > 512 || dst.height() > 512 ||
        PhysicalRect(dst).size != rect_.size ||
        (!webp && PhysicalRect(dst) != rect_) ||
        !info_.GetCullRect().Rect().Contains(dst) ||
        !document.View()
             ->LayoutViewport()
             ->VisibleContentRect(kExcludeScrollbars)
             .Contains(dst)) {
      return;
    }
    const auto* resource = SelectedResource(*element, *content);
    if (!resource) {
      return;
    }
    auto* bitmap = DynamicTo<BitmapImage>(content->GetImage());
    const auto& draw =
        static_cast<const cc::DrawImageRectOp&>(record.GetFirstOp());
    if (!bitmap || !bitmap->IsAllDataReceived() ||
        !bitmap->FirstFrameIsComplete() || !bitmap->HasDefaultOrientation() ||
        bitmap->width() > 512 || bitmap->height() > 512 ||
        (!webp && bitmap->Size() != dst.size() &&
         bitmap->Size() != gfx::Size(2 * dst.width(), 2 * dst.height())) ||
        bitmap->DensityCorrectedSize() != bitmap->Size() ||
        bitmap->MaybeAnimated() || bitmap->FrameCount() != 1 ||
        !SimpleImageDraw(draw, dst) ||
        !MatchesCurrentFrame(*bitmap, draw.image, webp)) {
      return;
    }
    visitor_(StaticDraw(document, *frame, *element, *resource, draw));
  }

 private:
  const LayoutImage& layout_;
  const PaintInfo& info_;
  const PhysicalRect& rect_;
  DrawVisitor visitor_;
};

void ImagePainter::Paint(const PaintInfo& paint_info) {
  layout_image_.LayoutReplaced::Paint(paint_info);

  if (paint_info.phase == PaintPhase::kOutline)
    PaintAreaElementFocusRing(paint_info);
}

void ImagePainter::PaintAreaElementFocusRing(const PaintInfo& paint_info) {
  Document& document = layout_image_.GetDocument();

  if (document.Printing() ||
      !document.GetFrame()->Selection().FrameIsFocusedAndActive())
    return;

  auto* area_element = DynamicTo<HTMLAreaElement>(document.FocusedElement());
  if (!area_element)
    return;

  if (area_element->ImageElement() != layout_image_.GetNode())
    return;

  // Don't paint or force style computation for <area> elements inside
  // a display-locked subtree.
  if (DisplayLockUtilities::IsDisplayLockedPreventingPaint(
          area_element, /*inclusive_check=*/true)) {
    return;
  }

  // We use EnsureComputedStyle() instead of GetComputedStyle() here because
  // <area> is used and its style applied even if it has display:none. The style
  // may still be null if the area_element is outside the flat tree.
  const ComputedStyle* area_element_style = area_element->EnsureComputedStyle();
  // If the outline is hidden we want to avoid drawing anything even if we
  // don't use the value directly.
  if (!area_element_style || !area_element_style->HasOutline()) {
    return;
  }

  ScopedPaintState paint_state(layout_image_, paint_info);
  const auto paint_offset = paint_state.PaintOffset();

  const Path path =
      area_element->GetPath(&layout_image_, gfx::Vector2dF(paint_offset));
  if (path.IsEmpty())
    return;

  if (DrawingRecorder::UseCachedDrawingIfPossible(
          paint_info.context, layout_image_, DisplayItem::kImageAreaFocusRing))
    return;

  BoxDrawingRecorder recorder(paint_info.context, layout_image_,
                              DisplayItem::kImageAreaFocusRing, paint_offset);

  // FIXME: Clip path instead of context when Skia pathops is ready.
  // https://crbug.com/251206

  paint_info.context.Save();
  PhysicalRect focus_rect = layout_image_.PhysicalContentBoxRect();
  focus_rect.Move(paint_offset);
  paint_info.context.Clip(ToPixelSnappedRect(focus_rect));
  const auto& outline_color_property = GetCSSPropertyOutlineColor();
  const Color outline_color =
      paint_info.IsReadBackAllowedRendering()
          ? outline_color_property.ColorIncludingFallback(
                /*visited_link=*/false, *area_element_style,
                /*is_current_color=*/nullptr)
          : area_element_style->VisitedDependentColor(outline_color_property);
  OutlinePainter::PaintFocusRingPath(paint_info.context, path,
                                     *area_element_style, outline_color);
  paint_info.context.Restore();
}

void ImagePainter::PaintReplaced(const PaintInfo& paint_info,
                                 const PhysicalOffset& paint_offset,
                                 std::optional<DrawVisitor> visitor) {
  const PhysicalRect content_rect =
      layout_image_.PhysicalContentBoxRect() + paint_offset;
  bool has_image = layout_image_.ImageResource()->HasImage();
  if (has_image) {
    if (content_rect.IsEmpty()) {
      return;
    }
    if (paint_info.IsReadBackAllowedRendering() &&
        !layout_image_.ImageResource()->IsCorsSameOrigin()) {
      return;
    }
  } else {
    if (paint_info.phase == PaintPhase::kSelectionDragImage)
      return;
    if (content_rect.size.width <= 2 || content_rect.size.height <= 2) {
      return;
    }
  }

  const PhysicalRect paint_rect =
      layout_image_.ReplacedContentRect() + paint_offset;

  // If |overflow| is supported for replaced elements, paint the complete image
  // and the painting will be clipped based on overflow value by clip paint
  // property nodes.
  PhysicalRect visual_rect =
      layout_image_.ClipsToContentBox() ? content_rect : paint_rect;

  // As an optimization for SVG sprite sheets, an image may use the cull rect
  // when generating the display item, which optimizes the following scenario:
  //   <div style="overflow: hidden; pos: rel; width: ..px; height: ..px;">
  //     <img src="spritesheet.svg" style="pos: abs; top: -..px; left: -..px;">
  // The bitmap image codepath does not support subrect decoding and vetoes some
  // optimizations if subrects are used to avoid bleeding (see:
  // https://crbug.com/1404998#c12), so we limit this optimization to SVG.
  if (layout_image_.CachedImage() &&
      layout_image_.CachedImage()->GetImage()->IsSVGImage()) {
    const gfx::Rect& cull_rect(paint_info.GetCullRect().Rect());
    // Depending on the cull rect requires that we invalidate when the cull rect
    // changes (see call to `UpdatePaintedRect`), which could do additional
    // invalidations following scroll updates. To avoid this, we only consider
    // "sprite sheet" cull rects which are fully contained in the visual rect.
    // `ToEnclosingRect` is used to ensure `visual_rect` will contain even if
    // `cull_rect` was rounded.
    if (ToEnclosingRect(visual_rect).Contains(cull_rect)) {
      visual_rect.Intersect(PhysicalRect(cull_rect));
    }
  }
  layout_image_.GetMutableForPainting().UpdatePaintedRect(visual_rect);

  GraphicsContext& context = paint_info.context;
  if (DrawingRecorder::UseCachedDrawingIfPossible(context, layout_image_,
                                                  paint_info.phase)) {
    return;
  }

  // Disable cache in under-invalidation checking mode for animated image
  // because it may change before it's actually invalidated.
  std::optional<DisplayItemCacheSkipper> cache_skipper;
  if (RuntimeEnabledFeatures::PaintUnderInvalidationCheckingEnabled() &&
      layout_image_.ImageResource() &&
      layout_image_.ImageResource()->MaybeAnimated()) {
    cache_skipper.emplace(context);
  }

  if (!has_image) {
    // Draw an outline rect where the image should be.
    BoxDrawingRecorder recorder(context, layout_image_, paint_info.phase,
                                paint_offset);
    context.SetStrokeColor(Color::kLightGray);
    context.SetStrokeThickness(1);
    gfx::RectF outline_rect(ToPixelSnappedRect(content_rect));
    outline_rect.Inset(0.5f);
    context.StrokeRect(outline_rect,
                       PaintAutoDarkMode(layout_image_.Style(),
                                         DarkModeFilter::ElementRole::kBorder));
    return;
  }

  std::optional<Observation> observation;
  DrawingRecorder recorder(context, layout_image_, paint_info.phase,
                           ToEnclosingRect(visual_rect));
  if (!visitor && cc::GetLayerTreeExport()) {
    visitor.emplace(ObserveImage);
  }
  if (visitor && paint_rect == content_rect) {
    recorder.Observe(
        observation.emplace(layout_image_, paint_info, paint_rect, *visitor));
  }
  PaintIntoRect(context, paint_rect, visual_rect);
}

void ImagePainter::PaintIntoRect(GraphicsContext& context,
                                 const PhysicalRect& dest_rect,
                                 const PhysicalRect& content_rect) {
  const LayoutImageResource& image_resource = *layout_image_.ImageResource();
  if (!image_resource.HasImage() || image_resource.ErrorOccurred())
    return;  // FIXME: should we just ASSERT these conditions? (audit all
             // callers).

  gfx::Rect pixel_snapped_dest_rect = ToPixelSnappedRect(dest_rect);
  if (pixel_snapped_dest_rect.IsEmpty())
    return;

  scoped_refptr<Image> image =
      image_resource.GetImage(gfx::SizeF(dest_rect.size));
  if (!image || image->IsNull()) {
    // Only Blink knows the reserved box before a generator exists.
    if (cc::GetLayerTreeExport() && image_resource.CachedImage() &&
        image_resource.CachedImage()->IsLoading() &&
        IsA<HTMLImageElement>(layout_image_.GetNode())) {
      pixel_snapped_dest_rect.Intersect(ToPixelSnappedRect(content_rect));
      context.FillRect(gfx::RectF(pixel_snapped_dest_rect), Color::kLightGray,
                       AutoDarkMode::Disabled());
    }
    return;
  }

  // Get the oriented source rect in order to correctly clip. We check the
  // default orientation first to avoid expensive transform operations.
  auto respect_orientation = image->HasDefaultOrientation()
                                 ? kDoNotRespectImageOrientation
                                 : image_resource.ImageOrientation();
  gfx::RectF src_rect(image->SizeAsFloat(respect_orientation));

  // If the content rect requires clipping, adjust |srcRect| and
  // |pixelSnappedDestRect| over using a clip.
  if (!content_rect.Contains(dest_rect)) {
    gfx::Rect pixel_snapped_content_rect = ToPixelSnappedRect(content_rect);
    pixel_snapped_content_rect.Intersect(pixel_snapped_dest_rect);
    if (pixel_snapped_content_rect.IsEmpty())
      return;
    src_rect = gfx::MapRect(gfx::RectF(pixel_snapped_content_rect),
                            gfx::RectF(pixel_snapped_dest_rect), src_rect);
    pixel_snapped_dest_rect = pixel_snapped_content_rect;
  }

  // Undo the image orientation in the source rect because subsequent code
  // expects the source rect in unoriented image space.
  if (respect_orientation == kRespectImageOrientation) {
    src_rect = image->CorrectSrcRectForImageOrientation(
        image->SizeAsFloat(respect_orientation), src_rect);
  }

  DEVTOOLS_TIMELINE_TRACE_EVENT_WITH_CATEGORIES(
      TRACE_DISABLED_BY_DEFAULT("devtools.timeline"), "PaintImage",
      inspector_paint_image_event::Data, layout_image_, src_rect,
      gfx::RectF(dest_rect));

  ScopedImageRenderingSettings image_rendering_settings_scope(
      context, layout_image_.Style().GetInterpolationQuality(),
      layout_image_.Style().GetDynamicRangeLimit());

  Node* node = layout_image_.GetNode();
  auto* image_element = DynamicTo<HTMLImageElement>(node);
  Image::ImageDecodingMode decode_mode =
      image_element
          ? image_element->GetDecodingModeForPainting(image->paint_image_id())
          : Image::kUnspecifiedDecode;

  auto image_auto_dark_mode = ImageClassifierHelper::GetImageAutoDarkMode(
      *layout_image_.GetFrame(), layout_image_.Style(),
      gfx::RectF(pixel_snapped_dest_rect), src_rect);

  // At this point we have all the necessary information to report paint
  // timing data. Do so now in order to mark the resulting PaintImage as
  // an LCP candidate.
  ImageResourceContent* image_content = image_resource.CachedImage();
  ImageNodeAnimationInfo image_animation =
      CSSImageAnimations::CreateImageNodeAnimationInfo(
          node, image_content, layout_image_.Style().ImageAnimation());
  if (image_element && image_content &&
      image_content->GetImage() == image.get() &&
      image_element->GetLayoutObject() == &layout_image_) {
    image_animation.gallium_hint = GalliumHintForDraw(
        *image_element, *image_content, src_rect, pixel_snapped_dest_rect);
    if (image_element->CachedImage() == image_content &&
        image_element->complete()) {
      ObserveReadable(*image_element, image_content, *image, src_rect,
                      gfx::RectF(pixel_snapped_dest_rect), image_animation,
                      /*html_image=*/true);
    }
    if (cc::GetLayerTreeExport() && !image_animation.gallium_hint &&
        !image_content->IsCorsSameOrigin()) {
      image_animation.gallium_hint =
          base::MakeRefCounted<cc::GalliumImageHint>(cc::PaintImage());
    }
  }
  context.DrawImage(
      *image, decode_mode, image_auto_dark_mode,
      ComputeReportPaintTiming(layout_image_, *image, image_content, context,
                               pixel_snapped_dest_rect),
      gfx::RectF(pixel_snapped_dest_rect), &src_rect, SkBlendMode::kSrcOver,
      respect_orientation, Image::ImageClampingMode::kClampImageToSourceRect,
      &image_animation);
}

}  // namespace blink
