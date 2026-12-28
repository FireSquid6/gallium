// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXPORT_H_
#define GALLIUM_SERVER_EXPORT_H_

#include <set>
#include <string>

#include "gallium/protocol/scroll.h"
#include "gallium/server/export.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/gfx/geometry/rect.h"

class SkRRect;

namespace cc {
class DisplayItemList;
class PaintImage;
struct ScrollNode;
class TransformTree;
}  // namespace cc

namespace gallium {
void StartExport(mojo::PendingRemote<mojom::PageExport> remote);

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
    size_t index = 0);
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXPORT_H_
