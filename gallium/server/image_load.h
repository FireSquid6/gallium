// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_IMAGE_LOAD_H_
#define GALLIUM_SERVER_IMAGE_LOAD_H_

#include <stdint.h>

#include "base/synchronization/atomic_flag.h"
#include "gallium/server/export.mojom-forward.h"
#include "gallium/server/segment_receipts.h"

namespace base {
class UnguessableToken;
}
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
void ObserveSegmentAppend(content::RenderFrameHost& host,
                          const base::UnguessableToken& attachment,
                          int index, int request, int bytes);
std::shared_ptr<SegmentReceipts::Pin> BindSegmentReceipts(
    content::RenderFrameHost& host,
    const base::UnguessableToken& attachment,
    int player,
    int layer,
    base::OnceClosure revoked);
std::shared_ptr<const base::AtomicFlag> ApprovedMediaLoad(
    content::RenderFrameHost& host,
    int request,
    int player,
    int layer,
    base::OnceClosure revoked = {});
std::shared_ptr<const base::AtomicFlag> ApprovedImageLoad(
    content::RenderFrameHost& host,
    const mojom::DisplayDraw& draw);
}  // namespace gallium
#endif  // GALLIUM_SERVER_IMAGE_LOAD_H_
