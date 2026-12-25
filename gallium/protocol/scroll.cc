// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/protocol/scroll.h"

#include <algorithm>

#include "base/strings/string_number_conversions.h"

namespace gallium {

bool ScrollBand::Valid(int height) const {
  return height > 0 && height <= 2048 && mover > 1 && max > 0 &&
         max <= 262144 - height && lo >= 0 && lo <= y && y <= max &&
         y + height <= hi && hi <= max + height && hi - lo > height &&
         hi - lo <= height + 2 * std::min(height, 512);
}

base::DictValue ScrollGrant::Wire() const {
  return base::DictValue()
      .Set("epoch", epoch)
      .Set("claim", claim)
      .Set("window", window)
      .Set("ack", ack)
      .Set("y", band.y)
      .Set("max", band.max)
      .Set("lo", band.lo)
      .Set("hi", band.hi)
      .Set("movers", base::ListValue().Append(band.mover));
}

std::optional<ScrollGrant> ScrollGrant::Parse(const base::DictValue& record,
                                              int height) {
  const auto* ids = record.FindList("movers");
  if (record.size() != 9 || !ids || ids->size() != 1) {
    return std::nullopt;
  }
  auto field = [&](const char* key) {
    return record.FindInt(key).value_or(-1);
  };
  ScrollGrant result{{field("y"), field("max"), field("lo"), field("hi"),
                      ids->front().GetIfInt().value_or(0)},
                     field("epoch"),
                     field("claim"),
                     field("window"),
                     field("ack")};
  if (!result.band.Valid(height) || result.epoch <= 0 || result.claim <= 0 ||
      result.window <= 0 || result.ack < 0) {
    return std::nullopt;
  }
  return result;
}

bool ExactGeometry(const base::ListValue& geometry,
                   const std::array<float, 13>& values) {
  for (size_t i = 0; i < values.size(); ++i) {
    if (geometry[i].GetDouble() != values[i]) {
      return false;
    }
  }
  return true;
}

bool ScrollLayer(const ScrollBand& band,
                 int width,
                 int height,
                 int id,
                 const std::array<float, 13>& geometry,
                 const base::ListValue& ops) {
  const bool moving = id == band.mover;
  const auto& [x, y, w, h, a, b, c, d, tx, ty, local_w, local_h, alpha] =
      geometry;
  if (x || y || w != width || h != height || a != 1 || b || c || d != 1 || tx ||
      ty != (moving ? -band.y : 0) || local_w != width ||
      local_h != (moving ? height + band.max : height) || alpha != 1 ||
      ops.empty()) {
    return false;
  }
  if (!moving) {
    const auto& rect = ops.front().GetList();
    return ops.size() == 1 && rect.size() == 7 && rect[0] == "rect" &&
           rect[1].GetDouble() == 0 && rect[2].GetDouble() == 0 &&
           rect[3].GetDouble() == width && rect[4].GetDouble() == height &&
           rect[5].GetString().starts_with("FF");
  }
  for (const auto& value : ops) {
    const auto& name = value.GetList().front();
    if (name != "rect" && name != "path" && name != "save" &&
        name != "restore" && name != "matrix" && name != "clip") {
      return false;
    }
  }
  return true;
}

bool ScrollPaint(const base::DictValue& state, const ScrollBand& band) {
  const int width = state.FindInt("width").value_or(0);
  const int height = state.FindInt("height").value_or(0);
  const auto* order = state.FindList("order");
  if (!band.Valid(height) || !order || order->size() < 2 || order->size() > 3 ||
      order->front() != 1 || order->back() != band.mover) {
    return false;
  }
  for (const auto& entry : *order) {
    const int id = entry.GetInt();
    const auto& layer =
        *state.FindDict("layers")->FindDict(base::NumberToString(id));
    const auto& geometry = *layer.FindList("geometry");
    std::array<float, 13> values;
    std::ranges::transform(geometry, values.begin(),
                           [](const auto& n) { return n.GetDouble(); });
    if (!ExactGeometry(geometry, values) ||
        !ScrollLayer(band, width, height, id, values, *layer.FindList("ops"))) {
      return false;
    }
  }
  return true;
}
}  // namespace gallium
