// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXPORT_H_
#define GALLIUM_SERVER_EXPORT_H_

#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "gallium/protocol/scroll.h"
#include "gallium/server/export.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/gfx/geometry/rect.h"

namespace base {
class UnguessableToken;
}

class SkRRect;
class SkPixmap;

namespace cc {
class DisplayItemList;
class PaintImage;
struct ScrollNode;
class TransformTree;
}  // namespace cc

namespace gallium {
void StartExport(mojo::PendingRemote<mojom::PageExport> remote);

std::optional<SkRect> BitmapGlyphDestination(
    const mojom::BitmapGlyphMetrics& metrics,
    int width,
    int height);
std::vector<uint8_t> SampleBitmapGlyph(const SkPixmap& pixels, SkRect dst);

// Full-image reduction only, less than 2:1 on both axes. Preserve the
// aspect ratio to within half a destination pixel on the shorter axis.
inline bool WebpThumbnail(gfx::Size src, gfx::Size dst) {
  if (dst.IsEmpty() || src.width() > 512 || src.height() > 512 ||
      dst.width() >= src.width() || dst.height() >= src.height() ||
      2 * dst.width() <= src.width() || 2 * dst.height() <= src.height()) {
    return false;
  }
  return 2 * std::abs(src.width() * dst.height() -
                      src.height() * dst.width()) <=
         std::max(src.width(), src.height());
}

bool FlatRoot(const cc::ScrollNode& outer,
              size_t scroll_nodes,
              bool scroll_handlers,
              bool wheel_handlers);
std::optional<bool> MovesWithRoot(const cc::TransformTree& transforms,
                                  int transform,
                                  int root_scroll);

// Only the certified root contents cull can authorize a band.
std::optional<ScrollBand> SelectBand(gfx::Size viewport,
                                     gfx::Rect painted,
                                     float offset,
                                     float maximum,
                                     int mover,
                                     std::optional<ScrollBand> prior);
std::string EncodeBandForTesting(const cc::DisplayItemList& display,
                                 gfx::Size viewport,
                                 std::optional<ScrollBand>& band,
                                 bool visible_only = false);

// Render targets in paint order; 0 denotes the root.
struct OpacityRuns {
  OpacityRuns();
  ~OpacityRuns();
  enum class Step { kRoot, kStart, kContinue, kReentry };
  Step Visit(int target);

 private:
  int active_ = 0;
  std::set<int> seen_;
};

// A supplied footprint exercises only isolated, already-readable static draws
// on the identity test picture. It is not a visibility or resource grant.
std::string EncodePictureForTesting(
    const cc::DisplayItemList& display,
    const SkRRect* mask = nullptr,
    std::optional<gfx::Rect> footprint = std::nullopt,
    const cc::PaintImage* animation = nullptr,
    size_t index = 0,
    const base::UnguessableToken* document = nullptr);
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXPORT_H_
