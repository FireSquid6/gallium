// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXPORT_H_
#define GALLIUM_SERVER_EXPORT_H_

#include <set>
#include <string>

#include "gallium/server/export.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

class SkRRect;

namespace cc {
class DisplayItemList;
}

namespace gallium {
void StartExport(mojo::PendingRemote<mojom::PageExport> remote);

// Render targets in paint order; 0 denotes the root.
struct OpacityRuns {
  OpacityRuns();
  ~OpacityRuns();
  enum class Step { kRoot, kStart, kContinue, kReentry };
  Step Visit(int target);

 private:
  int active_ = 0;
  std::set<int> seen_;
};

std::string EncodePictureForTesting(const cc::DisplayItemList& display,
                                    const SkRRect* mask = nullptr);
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXPORT_H_
