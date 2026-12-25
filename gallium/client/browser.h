// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_BROWSER_H_
#define GALLIUM_CLIENT_BROWSER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/timer/timer.h"
#include "base/values.h"
#include "gallium/client/snapshot.h"
#include "ui/gfx/geometry/rect.h"

namespace gallium {

inline constexpr size_t kUrlLimit = 16 * 1024;
inline constexpr size_t kClipboardLimit = 64 * 1024;

class ReconnectTimer {
 public:
  void Schedule(base::OnceClosure retry);
  void Reset();

 private:
  base::OneShotTimer timer_;
  base::TimeDelta delay_ = base::Seconds(1);
};

struct Tab {
  int view;
  std::string title;
};

struct BrowserState {
  int view = 0;
  std::string url;
  std::string title;
  bool back = false;
  bool forward = false;
  bool loading = false;
  int claim = 0;
  std::vector<Tab> tabs;
  std::string permission_origin;
  std::string permission_token;
};

struct FileMessage {
  int id;
  std::string action;
  int size;
  std::string origin;
  std::string bytes;
};

struct ClipboardText {
  int view;
  int intent;
  std::string text;
};

struct AudioPacket {
  int layer;
  int64_t ticks;
  std::string pcm;
};

struct SessionDestroyed {};

struct ImageProgress {
  std::optional<PageResult> page;
};
using Update = std::variant<BrowserState,
                            AudioPacket,
                            ClipboardText,
                            FileMessage,
                            PageResult,
                            ImageProgress,
                            SessionDestroyed>;

// The selected view owns the only live render baseline.
class BrowserStream {
 public:
  BrowserStream();
  ~BrowserStream();

  Update Apply(std::string_view json);
  void Reset(int view);

 private:
  int view_ = 0;
  int claim_ = 0;
  int highest_epoch_ = 0;
  int retired_epoch_ = 0;
  int last_file_id_ = 0;
  int download_size_ = 0;
  int64_t audio_ticks_ = 0;
  std::unique_ptr<RenderStream> render_;
};

std::optional<std::string> EncodeCommand(const BrowserState& state,
                                         std::string_view op,
                                         base::DictValue fields = {});
gfx::Size FitPage(gfx::Size viewport, gfx::Size available);
std::optional<gfx::Point> ViewportPoint(gfx::Size viewport,
                                        const gfx::Rect& image,
                                        gfx::Point point,
                                        bool captured);

}  // namespace gallium

#endif  // GALLIUM_CLIENT_BROWSER_H_
