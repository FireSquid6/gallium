// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/input.h"

#include "base/strings/utf_string_conversions.h"
#include "ui/events/blink/web_input_event.h"
#include "ui/events/keycodes/dom/keycode_converter.h"

namespace gallium {

base::DictValue MouseFields(const ui::MouseEvent& event, gfx::Point point) {
  const auto mouse = ui::MakeWebMouseEvent(event);
  const char* type = "move";
  if (event.type() == ui::EventType::kMousePressed) {
    type = "down";
  } else if (event.type() == ui::EventType::kMouseReleased) {
    type = "up";
  }
  // Blink's no-button, left, middle, right are numbered -1 through 2.
  return base::DictValue()
      .Set("type", type)
      .Set("x", point.x())
      .Set("y", point.y())
      .Set("button", static_cast<int>(mouse.button) + 1)
      .Set("clicks", mouse.click_count)
      .Set("mods", mouse.GetModifiers());
}

base::DictValue WheelFields(const ui::MouseWheelEvent& event,
                            gfx::Point point) {
  const auto wheel = ui::MakeWebMouseWheelEvent(event);
  return base::DictValue()
      .Set("x", point.x())
      .Set("y", point.y())
      .Set("dx", static_cast<int>(wheel.delta_x))
      .Set("dy", static_cast<int>(wheel.delta_y))
      .Set("mods", wheel.GetModifiers());
}

base::DictValue KeyFields(const ui::KeyEvent& event) {
  const auto key = ui::MakeWebKeyboardEvent(event);
  bool down = event.type() == ui::EventType::kKeyPressed;
  char16_t ch = key.text[0];
  std::string text;
  if (down && (ch == u'\r' || (ch >= u' ' && ch != 0x7f))) {
    text = base::UTF16ToUTF8(std::u16string_view(&ch, 1));
  }
  return base::DictValue()
      .Set("type", down ? "down" : "up")
      .Set("vk", key.windows_key_code)
      .Set("code", ui::KeycodeConverter::DomCodeToCodeString(event.code()))
      .Set("key", ui::KeycodeConverter::DomKeyToKeyString(event.GetDomKey()))
      .Set("text", text)
      .Set("mods", key.GetModifiers());
}

}  // namespace gallium
