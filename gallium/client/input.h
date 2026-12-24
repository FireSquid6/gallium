// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_INPUT_H_
#define GALLIUM_CLIENT_INPUT_H_

#include "base/values.h"
#include "ui/events/event.h"

namespace gallium {

base::DictValue MouseFields(const ui::MouseEvent& event, gfx::Point point);
base::DictValue WheelFields(const ui::MouseWheelEvent& event, gfx::Point point);
base::DictValue KeyFields(const ui::KeyEvent& event);

}  // namespace gallium

#endif  // GALLIUM_CLIENT_INPUT_H_
