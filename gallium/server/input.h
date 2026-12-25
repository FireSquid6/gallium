// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_INPUT_H_
#define GALLIUM_SERVER_INPUT_H_

#include <map>
#include <set>

#include "base/values.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/weak_document_ptr.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"

namespace content {
class WebContents;
}

namespace gallium {
class InputState {
 public:
  InputState();
  ~InputState();
  void Forward(content::WebContents& contents,
               content::RenderFrameHost& target,
               gfx::PointF position,
               const base::DictValue& command,
               base::TimeTicks wheel_time);
  bool idle() const { return keys_.empty() && buttons_.empty(); }
  void Cancel();

 private:
  std::map<int, input::NativeWebKeyboardEvent> keys_;
  std::set<blink::WebMouseEvent::Button> buttons_;
  content::WeakDocumentPtr pointer_;
  content::WeakDocumentPtr keyboard_;
  gfx::PointF position_;
};
}  // namespace gallium

#endif  // GALLIUM_SERVER_INPUT_H_
