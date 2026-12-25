// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_PROTOCOL_SCROLL_H_
#define GALLIUM_PROTOCOL_SCROLL_H_

#include <array>
#include <optional>

#include "base/values.h"

namespace gallium {

// Document pixels. Only one moving plane, above a uniform backdrop.
struct ScrollBand {
  int y;
  int max;
  int lo;
  int hi;
  int mover;
  bool Valid(int height) const;
  bool operator==(const ScrollBand&) const = default;
};

struct ScrollGrant {
  ScrollBand band;
  int epoch;
  int claim;
  int window;
  int ack;
  base::DictValue Wire() const;
  static std::optional<ScrollGrant> Parse(const base::DictValue& record,
                                          int height);
};

// Additional checks on already decoded and validated paint, including retained
// layers. No isolated groups, deferred assets or partial paint in a grant.
bool ScrollLayer(const ScrollBand& band,
                 int width,
                 int height,
                 int id,
                 const std::array<float, 13>& geometry,
                 const base::ListValue& ops);
bool ExactGeometry(const base::ListValue& geometry,
                   const std::array<float, 13>& values);
bool ScrollPaint(const base::DictValue& state, const ScrollBand& band);

// Aggregate retained decoded command storage, independent of delta size.
inline constexpr size_t kDecodedPaintBytes = 32 * 1024 * 1024;
}  // namespace gallium
#endif  // GALLIUM_PROTOCOL_SCROLL_H_
