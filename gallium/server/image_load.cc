// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/image_load.h"

#include <map>
#include <memory>

#include "base/no_destructor.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace gallium {
namespace {
using namespace network::mojom;
using Key = std::pair<base::UnguessableToken, int64_t>;
struct Loads;
// UI only. Pending factories carry the next page ID, not the RFH's old
// document token. All clones share one ledger; no history across documents.
auto& Pages() {
  static base::NoDestructor<std::map<Key, std::weak_ptr<Loads>>> pages;
  return *pages;
}
struct Loads {
  Key key;
  url::Origin origin;
  struct Load {
    int bytes = 0;
    bool webp = false;
  };
  std::map<int, Load> entries;
  ~Loads() { Pages().erase(key); }
};

class Response final : public URLLoaderClient {
 public:
  Response(std::shared_ptr<Loads> loads,
           int request,
           mojo::PendingRemote<URLLoaderClient> client)
      : loads_(std::move(loads)),
        request_(request),
        client_(std::move(client)) {}

 private:
  void OnReceiveEarlyHints(EarlyHintsPtr hints) override {
    client_->OnReceiveEarlyHints(std::move(hints));
  }
  void OnReceiveResponse(
      URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> metadata) override {
    const auto& headers = head->headers;
    if (!redirected_ && body && headers && headers->response_code() == 200 &&
        head->response_type == FetchResponseType::kOpaque &&
        (head->mime_type == "image/jpeg" || head->mime_type == "image/webp") &&
        head->network_accessed && !head->was_fetched_via_service_worker &&
        !head->was_fetched_via_cache && !head->is_validated &&
        !head->was_in_prefetch_cache && !headers->HasHeader("Content-Range") &&
        !headers->HasHeader("Content-Encoding") &&
        !headers->HasHeaderValue("Cache-Control", "no-store") &&
        !headers->HasHeaderValue("Cache-Control", "private") &&
        head->content_length > 0 && head->content_length <= 512 * 1024) {
      length_ = head->content_length;
      webp_ = head->mime_type == "image/webp";
    }
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(metadata));
  }
  void OnReceiveRedirect(const net::RedirectInfo& info,
                         URLResponseHeadPtr head) override {
    redirected_ = true;
    client_->OnReceiveRedirect(info, std::move(head));
  }
  void OnUploadProgress(int64_t current,
                        int64_t total,
                        OnUploadProgressCallback callback) override {
    client_->OnUploadProgress(current, total, std::move(callback));
  }
  void OnTransferSizeUpdated(int32_t delta) override {
    client_->OnTransferSizeUpdated(delta);
  }
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    // Blink cannot attest a completed resource until we forward completion.
    auto& entry = loads_->entries.at(request_);
    if (!entry.bytes && length_ && status.error_code == net::OK &&
        status.encoded_body_length.InBytes() ==
            static_cast<uint64_t>(length_) &&
        status.decoded_body_length == status.encoded_body_length) {
      entry = {length_, webp_};
    }
    client_->OnComplete(status);
  }
  std::shared_ptr<Loads> loads_;
  const int request_;
  mojo::Remote<URLLoaderClient> client_;
  bool redirected_ = false;
  int length_ = 0;
  bool webp_ = false;
};

class Factory final : public network::SelfDeletingURLLoaderFactory {
 public:
  Factory(std::shared_ptr<Loads> loads,
          mojo::PendingReceiver<URLLoaderFactory> receiver,
          mojo::PendingRemote<URLLoaderFactory> target,
          base::SelfDeletingPassKey key)
      : SelfDeletingURLLoaderFactory(std::move(receiver), key),
        loads_(std::move(loads)),
        target_(std::move(target)) {
    target_.set_disconnect_handler(base::BindOnce(
        &Factory::DisconnectReceiversAndDestroy, base::Unretained(this)));
  }

 private:
  ~Factory() override = default;
  void CreateLoaderAndStart(
      mojo::PendingReceiver<URLLoader> loader,
      int32_t id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& tag) override {
    auto& entries = loads_->entries;
    if (entries.contains(id)) {
      entries[id].bytes = -1;
    } else if (id >= 0 && entries.size() < 256 && request.method == "GET" &&
               request.mode == RequestMode::kNoCors &&
               request.destination == RequestDestination::kImage &&
               request.request_initiator == loads_->origin &&
               request.url.SchemeIsHTTPOrHTTPS() &&
               !loads_->origin.IsSameOriginWith(request.url) &&
               !request.url.has_username() && !request.url.has_password() &&
               !request.headers.HasHeader("Range") &&
               !request.headers.HasHeader("Authorization")) {
      entries.try_emplace(id);
      auto response = std::make_unique<Response>(loads_, id, std::move(client));
      mojo::MakeSelfOwnedReceiver(std::move(response),
                                  client.InitWithNewPipeAndPassReceiver());
    }
    target_->CreateLoaderAndStart(std::move(loader), id, options, request,
                                  std::move(client), tag);
  }
  std::shared_ptr<Loads> loads_;
  mojo::Remote<URLLoaderFactory> target_;
};
}  // namespace

void ObserveImageLoads(content::RenderFrameHost& host,
                       int64_t page,
                       const url::Origin& origin,
                       network::URLLoaderFactoryBuilder& builder) {
  if (!page || host.GetParentOrOuterDocument() || origin.opaque()) {
    return;
  }
  Key key(host.GetFrameToken().value(), page);
  auto& weak = Pages()[key];
  auto loads = weak.lock();
  if (!loads) {
    loads = std::make_shared<Loads>();
    loads->key = key;
    loads->origin = origin;
    weak = loads;
  }
  if (loads->origin == origin) {
    auto [receiver, target] = builder.Append();
    base::MakeSelfDeleting<Factory>(std::move(loads), std::move(receiver),
                                    std::move(target));
  }
}

bool ApprovedImageLoad(content::RenderFrameHost& host,
                       int request,
                       int bytes,
                       bool webp) {
  if (!host.IsInPrimaryMainFrame() || !host.IsActive() || bytes <= 0) {
    return false;
  }
  auto it =
      Pages().find({host.GetFrameToken().value(), host.GetPageUkmSourceId()});
  if (it == Pages().end()) {
    return false;
  }
  auto loads = it->second.lock();
  return loads && loads->origin == host.GetLastCommittedOrigin() &&
         loads->entries.contains(request) &&
         loads->entries.at(request).bytes == bytes &&
         loads->entries.at(request).webp == webp;
}
}  // namespace gallium
