// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXTENSION_RENDERER_CLIENT_H_
#define GALLIUM_SERVER_EXTENSION_RENDERER_CLIENT_H_

#include <memory>

namespace content {
class ContentRendererClient;
}
namespace gallium {
void StartRendererExport();
std::unique_ptr<content::ContentRendererClient> CreateExtensionRenderer();
}  // namespace gallium

#endif  // GALLIUM_SERVER_EXTENSION_RENDERER_CLIENT_H_
