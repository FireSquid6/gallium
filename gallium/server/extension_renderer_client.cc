// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/extension_renderer_client.h"

#include <utility>

#include "content/public/common/isolated_world_ids.h"
#include "content/public/renderer/render_thread.h"
#include "extensions/renderer/api/core_extensions_renderer_api_provider.h"
#include "extensions/renderer/extensions_renderer_client.h"
#include "gallium/server/export.h"
#include "gallium/server/export.mojom.h"
#include "headless/lib/renderer/headless_content_renderer_client.h"
#include "services/service_manager/public/cpp/binder_registry.h"

namespace gallium {
namespace {
class RendererExtensions final : public extensions::ExtensionsRendererClient {
 public:
  bool IsIncognitoProcess() const override { return false; }
  int GetLowestIsolatedWorldId() const override {
    // The first embedder world is reserved for Gallium's DOM inspector.
    return content::ISOLATED_WORLD_ID_CONTENT_END + 2;
  }
};

class ExtensionRenderer final : public headless::HeadlessContentRendererClient {
 public:
  ExtensionRenderer() { RendererExtensions::Set(&client_); }
  ~ExtensionRenderer() override { RendererExtensions::Set(nullptr); }
  void RenderThreadStarted() override {
    StartRendererExport();
    client_.AddAPIProvider(
        std::make_unique<extensions::CoreExtensionsRendererAPIProvider>());
    client_.RenderThreadStarted();
  }
  void WebViewCreated(blink::WebView* view,
                      bool,
                      const url::Origin* outermost) override {
    client_.WebViewCreated(view, outermost);
  }
  void RenderFrameCreated(content::RenderFrame* frame) override {
    HeadlessContentRendererClient::RenderFrameCreated(frame);
    // AppWindow is not supported. Never publish its per-frame binder.
    service_manager::BinderRegistry unpublished;
    client_.RenderFrameCreated(frame, &unpublished);
  }
  void RunScriptsAtDocumentStart(content::RenderFrame* frame) override {
    client_.RunScriptsAtDocumentStart(frame);
  }
  void RunScriptsAtDocumentEnd(content::RenderFrame* frame) override {
    client_.RunScriptsAtDocumentEnd(frame);
  }
  void RunScriptsAtDocumentIdle(content::RenderFrame* frame) override {
    client_.RunScriptsAtDocumentIdle(frame);
  }
  void WillSendRequest(blink::WebLocalFrame* frame,
                       ui::PageTransition transition,
                       const blink::WebURL& upstream,
                       const blink::WebURL& target,
                       const net::SiteForCookies& cookies,
                       const url::Origin* initiator,
                       GURL* new_url) override {
    client_.WillSendRequest(frame, transition, upstream, target, cookies,
                            initiator, new_url);
  }

 private:
  RendererExtensions client_;
};
}  // namespace

void StartRendererExport() {
  mojo::PendingRemote<mojom::PageExport> remote;
  content::RenderThread::Get()->BindHostReceiver(
      remote.InitWithNewPipeAndPassReceiver());
  StartExport(std::move(remote));
}

std::unique_ptr<content::ContentRendererClient> CreateExtensionRenderer() {
  return std::make_unique<ExtensionRenderer>();
}
}  // namespace gallium
