// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_TREES_LAYER_TREE_EXPORT_H_
#define CC_TREES_LAYER_TREE_EXPORT_H_

#include <cstdint>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/unguessable_token.h"
#include "cc/cc_export.h"
#include "ui/gfx/geometry/rect.h"

namespace viz {
class LocalSurfaceId;
}

namespace cc {
class LayerTreeImpl;
class LayerTreeHost;

// Only the viewport and the default, static document stacking context can
// own culls. All descendants must paint into that same coordinate space.
struct ExportCoverage {
  gfx::Rect contents;
  bool found_document = false;

  bool Include(bool viewport, bool document, bool has_layer,
               bool positioned, bool scroll_container) {
    if (viewport) {
      return true;  // StyleForViewport is itself absolute and scrollable.
    }
    if (positioned || scroll_container || has_layer != document ||
        (document && found_document)) {
      return false;
    }
    found_document |= document;
    return true;
  }

  void IntersectDocument(const gfx::Rect& border, const gfx::Rect& inner) {
    contents.Intersect(border);
    contents.Intersect(inner);
  }
};

// Copied with the paint, never looked up by a repeating source frame number.
struct ExportPaint {
  base::UnguessableToken document;
  gfx::Rect contents;
  uint64_t generation = 0;
};

// Renderer main sequence only. Empty contents withdraws scroll eligibility.
CC_EXPORT void SetExportPaint(LayerTreeHost& host,
                              const base::UnguessableToken& document,
                              const gfx::Rect& contents,
                              bool repainted);
CC_EXPORT void FenceExport(const viz::LocalSurfaceId& surface,
                           const base::UnguessableToken& document,
                           uint64_t fence);

// Renderer-wide opt-in before the first threaded host. The callback runs on
// the compositor sequence and must not retain the tree or wait for delivery.
using LayerTreeExport = void (*)(LayerTreeImpl&);
// Main sequence only. Empty PCM probes for a live controller before the
// player enables its tap. A stop ends the current playback epoch.
using AudioExport = bool (*)(int layer,
                             int player,
                             int standalone_request,
                             std::vector<int16_t> stereo_48k,
                             int64_t captured_us,
                             bool stop);
CC_EXPORT void InstallLayerTreeExport(LayerTreeExport callback,
                                      AudioExport audio);
CC_EXPORT base::ScopedClosureRunner InstallLayerTreeExportForTesting(
    LayerTreeExport callback);
CC_EXPORT AudioExport GetAudioExport();
CC_EXPORT LayerTreeExport GetLayerTreeExport();
}  // namespace cc

#endif  // CC_TREES_LAYER_TREE_EXPORT_H_
