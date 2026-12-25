// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_SNAPSHOT_H_
#define GALLIUM_CLIENT_SNAPSHOT_H_

#include <memory>
#include <optional>
#include <string_view>

#include "base/types/expected.h"
#include "base/values.h"
#include "gallium/protocol/scroll.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace gallium {

inline constexpr int kMaxViewportDimension = 2048;

// Preflight a complete capture with the same decoder and limits as the client,
// but no raster device. Only browser composition may introduce missing-frame.
bool ValidatePaint(const base::DictValue& state, size_t bytes, bool composed);

struct Page {
  int commit;
  SkBitmap bitmap;
  bool protected_images;
  bool missing_content;
  bool pending_images;
  int video_layer = 0;
  std::optional<ScrollGrant> scroll = std::nullopt;
  // Optional immutable backing shared with the worker and viewport subsets.
  SkBitmap strip = {};
  int view = 0;
  int claim = 0;
};

enum class PageError { kOffline, kInvalid, kUnsupported, kNeedReset, kWaiting };
using PageResult = base::expected<Page, PageError>;

// One worker-owned baseline per attachment. Never publish a partial page.
class RenderStream {
 public:
  RenderStream();
  ~RenderStream();

  PageResult Apply(std::string_view json);
  PageResult ApplyParsed(base::DictValue root, size_t bytes);
  std::optional<PageResult> Images(int commit, const base::DictValue& chunks);
  void Reset();

 private:
  struct State;
  PageResult Raster(std::unique_ptr<State> state,
                    const base::DictValue& assets,
                    size_t bytes,
                    size_t changes,
                    int base_id);
  std::unique_ptr<State> state_;
  int last_commit_ = 0;
  int last_epoch_ = 0;
  bool waiting_ = false;
};

}  // namespace gallium

#endif  // GALLIUM_CLIENT_SNAPSHOT_H_
