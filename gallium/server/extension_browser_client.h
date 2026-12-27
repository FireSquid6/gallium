// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXTENSION_BROWSER_CLIENT_H_
#define GALLIUM_SERVER_EXTENSION_BROWSER_CLIENT_H_

#include "base/functional/callback_forward.h"

namespace content {
class BrowserContext;
}

namespace gallium {
inline constexpr char kDevelopmentExtension[] = "gallium-development-extension";
void StartDevelopmentExtensions(content::BrowserContext* context,
                                base::OnceCallback<void(bool)> ready);
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXTENSION_BROWSER_CLIENT_H_
