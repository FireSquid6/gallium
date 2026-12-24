// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXPORT_H_
#define GALLIUM_SERVER_EXPORT_H_

#include <cstddef>

namespace gallium {
inline constexpr size_t kSnapshotLimit = 2 * 1024 * 1024;
void StartExport();
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXPORT_H_
