// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_COMPOSE_H_
#define GALLIUM_SERVER_COMPOSE_H_

#include <map>
#include <memory>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "ui/gfx/geometry/point_f.h"

namespace gallium {
struct Frame {
  int source;
  base::DictValue state;
  // Only the encoder's exact unsupported response, never a validation failure.
  bool explicitly_unsupported = false;
};

inline constexpr int kMaxFrameHops = 2;

// Browser-owned edges, never serialized into Frame::state.
struct ChildFrame {
  viz::SurfaceId parent;
  raw_ptr<const Frame> frame;
  base::flat_map<int, viz::SurfaceId> slots;
  int width = 0;
  int height = 0;
};

struct InputSlot {
  viz::SurfaceId parent;
  base::ListValue geometry;
  bool ready;
  bool operator==(const InputSlot&) const = default;
};
using InputSlots = std::map<viz::SurfaceId, InputSlot>;

// Blink decides stacking and pointer-events; the approved slot bounds its
// answer.
bool AllowsHit(const InputSlots& slots,
               const viz::SurfaceId& parent,
               const viz::SurfaceId& target,
               gfx::PointF point,
               gfx::PointF local);

bool ValidViewport(const base::DictValue& value);
bool ValidCapture(const base::DictValue& state, size_t bytes);
std::shared_ptr<const Frame> ParseCapture(int source,
                                          std::string_view json,
                                          size_t slots,
                                          int& video_layer);
std::shared_ptr<const Frame> Unsupported();
std::shared_ptr<const Frame> Compose(
    const viz::SurfaceId& root_surface,
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, ChildFrame>& children,
    InputSlots* approved = nullptr);
}  // namespace gallium

#endif  // GALLIUM_SERVER_COMPOSE_H_
