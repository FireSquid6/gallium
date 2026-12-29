// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_PAINT_GALLIUM_DRAW_H_
#define CC_PAINT_GALLIUM_DRAW_H_

#include "base/unguessable_token.h"
#include "cc/paint/paint_image.h"
#include "third_party/skia/include/core/SkRect.h"

namespace cc {
// Renderer-local. The marker is unique to the draw, not the PaintImage cache.
// It contains no readable substitute. Only the export encoder consumes it.
struct GalliumDraw {
  base::UnguessableToken document;
  int request;
  int bytes;
  PaintImage::FrameKey frame;
  SkRect src, dst;
  // Keep the original generator alive for an identity check at active paint.
  PaintImage original = {};
  bool cors = false;
};
CC_PAINT_EXPORT void BindGalliumDraw(const GalliumImageHint& marker,
                                     GalliumDraw draw);
CC_PAINT_EXPORT std::optional<GalliumDraw> FindGalliumDraw(
    const GalliumImageHint& marker);
}  // namespace cc
#endif  // CC_PAINT_GALLIUM_DRAW_H_
