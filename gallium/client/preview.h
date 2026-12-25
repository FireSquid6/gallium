// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_PREVIEW_H_
#define GALLIUM_CLIENT_PREVIEW_H_

#include <cstdint>
#include <deque>
#include <map>
#include <optional>

#include "base/functional/function_ref.h"
#include "gallium/client/browser.h"

namespace gallium {

// UI sequence only. The reader publishes immutable Pages, never replay state.
class Presentation {
 public:
  Presentation();
  ~Presentation();

  void Clear();
  bool Show(const BrowserState& state, const Page& page);
  bool RequestViewport(gfx::Size size);
  void StopPreview();
  void InvalidateLease();
  bool Wheel(const BrowserState& state,
             base::DictValue fields,
             bool idle,
             base::FunctionRef<bool(Command)> enqueue);
  bool Allows(std::string_view op, const base::DictValue& fields) const;
  bool Key(const base::DictValue& fields, bool repeat);
  void Blur(base::FunctionRef<void(base::DictValue)> release);
  void CancelInput();
  bool dragging() const { return dragging_; }
  void Press() { dragging_ = true; }
  bool EndDrag();
  bool CancelDrag(base::FunctionRef<void()> reset);

  const SkBitmap& bitmap() const { return bitmap_; }
  std::optional<int> preview() const { return preview_; }
  uint64_t revision() const { return revision_; }
  bool Painted(uint64_t revision);
  int presented() const { return painted_.commit; }

 private:
  struct Baseline {
    int commit = 0;
    int epoch = 0;
    int window = 0;
    int claim = 0;
    int view = 0;
  };
  bool MatchesViewport() const;
  bool Project(int y, SkBitmap& subset) const;
  void Rebase();

  gfx::Size requested_;
  std::optional<Page> page_;
  Baseline painted_;
  SkBitmap bitmap_;
  uint64_t revision_ = 0;
  bool exact_ = false;
  bool safe_input_ = false;
  bool dragging_ = false;
  std::map<std::string, base::DictValue> releases_;
  std::optional<int> preview_;
  int invalid_epoch_ = 0;
  int unpainted_ = 0;
  int ordinary_debt_ = 0;
  int queued_ = 0;
  int demand_ = 0;
  std::deque<int> deltas_;
};

}  // namespace gallium
#endif  // GALLIUM_CLIENT_PREVIEW_H_
