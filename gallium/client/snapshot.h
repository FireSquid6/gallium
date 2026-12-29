// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_SNAPSHOT_H_
#define GALLIUM_CLIENT_SNAPSHOT_H_

#include <atomic>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/types/expected.h"
#include "base/values.h"
#include "gallium/protocol/asset_wire.h"
#include "gallium/protocol/scroll.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace gallium {

inline constexpr int kMaxViewportDimension = 2048;

// Preflight a complete capture with the same decoder and limits as the client,
// but no raster device. Only browser composition may introduce missing-frame.
bool ValidatePaint(const base::DictValue& state, size_t bytes, bool composed);

// Only the request bit crosses from the UI writer pump to the raster worker.
struct Delivery {
  explicit Delivery(std::string token) : id(std::move(token)) {}
  const std::string id;
  int introduced = 0;
  std::atomic_bool requested = false;
};

struct ImageMisses {
  int generation = 0;
  std::deque<std::shared_ptr<Delivery>> pending;
  std::optional<ImageNeed> Take(int view);
};

struct Page {
  int commit;
  SkBitmap bitmap;
  bool protected_images;
  bool missing_content;
  bool pending_images;
  int video_layer = 0;
  int audio_player = -1;
  std::optional<ScrollGrant> scroll = std::nullopt;
  // Optional immutable backing shared with the worker and viewport subsets.
  SkBitmap strip = {};
  int view = 0;
  int claim = 0;
  ImageMisses misses = {};
};

enum class PageError { kOffline, kInvalid, kUnsupported, kNeedReset, kWaiting };
using PageResult = base::expected<Page, PageError>;

// One worker-owned baseline per attachment. Never publish a partial page.
class RenderStream {
 public:
  RenderStream();
  ~RenderStream();

  PageResult Apply(std::string_view json);
  PageResult ApplyParsed(base::DictValue root, std::string_view json);
  std::optional<PageResult> Images(const ImageChunks& images);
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
