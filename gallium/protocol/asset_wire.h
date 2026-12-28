// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_PROTOCOL_ASSET_WIRE_H_
#define GALLIUM_PROTOCOL_ASSET_WIRE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/values.h"

namespace gallium {

// Proposed schema only. Parsing establishes neither authority nor freshness.
inline constexpr size_t kMaxDeliveryIds = 128;

struct PendingImage {
  int width, height;
  std::string id;

  static std::optional<PendingImage> Parse(const base::ListValue& asset);
  std::optional<base::ListValue> Encode() const;
};

struct ImageNeed {
  int view, generation;
  std::vector<std::string> ids;

  static std::optional<ImageNeed> Parse(std::string_view json);
  std::optional<std::string> Encode() const;
};

struct ImageAck {
  int view;
  std::string receipt;

  static std::optional<ImageAck> Parse(std::string_view json);
  std::optional<std::string> Encode() const;
};

struct ImageChunks {
  ImageAck credit;
  int generation, commit;
  base::DictValue chunks;

  static std::optional<ImageChunks> Parse(std::string_view json);
  std::optional<std::string> Encode() const;
};

}  // namespace gallium
#endif  // GALLIUM_PROTOCOL_ASSET_WIRE_H_
