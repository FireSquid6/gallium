// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_IMAGE_LOAD_H_
#define GALLIUM_SERVER_IMAGE_LOAD_H_

#include <stdint.h>

namespace content {
class RenderFrameHost;
}
namespace network {
class URLLoaderFactoryBuilder;
}
namespace url {
class Origin;
}

namespace gallium {
void ObserveImageLoads(content::RenderFrameHost& host,
                       int64_t page,
                       const url::Origin& origin,
                       network::URLLoaderFactoryBuilder& builder);
bool ApprovedVideoLoad(content::RenderFrameHost& host, int request, int player);
bool ApprovedImageLoad(content::RenderFrameHost& host,
                       int request,
                       int bytes,
                       bool webp);
}  // namespace gallium
#endif  // GALLIUM_SERVER_IMAGE_LOAD_H_
