// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_COMPOSE_H_
#define GALLIUM_SERVER_COMPOSE_H_

#include <map>
#include <memory>

#include "base/containers/flat_map.h"
#include "base/values.h"
#include "components/viz/common/surfaces/surface_id.h"

namespace gallium {
struct Frame {
  int source;
  base::DictValue state;
};

bool ValidViewport(const base::DictValue& value);
bool ValidFrame(const base::DictValue& state);
std::shared_ptr<const Frame> Unsupported();
std::shared_ptr<const Frame> Compose(
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, const Frame*>& children);
}  // namespace gallium

#endif  // GALLIUM_SERVER_COMPOSE_H_
