// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_IMAGE_PAINTER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_IMAGE_PAINTER_H_

#include <optional>

#include "base/functional/function_ref.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace cc {
class DrawImageRectOp;
class GalliumImageHint;
}

namespace gfx {
class RectF;
}
namespace blink {

class Document;
class GraphicsContext;
class HTMLImageElement;
class ImageResource;
class ImageResourceContent;
struct ImageNodeAnimationInfo;
class Image;
class Node;
class StyleImage;
class LocalFrame;
class LayoutImage;
struct PaintInfo;
struct PhysicalRect;

class ImagePainter {
  STACK_ALLOCATED();

 public:
  ImagePainter(const LayoutImage& layout_image) : layout_image_(layout_image) {}

  void Paint(const PaintInfo&);
  // Borrowed only during the owning fresh draw. Not browser load or visibility
  // proof. Production binds only an immutable renderer-side observation.
  class StaticDraw {
    STACK_ALLOCATED();

   public:
    StaticDraw(const StaticDraw&) = delete;
    StaticDraw& operator=(const StaticDraw&) = delete;

    const Document& document;
    const LocalFrame& frame;
    const HTMLImageElement& element;
    const ImageResource& resource;
    const cc::DrawImageRectOp& op;

   private:
    friend class ImagePainter;
    StaticDraw(const Document&,
               const LocalFrame&,
               const HTMLImageElement&,
               const ImageResource&,
               const cc::DrawImageRectOp&);
  };
  static void ObserveReadable(Node&,
                              ImageResourceContent*,
                              Image&,
                              const gfx::RectF& src,
                              const gfx::RectF& dst,
                              ImageNodeAnimationInfo&,
                              bool html_image = false);
  static void ObserveBackground(Node&,
                                GraphicsContext&,
                                StyleImage&,
                                Image&,
                                const gfx::RectF& src,
                                const gfx::RectF& dst,
                                const cc::GalliumImageHint& marker);
  using DrawVisitor = base::FunctionRef<void(const StaticDraw&)>;
  void PaintReplaced(const PaintInfo&,
                     const PhysicalOffset& paint_offset,
                     std::optional<DrawVisitor> = std::nullopt);

  // Paint the image into |destRect|, after clipping by |contentRect|. Both
  // |destRect| and |contentRect| should be in local coordinates plus the paint
  // offset.
  void PaintIntoRect(GraphicsContext&,
                     const PhysicalRect& dest_rect,
                     const PhysicalRect& content_rect);

 private:
  class Observation;
  void PaintAreaElementFocusRing(const PaintInfo&);

  const LayoutImage& layout_image_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_IMAGE_PAINTER_H_
