// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "gallium/protocol/session.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"

namespace gallium {
namespace {
using List = base::ListValue;
using Dict = base::DictValue;

}  // namespace

bool ValidViewport(const Dict& value) {
  int width = value.FindInt("width").value_or(0);
  int height = value.FindInt("height").value_or(0);
  return width > 0 && width <= 2048 && height > 0 && height <= 2048;
}

bool ValidFrame(const Dict& state) {
  const auto* order = state.FindList("order");
  const auto* layers = state.FindDict("layers");
  if (!ValidViewport(state) || !state.FindDict("assets") || !order ||
      order->empty() || !layers || layers->size() > 129 ||
      order->size() != layers->size() || state.contains("error")) {
    return false;
  }
  std::set<int> seen;
  for (const auto& id : *order) {
    if (!id.is_int() || id.GetInt() <= 0 || !seen.insert(id.GetInt()).second) {
      return false;
    }
    auto* layer = layers->FindDict(base::NumberToString(id.GetInt()));
    if (!layer || layer->FindInt("id") != id.GetInt() ||
        !layer->FindList("ops") || !layer->FindList("geometry") ||
        layer->FindList("geometry")->size() != 13) {
      return false;
    }
    // Only the browser can attest that a frame slot is isolated.
    for (const auto& item : *layer->FindList("ops")) {
      const auto* op = item.GetIfList();
      if (op && !op->empty() && (*op)[0] == "missing-frame") {
        return false;
      }
    }
    for (const auto& value : *layer->FindList("geometry")) {
      if (!value.is_double() && !value.is_int()) {
        return false;
      }
    }
  }
  return true;
}

namespace {
// Check each renderer's stack independently before nesting its commands. A
// child restore must never pop the browser's clip or touch a sibling layer.
bool Balanced(const List& ops, bool opacity, size_t& groups) {
  int depth = 0;
  std::vector<int> layers;
  if (opacity) {
    layers.push_back(0);
    ++groups;
  }
  for (const auto& item : ops) {
    auto* op = item.GetIfList();
    if (!op || op->empty() || !(*op)[0].is_string()) {
      return false;
    }
    const auto& name = (*op)[0];
    if (name == "save" || name == "layer" || name == "invert" ||
        name == "luma") {
      if (++depth > 64) {
        return false;
      }
      if (name != "save") {
        layers.push_back(depth);
        ++groups;
        if (layers.size() > 8) {
          return false;
        }
      }
    } else if (name == "shadow") {
      ++groups;
    } else if (name == "restore") {
      if (!layers.empty() && layers.back() == depth) {
        layers.pop_back();
      }
      if (--depth < 0) {
        return false;
      }
    }
  }
  return depth == 0;
}

bool ValidPlacement(const List& geometry) {
  for (size_t index = 0; index < geometry.size(); ++index) {
    const double limit = index >= 4 && index < 8 ? 128 : 262144;
    if (std::abs(geometry[index].GetDouble()) > limit) {
      return false;
    }
  }
  return geometry[2].GetDouble() >= 0 && geometry[3].GetDouble() >= 0 &&
         geometry[12].GetDouble() >= 0 && geometry[12].GetDouble() <= 1 &&
         geometry[4].GetDouble() * geometry[7].GetDouble() !=
             geometry[5].GetDouble() * geometry[6].GetDouble();
}

bool MarkMissing(Dict& slot, const ChildFrame& child) {
  const auto& bounds = *slot.FindList("geometry");
  if (!child.slots.empty() || child.width <= 0 || child.width > 2048 ||
      child.height <= 0 || child.height > 2048 ||
      bounds[10].GetIfInt() != child.width ||
      bounds[11].GetIfInt() != child.height) {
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

bool AppendChild(Dict& slot, const Dict& child) {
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
                   .Append(geometry[3].Clone()));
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
                   .Append(geometry[11].Clone()));
    ops.Append(List().Append("layer").Append(geometry[12].Clone()).Append(3));
    for (const auto& op : paint) {
      ops.Append(op.Clone());
    }
    ops.Append(List().Append("restore"));
    ops.Append(List().Append("restore"));
  }
  return true;
}

bool WithinBudget(const Dict& state, bool composed, size_t bytes = 0) {
  const auto& assets = *state.FindDict("assets");
  if (assets.size() > 4096) {
    return false;
  }
  size_t unique = 0, expanded = 0, count = 0;
  size_t static_bodies = 0, static_bytes = 0;
  size_t deferred = kStaticDrawBytes, inline_bytes = kMaxImageBytes;
  for (auto [key, value] : assets) {
    auto* asset = value.GetIfList();
    if (!asset || asset->size() < 2) {
      return false;
    }
    if ((*asset)[0] == "static") {
      if (asset->size() != 4 || key.size() != 64 || !(*asset)[3].is_string()) {
        return false;
      }
      int width = (*asset)[1].GetIfInt().value_or(0);
      int height = (*asset)[2].GetIfInt().value_or(0);
      if (width <= 0 || width > 1024 || height <= 0 || height > 1024) {
        return false;
      }
      size_t cost = width * height * 4;
      if (cost > kMaxImageBytes || cost > kStaticDrawBytes - static_bytes ||
          (*asset)[3].GetString().size() != (cost + 2) / 3 * 4) {
        return false;
      }
      static_bytes += cost;
      static_bodies += (*asset)[3].GetString().size();
    }
    if ((*asset)[0] == "path") {
      if (!(*asset)[1].is_list()) {
        return false;
      }
      unique += (*asset)[1].GetList().size();
    }
  }
  size_t remaining = 32 * 1024 * 1024;
  for (auto [key, value] : *state.FindDict("layers")) {
    const auto& ops = *value.GetDict().FindList("ops");
    count += ops.size();
    const auto& geometry = *value.GetDict().FindList("geometry");
    size_t groups = 0;
    if (count > kMaxPaintOps ||
        !Balanced(ops, geometry[12].GetDouble() < 1, groups)) {
      return false;
    }
    if (composed) {
      // Every nested device clip is contained in this outer layer clip.
      int width = std::min(*state.FindInt("width"),
                           geometry[2].GetIfInt().value_or(2048));
      int height = std::min(*state.FindInt("height"),
                            geometry[3].GetIfInt().value_or(2048));
      if (width < 0 || height < 0 || groups * width * height > remaining) {
        return false;
      }
      remaining -= groups * width * height;
    }
    for (const auto& item : ops) {
      const auto& op = item.GetList();
      const auto& name = op[0];
      if (name == "missing-media" &&
          (ops.size() != 1 || op.size() != 1 || !ValidPlacement(geometry) ||
           geometry[10].GetDouble() <= 0 || geometry[11].GetDouble() <= 0)) {
        return false;
      }
      size_t index = 1;
      if (name == "image") {
        index = 5;
      } else if (name == "path") {
        index = 4;
      } else if (name != "shape" && name != "shadow" && name != "clipPath" &&
                 name != "linearPath") {
        continue;
      }
      if (index >= op.size() || !op[index].is_string()) {
        return false;
      }
      auto* asset = assets.FindList(op[index].GetString());
      if (!asset) {
        return false;
      }
      if (name == "image") {
        if (((*asset)[0] != "image" && (*asset)[0] != "static" &&
             (*asset)[0] != "video-zlib") ||
            asset->size() != 4) {
          return false;
        }
        int width = (*asset)[1].GetIfInt().value_or(0);
        int height = (*asset)[2].GetIfInt().value_or(0);
        if (width <= 0 || height <= 0 || width > 1024 || height > 1024) {
          return false;
        }
        size_t& budget = (*asset)[0] == "static" ? deferred : inline_bytes;
        size_t cost = width * height * 4;
        if (cost > budget) {
          return false;
        }
        budget -= cost;
      } else if ((*asset)[0] == "path") {
        expanded += (*asset)[1].GetList().size();
      } else {
        return false;
      }
    }
  }
  return unique <= 32768 && expanded <= 131072 && bytes <= kCaptureLimit &&
         bytes <= kMaxSnapshotBytes - 64 + static_bodies;
}

struct Composition {
  raw_ref<const std::map<viz::SurfaceId, ChildFrame>> children;
  raw_ref<Dict> assets;
  std::set<viz::SurfaceId> used;
  InputSlots approved = {};
  size_t layers = 0;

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
      if (!slot || !slot->FindList("ops")->empty() ||
          !ValidPlacement(*slot->FindList("geometry")) || !surface.is_valid() ||
          found == children->end() || found->second.parent != parent ||
          !used.insert(surface).second) {
        VLOG(1) << "gallium missing or invalid direct frame edge";
        return false;
      }
      const auto& child = found->second;
      bool ready = child.frame && !child.frame->explicitly_unsupported;
      approved.emplace(
          surface,
          InputSlot{parent, slot->FindList("geometry")->Clone(), ready});
      if (!ready) {
        if (!MarkMissing(*slot, child)) {
          return false;
        }
        continue;
      }
      if (!ValidFrame(child.frame->state) ||
          !WithinBudget(child.frame->state, false)) {
        return false;
      }
      auto nested = child.frame->state.Clone();
      if (!Fill(nested, surface, child.slots, depth + 1) ||
          !AppendChild(*slot, nested)) {
        return false;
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
  return ValidFrame(state) && WithinBudget(state, false, bytes);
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
  if (!root_surface.is_valid() || !ValidFrame(root.state) ||
      !WithinBudget(root.state, false)) {
    return Unsupported();
  }
  auto state = root.state.Clone();
  Composition composition{
      raw_ref(children), raw_ref(*state.FindDict("assets")), {root_surface}};
  if (!composition.Fill(state, root_surface, slots, 0)) {
    return Unsupported();
  }
  auto json = base::WriteJson(state);
  if (!json || !WithinBudget(state, true, json->size())) {
    VLOG(1) << "gallium unsupported frame composition or aggregate budget";
    return Unsupported();
  }
  if (approved) {
    *approved = std::move(composition.approved);
  }
  return std::make_shared<Frame>(root.source, std::move(state));
}
}  // namespace gallium
