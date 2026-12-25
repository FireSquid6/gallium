// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include <climits>
#include <cmath>
#include <set>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"

namespace gallium {
namespace {
using List = base::ListValue;
using Dict = base::DictValue;

bool ValidPlacement(const List& geometry, const ChildFrame& child) {
  return child.width > 0 && child.width <= kMaxViewportDimension &&
         child.height > 0 && child.height <= kMaxViewportDimension &&
         geometry[10].GetIfInt() == child.width &&
         geometry[11].GetIfInt() == child.height &&
         geometry[4].GetDouble() * geometry[7].GetDouble() !=
             geometry[5].GetDouble() * geometry[6].GetDouble();
}

bool MarkMissing(Dict& slot, const ChildFrame& child) {
  if (!child.slots.empty()) {
    return false;
  }
  slot.FindList("ops")->Append(List()
                                   .Append("missing-frame")
                                   .Append(0)
                                   .Append(0)
                                   .Append(child.width)
                                   .Append(child.height));
  VLOG(1) << "gallium partial frame: "
          << (child.frame ? "unsupported" : "pending");
  return true;
}

bool AppendChild(Dict& slot, const Dict& child, bool& unavailable) {
  const auto& bounds = *slot.FindList("geometry");
  auto& ops = *slot.FindList("ops");
  if (bounds[10].GetIfInt() != child.FindInt("width") ||
      bounds[11].GetIfInt() != child.FindInt("height")) {
    return false;
  }
  for (const auto& id : *child.FindList("order")) {
    const auto& layer =
        *child.FindDict("layers")->FindDict(base::NumberToString(id.GetInt()));
    const auto& geometry = *layer.FindList("geometry");
    const auto& paint = *layer.FindList("ops");
    ops.Append(List().Append("save"));
    ops.Append(List()
                   .Append("clip")
                   .Append(geometry[0].Clone())
                   .Append(geometry[1].Clone())
                   .Append(geometry[2].Clone())
                   .Append(geometry[3].Clone())
                   .Append(true));
    auto matrix = List().Append("matrix");
    for (size_t index = 4; index < 10; ++index) {
      matrix.Append(geometry[index].Clone());
    }
    ops.Append(std::move(matrix));
    ops.Append(List()
                   .Append("clip")
                   .Append(0)
                   .Append(0)
                   .Append(geometry[10].Clone())
                   .Append(geometry[11].Clone())
                   .Append(true));
    ops.Append(List().Append("layer").Append(geometry[12].Clone()).Append(3));
    for (const auto& op : paint) {
      // These have already passed standalone replay, but cannot live inside
      // the browser's isolation group. Charge the entire tree before omission.
      const auto& name = op.GetList()[0];
      if (name == "missing-media") {
        unavailable = true;
        ops.Append(List()
                       .Append("missing-frame")
                       .Append(0)
                       .Append(0)
                       .Append(geometry[10].Clone())
                       .Append(geometry[11].Clone()));
      } else if (name == "budget-image" || name == "missing-glyph") {
        unavailable = true;
        auto marker = op.Clone();
        marker.GetList()[0] = base::Value("missing-frame");
        ops.Append(std::move(marker));
      } else {
        ops.Append(op.Clone());
      }
    }
    ops.Append(List().Append("restore"));
    ops.Append(List().Append("restore"));
  }
  return true;
}

struct Composition {
  raw_ref<const std::map<viz::SurfaceId, ChildFrame>> children;
  raw_ref<Dict> assets;
  std::set<viz::SurfaceId> used;
  InputSlots approved = {};
  size_t layers = 0;
  std::set<viz::SurfaceId> unavailable = {};

