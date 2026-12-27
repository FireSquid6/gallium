// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXTENSION_SYSTEM_H_
#define GALLIUM_SERVER_EXTENSION_SYSTEM_H_

#include "base/files/file_path.h"

namespace extensions {
class ExtensionSystemProvider;
}

namespace gallium {
base::FilePath DevelopmentSnapshot(const base::FilePath& profile);
extensions::ExtensionSystemProvider* GetSystemProvider();
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXTENSION_SYSTEM_H_
