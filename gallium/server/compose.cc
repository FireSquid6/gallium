// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include <set>

#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "gallium/protocol/session.h"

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
bool Balanced(const List& ops) {
  int depth = 0;
  for (const auto& item : ops) {
    auto* op = item.GetIfList();
    if (!op || op->empty() || !(*op)[0].is_string()) {
      return false;
    }
    const auto& name = (*op)[0];
    if (name == "save" || name == "layer" || name == "invert") {
      if (++depth > 64) {
        return false;
      }
    } else if (name == "restore" && --depth < 0) {
      return false;
    }
  }
  return depth == 0;
}

bool AppendChild(Dict& slot, const Dict& child) {
  const auto& bounds = *slot.FindList("geometry");
  auto& ops = *slot.FindList("ops");
  if (!ops.empty() || bounds[10].GetIfInt() != child.FindInt("width") ||
      bounds[11].GetIfInt() != child.FindInt("height")) {
    return false;
  }
  for (const auto& id : *child.FindList("order")) {
    const auto& layer =
        *child.FindDict("layers")->FindDict(base::NumberToString(id.GetInt()));
    const auto& geometry = *layer.FindList("geometry");
    const auto& paint = *layer.FindList("ops");
    if (!Balanced(paint)) {
      return false;
    }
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

bool WithinBudget(const Dict& state) {
  const auto& assets = *state.FindDict("assets");
  if (assets.size() > 4096) {
    return false;
  }
  size_t unique = 0, expanded = 0, pixels = 0, count = 0;
  for (auto [key, value] : assets) {
    auto* asset = value.GetIfList();
    if (!asset || asset->size() < 2) {
      return false;
    }
    if ((*asset)[0] == "path") {
      if (!(*asset)[1].is_list()) {
        return false;
      }
      unique += (*asset)[1].GetList().size();
    }
  }
  for (auto [key, value] : *state.FindDict("layers")) {
    const auto& ops = *value.GetDict().FindList("ops");
    count += ops.size();
    if (count > kMaxPaintOps || !Balanced(ops)) {
      return false;
    }
    for (const auto& item : ops) {
      const auto& op = item.GetList();
      const auto& name = op[0];
      size_t index = 1;
      if (name == "image") {
        index = 5;
      } else if (name == "path") {
        index = 4;
      } else if (name != "shape" && name != "shadow" && name != "clipPath") {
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
        if ((*asset)[0] != "image" || asset->size() != 4) {
          return false;
        }
        int width = (*asset)[1].GetIfInt().value_or(0);
        int height = (*asset)[2].GetIfInt().value_or(0);
        if (width <= 0 || height <= 0 || width > 1024 || height > 1024) {
          return false;
        }
        pixels += width * height;
      } else if ((*asset)[0] == "path") {
        expanded += (*asset)[1].GetList().size();
      } else {
        return false;
      }
    }
  }
  return unique <= 32768 && expanded <= 131072 && pixels <= 1024 * 1024 / 4;
}
}  // namespace

std::shared_ptr<const Frame> Unsupported() {
  return std::make_shared<Frame>(0, Dict().Set("error", "unsupported"));
}

std::shared_ptr<const Frame> Compose(
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, const Frame*>& children) {
  if (!ValidFrame(root.state) || slots.size() > 128) {
    return Unsupported();
  }
  auto state = root.state.Clone();
  auto& assets = *state.FindDict("assets");
  size_t layers = state.FindList("order")->size();
  std::set<viz::SurfaceId> used;
  for (const auto& [id, surface] : slots) {
    auto* slot = state.FindDict("layers")->FindDict(base::NumberToString(id));
    auto found = children.find(surface);
    if (!slot || !surface.is_valid() || found == children.end() ||
        !used.insert(surface).second) {
      return Unsupported();
    }
    const auto& child = found->second->state;
    if (!ValidFrame(child) ||
        (layers += child.FindList("order")->size()) > 129 ||
        !AppendChild(*slot, child)) {
      return Unsupported();
    }
    for (auto [key, asset] : *child.FindDict("assets")) {
      if (const auto* existing = assets.Find(key)) {
        if (*existing != asset) {
          return Unsupported();
        }
      } else {
        assets.Set(key, asset.Clone());
      }
    }
  }
  if (!WithinBudget(state)) {
    return Unsupported();
  }
  auto json = base::WriteJson(state);
  if (!json || json->size() > kMaxSnapshotBytes - 64) {
    return Unsupported();
  }
  return std::make_shared<Frame>(root.source, std::move(state));
}
}  // namespace gallium