  bool Fill(Dict& state,
            const viz::SurfaceId& parent,
            const base::flat_map<int, viz::SurfaceId>& slots,
            int depth) {
    if (slots.size() > 128 || (depth == kMaxFrameHops && !slots.empty()) ||
        (layers += state.FindList("order")->size()) > 129) {
      return false;
    }
    for (const auto& [id, surface] : slots) {
      auto* slot = state.FindDict("layers")->FindDict(base::NumberToString(id));
      auto found = children->find(surface);
      if (!slot || !slot->FindList("ops")->empty() || !surface.is_valid() ||
          found == children->end() || found->second.parent != parent ||
          !ValidPlacement(*slot->FindList("geometry"), found->second) ||
          !used.insert(surface).second) {
        VLOG(1) << "gallium missing or invalid direct frame edge";
        return false;
      }
      const auto& child = found->second;
      bool ready = child.frame && !child.frame->explicitly_unsupported &&
                   !unavailable.contains(surface);
      approved.emplace(
          surface,
          InputSlot{parent, slot->FindList("geometry")->Clone(), ready});
      if (!ready) {
        if (!MarkMissing(*slot, child)) {
          return false;
        }
        continue;
      }
      if (!ValidCapture(child.frame->state, 0)) {
        return false;
      }
      auto nested = child.frame->state.Clone();
      bool omit = false;
      if (!Fill(nested, surface, child.slots, depth + 1) ||
          !AppendChild(*slot, nested, omit)) {
        return false;
      }
      if (omit) {
        unavailable.insert(surface);
      }
      for (auto [key, asset] : *nested.FindDict("assets")) {
        if (const auto* existing = assets->Find(key)) {
          if (*existing != asset) {
            return false;
          }
        } else {
          assets->Set(key, asset.Clone());
        }
      }
    }
    return true;
  }
};
}  // namespace

bool ValidViewport(const Dict& value) {
  int width = value.FindInt("width").value_or(0);
  int height = value.FindInt("height").value_or(0);
  return width > 0 && width <= kMaxViewportDimension && height > 0 &&
         height <= kMaxViewportDimension;
}

bool AllowsHit(const InputSlots& slots,
               const viz::SurfaceId& parent,
               const viz::SurfaceId& target,
               gfx::PointF point,
               gfx::PointF local) {
  bool allowed = parent == target && point == local;
  for (const auto& [surface, slot] : slots) {
    if (slot.parent != parent || (slot.ready && surface != target)) {
      continue;
    }
    const auto& bounds = slot.geometry;
    gfx::RectF clip(bounds[0].GetDouble(), bounds[1].GetDouble(),
                    bounds[2].GetDouble(), bounds[3].GetDouble());
    if (!clip.Contains(point)) {
      continue;
    }
    auto transform = gfx::Transform::Affine(
        bounds[4].GetDouble(), bounds[5].GetDouble(), bounds[6].GetDouble(),
        bounds[7].GetDouble(), bounds[8].GetDouble(), bounds[9].GetDouble());
    auto mapped = transform.InverseMapPoint(point);
    gfx::RectF viewport(0, 0, bounds[10].GetDouble(), bounds[11].GetDouble());
    if (!mapped) {
      return false;
    }
    if (!viewport.Contains(*mapped)) {
      continue;
    }
    if (!slot.ready) {
      return false;
    }
    allowed = bounds[12].GetDouble() > 0 && viewport.Contains(local) &&
              std::abs(mapped->x() - local.x()) < 1 &&
              std::abs(mapped->y() - local.y()) < 1;
  }
  return allowed;
}

bool ValidCapture(const Dict& state, size_t bytes) {
  return ValidatePaint(state, bytes, /*composed=*/false);
}

std::shared_ptr<const Frame> ParseCapture(int source,
                                          std::string_view json,
                                          size_t slots,
                                          int& video_layer) {
  if (source < 0 || json.empty() || json.size() > kCaptureLimit ||
      slots > 128) {
    return nullptr;
  }
  if (!slots && json == R"({"error":"unsupported"})") {
    // A later paint failure can invalidate a previously selected player.
    video_layer = 0;
    return std::make_shared<Frame>(source, Dict().Set("error", "unsupported"),
                                   true);
  }
  auto state = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 12);
  if (!state || !ValidCapture(*state, json.size()) ||
      (video_layer > 0 && (video_layer == INT_MAX ||
                           !state->FindDict("layers")->contains(
                               base::NumberToString(video_layer + 1))))) {
    return nullptr;
  }
  return std::make_shared<Frame>(source, std::move(*state));
}

std::shared_ptr<const Frame> Unsupported() {
  return std::make_shared<Frame>(0, Dict().Set("error", "unsupported"));
}

std::shared_ptr<const Frame> Compose(
    const viz::SurfaceId& root_surface,
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, ChildFrame>& children,
    InputSlots* approved) {
  if (approved) {
    approved->clear();
  }
  if (!root_surface.is_valid() || !ValidCapture(root.state, 0)) {
    return Unsupported();
  }
  std::set<viz::SurfaceId> omit;
  for (;;) {
    auto state = root.state.Clone();
    Composition composition{
        raw_ref(children), raw_ref(*state.FindDict("assets")), {root_surface}};
    composition.unavailable = omit;
    if (!composition.Fill(state, root_surface, slots, 0)) {
      return Unsupported();
    }
    auto json = base::WriteJson(state);
    if (!json || !ValidatePaint(state, json->size(), /*composed=*/true)) {
      VLOG(1) << "gallium unsupported frame composition or aggregate budget";
      return Unsupported();
    }
    if (omit.empty() && !composition.unavailable.empty()) {
      // Rebuild once without the unavailable children or any of their assets.
      omit = std::move(composition.unavailable);
      continue;
    }
    if (approved) {
      *approved = std::move(composition.approved);
    }
    return std::make_shared<Frame>(root.source, std::move(state));
  }
}
}  // namespace gallium
