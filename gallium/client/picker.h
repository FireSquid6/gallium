// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_PICKER_H_
#define GALLIUM_CLIENT_PICKER_H_

namespace views {
class WidgetDelegate;
}

namespace gallium {
void InstallPicker(views::WidgetDelegate& window);
}  // namespace gallium

#endif  // GALLIUM_CLIENT_PICKER_H_
