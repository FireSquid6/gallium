// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_TREES_LAYER_TREE_EXPORT_H_
#define CC_TREES_LAYER_TREE_EXPORT_H_

#include "cc/cc_export.h"

namespace cc {
class LayerTreeImpl;

// Renderer-wide opt-in before the first threaded host. The callback runs on
// the compositor sequence and must not retain the tree or wait for delivery.
using LayerTreeExport = void (*)(LayerTreeImpl&);
CC_EXPORT void InstallLayerTreeExport(LayerTreeExport callback);
CC_EXPORT LayerTreeExport GetLayerTreeExport();
}  // namespace cc

#endif  // CC_TREES_LAYER_TREE_EXPORT_H_
