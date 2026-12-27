// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_GALLIUM_IMAGE_RETRY_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_GALLIUM_IMAGE_RETRY_H_

#include "cc/paint/paint_image.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {
class Element;
class HTMLImageElement;
class ImageResourceContent;

scoped_refptr<cc::GalliumImageHint> GalliumHintForDraw(HTMLImageElement&,
                                                       ImageResourceContent&,
                                                       const gfx::RectF&,
                                                       const gfx::Rect&);
void CancelGalliumImageRetry(Element&);
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LOADER_GALLIUM_IMAGE_RETRY_H_
