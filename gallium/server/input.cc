// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/input.h"

#include <algorithm>

#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"  // nogncheck
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "ui/events/keycodes/dom/keycode_converter.h"

namespace gallium {
namespace {
using Type = blink::WebInputEvent::Type;
using Button = blink::WebMouseEvent::Button;
using Wheel = blink::WebMouseWheelEvent;

void Key(std::map<int, input::NativeWebKeyboardEvent>& keys,
         content::RenderWidgetHost& host,
         const base::DictValue& command,
         int mods) {
  auto* action = command.FindString("type");
  auto* code = command.FindString("code");
  auto* key = command.FindString("key");
  auto* text = command.FindString("text");
  int vk = command.FindInt("vk").value_or(-1);
  if (!action || (*action != "down" && *action != "up") || !code ||
      code->size() > 64 || !key || key->size() > 64 || !text ||
      text->size() > 12 || vk < 0 || vk > 255) {
    return;
  }
  auto dom_code = ui::KeycodeConverter::CodeStringToDomCode(*code);
  auto dom_key = ui::KeycodeConverter::KeyStringToDomKey(*key);
  auto characters = base::UTF8ToUTF16(*text);
  if (dom_key == ui::DomKey::NONE || dom_code == ui::DomCode::NONE ||
      characters.size() >= blink::WebKeyboardEvent::kTextLengthCap) {
    return;
  }
  input::NativeWebKeyboardEvent event(
      *action == "down" ? Type::kRawKeyDown : Type::kKeyUp, mods,
      base::TimeTicks::Now());
  event.windows_key_code = vk;
  event.native_key_code =
      ui::KeycodeConverter::DomCodeToNativeKeycode(dom_code);
  event.dom_code = static_cast<int>(dom_code);
  event.dom_key = static_cast<int>(dom_key);
  event.skip_if_unhandled = true;
  if (*action == "down") {
    keys.try_emplace(event.dom_code, event);
  } else if (!keys.erase(event.dom_code)) {
    return;
  }
  host.ForwardKeyboardEvent(event);
  if (*action == "down" && !characters.empty()) {
    event.SetType(Type::kChar);
    std::ranges::copy(characters, event.text.begin());
    event.unmodified_text = event.text;
    event.windows_key_code = characters.front();
    host.ForwardKeyboardEvent(event);
  }
}

void Scroll(content::RenderWidgetHost& host,
            const base::DictValue& command,
            gfx::PointF position,
            gfx::PointF screen,
            int mods,
            base::TimeTicks wheel_time) {
  auto dx = command.FindInt("dx");
  auto dy = command.FindInt("dy");
  if (!dx || !dy || *dx < -32768 || *dx > 32768 || *dy < -32768 ||
      *dy > 32768 || (!*dx && !*dy)) {
    return;
  }
  Wheel event(Type::kMouseWheel, mods, wheel_time);
  event.SetPositionInWidget(position);
  event.SetPositionInScreen(screen);
  event.delta_x = *dx;
  event.delta_y = *dy;
  event.wheel_ticks_x = (*dx > 0) - (*dx < 0);
  event.wheel_ticks_y = (*dy > 0) - (*dy < 0);
  event.delta_units = ui::ScrollGranularity::kScrollByPrecisePixel;
  event.phase = Wheel::kPhaseBegan;
  host.ForwardWheelEvent(event);
  // A discrete wheel command, like DevTools injection, is a complete gesture.
  event.delta_x = event.delta_y = event.wheel_ticks_x = event.wheel_ticks_y = 0;
  event.phase = Wheel::kPhaseEnded;
  event.dispatch_type = Wheel::DispatchType::kEventNonBlocking;
  host.ForwardWheelEvent(event);
}
}  // namespace

InputState::InputState() = default;
InputState::~InputState() = default;

void InputState::Forward(content::WebContents& contents,
                         content::RenderFrameHost& target,
                         gfx::PointF position,
                         const base::DictValue& command,
                         base::TimeTicks wheel_time) {
  auto* op = command.FindString("op");
  int mods = command.FindInt("mods").value_or(-1);
  // Keyboard, button, lock and side bits; not browser-internal event flags.
  if (!op || (mods & ~(0x1fff | blink::WebInputEvent::kAltGrKey))) {
    return;
  }
  auto& host = *target.GetRenderWidgetHost();
  if (*op == "key") {
    if (!keys_.empty() && keyboard_.AsRenderFrameHostIfValid() != &target) {
      Cancel();
    }
    keyboard_ = target.GetWeakDocumentPtr();
    Key(keys_, host, command, mods);
    return;
  }
  if (!buttons_.empty() && pointer_.AsRenderFrameHostIfValid() != &target) {
    Cancel();
    return;
  }
  pointer_ = target.GetWeakDocumentPtr();
  gfx::PointF screen(*command.FindInt("x"), *command.FindInt("y"));
  if (*op == "wheel") {
    Scroll(host, command, position, screen, mods, wheel_time);
    return;
  }
  auto* action = command.FindString("type");
  int button = command.FindInt("button").value_or(-1);
  int clicks = command.FindInt("clicks").value_or(-1);
  if (*op != "mouse" || !action || button < 0 || button > 3 || clicks < 0 ||
      clicks > 3) {
    return;
  }
  constexpr auto buttons = std::to_array(
      {Button::kNoButton, Button::kLeft, Button::kMiddle, Button::kRight});
  Type type = Type::kMouseMove;
  if (*action == "down" && button) {
    buttons_.insert(buttons[button]);
    type = Type::kMouseDown;
    contents.Focus();
    host.Focus();
  } else if (*action == "up" && button) {
    if (!buttons_.erase(buttons[button])) {
      return;
    }
    type = Type::kMouseUp;
  } else if (*action != "move") {
    return;
  }
  position_ = position;
  host.ForwardMouseEvent(blink::WebMouseEvent(type, position, screen,
                                              buttons[button], clicks, mods,
                                              base::TimeTicks::Now()));
}
void InputState::Cancel() {
  auto* owner = pointer_.AsRenderFrameHostIfValid();
  if (!buttons_.empty() && owner && owner->IsActive() &&
      owner->IsRenderFrameLive()) {
    auto* host = owner->GetRenderWidgetHost();
    // Blink resets drag and capture on a buttonless leave. Even a zero-count
    // mouseup can activate the pressed element after control has changed.
    host->ForwardMouseEvent(blink::WebMouseEvent(Type::kMouseLeave, position_,
                                                 position_, Button::kNoButton,
                                                 0, 0, base::TimeTicks::Now()));
    content::RenderWidgetHostImpl::From(host)->LostCapture();
    host->DragSourceSystemDragEnded();
  }
  buttons_.clear();
  auto* frame = keyboard_.AsRenderFrameHostIfValid();
  if (frame && frame->IsActive() && frame->IsRenderFrameLive()) {
    for (auto& [code, event] : keys_) {
      event.SetType(Type::kKeyUp);
      event.SetModifiers(0);
      event.SetTimeStamp(base::TimeTicks::Now());
      frame->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
    }
  }
  keys_.clear();
}
}  // namespace gallium
