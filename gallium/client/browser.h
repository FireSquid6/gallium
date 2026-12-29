// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_BROWSER_H_
#define GALLIUM_CLIENT_BROWSER_H_

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "ui/gfx/geometry/rect.h"

namespace gallium {

inline constexpr size_t kMaxTabs = 32;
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
  int ticket = 0;
};

struct Inspection {
  int view;
  int claim;
  int ticket;
  std::vector<std::string> dom;
  std::vector<std::string> console;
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
  int player = -1;
};

struct SessionDestroyed {};

struct ImageProgress {
  ImageAck credit;
  std::optional<PageResult> page;
};
using Update = std::variant<BrowserState,
                            Inspection,
                            AudioPacket,
                            ClipboardText,
                            FileMessage,
                            PageResult,
                            ImageProgress,
                            SessionDestroyed>;

struct WheelStamp {
  int epoch = 0;
  int seq = 0;
};

struct Command {
  std::string json;
  WheelStamp wheel = {};
  int reset_view = 0;
};

// Only an unsent claim-free reset may survive a same-view control change.
void DiscardInput(std::deque<Command>& pending, int view);

// Independent of the cancellable user queue, but ordered on the same writer.
bool PostFlow(base::SequencedTaskRunner& writer,
              std::optional<std::string> json,
              base::OnceCallback<SessionStatus(Command)> send,
              base::OnceCallback<void(SessionStatus)> done);

// The selected view owns the only live render baseline.
class BrowserStream {
 public:
  BrowserStream();
  ~BrowserStream();

  // Only Write runs on the writer sequence, never the UI or reader.
  SessionStatus Write(SessionClient& client, const Command& command);
  Update Read(SessionClient& client, int reset_view);
  Update Apply(std::string_view json);
  void Reset(int view);

 private:
  Update Decode(std::string_view json, WheelStamp started);
  WheelStamp AtReceipt();
  bool Sent(int epoch, int ack);
  base::Lock wheel_lock_;
  base::ConditionVariable completed_{&wheel_lock_};
  WheelStamp started_ GUARDED_BY(wheel_lock_);
  WheelStamp sent_ GUARDED_BY(wheel_lock_);
  bool failed_ GUARDED_BY(wheel_lock_) = false;
  std::string last_receipt_;
  bool resetting_ = false;
  int view_ = 0;
  int claim_ = 0;
  int ticket_ = 0;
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
