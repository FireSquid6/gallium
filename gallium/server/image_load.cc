// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/image_load.h"

#include <map>
#include <memory>

#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "content/public/browser/render_frame_host.h"
#include "gallium/server/image_receipt.h"
#include "gallium/server/media_receipt.h"
#include "gallium/server/segment_receipts.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/load_flags.h"
#include "net/base/url_util.h"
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
  std::map<int, ImageReceipt> entries;
  std::map<int, MediaReceipt> media;
  SegmentReceipts segments;
  ~Loads() { Pages().erase(key); }
};

bool CompleteMedia(const URLResponseHead& head, bool audio, bool basic) {
  const auto& headers = *head.headers;
  const int64_t size = head.content_length;
  if (head.response_type !=
          (basic ? FetchResponseType::kBasic : FetchResponseType::kCors) ||
      head.request_include_credentials != basic ||
      (basic && headers.GetNormalizedHeader("Content-Type") != "video/webm") ||
      head.mime_type != (audio ? "audio/webm" : "video/webm") ||
      (audio && headers.GetNormalizedHeader("Content-Type") != "audio/webm") ||
      !head.network_accessed || head.was_fetched_via_service_worker ||
      head.was_fetched_via_cache || head.is_validated ||
      head.async_revalidation_requested || head.was_in_prefetch_cache ||
      head.is_signed_exchange_inner_response ||
      head.is_web_bundle_inner_response || head.did_use_shared_dictionary ||
      !head.client_side_content_decoding_types.empty() ||
      headers.HasHeader("Content-Encoding") ||
      headers.HasHeader("Transfer-Encoding") || size <= 0 ||
      size > 4 * 1024 * 1024 ||
      headers.GetNormalizedHeader("Content-Length") !=
          base::NumberToString(size)) {
    return false;
  }
  if (headers.response_code() == 200) {
    return !headers.HasHeader("Content-Range");
  }
  return headers.response_code() == 206 &&
         headers.GetNormalizedHeader("Content-Range") ==
             "bytes 0-" + base::NumberToString(size - 1) + "/" +
                 base::NumberToString(size);
}

mojom::ImageInput ReadableInput(const URLResponseHead& head,
                                FetchResponseType expected) {
  using Input = mojom::ImageInput;
  const bool cors = expected == FetchResponseType::kCors;
  const auto& headers = *head.headers;
  if ((!cors && expected != FetchResponseType::kBasic) ||
      head.response_type != expected ||
      (cors && head.request_include_credentials) ||
      headers.response_code() != 200 || !head.network_accessed ||
      head.was_fetched_via_service_worker || head.was_fetched_via_cache ||
      head.is_validated || head.async_revalidation_requested ||
      head.was_in_prefetch_cache || head.is_signed_exchange_inner_response ||
      head.is_web_bundle_inner_response || head.did_use_shared_dictionary ||
      !head.client_side_content_decoding_types.empty() ||
      headers.HasHeader("Content-Range") ||
      headers.HasHeader("Content-Encoding") ||
      headers.HasHeader("Transfer-Encoding") || head.content_length <= 0 ||
      head.content_length > 4 * 1024 * 1024 ||
      headers.GetNormalizedHeader("Content-Length") !=
          base::NumberToString(head.content_length) ||
      headers.GetNormalizedHeader("Content-Type") != head.mime_type) {
    return Input::kInline;
  }
  if (!cors && head.mime_type == "image/gif") {
    return Input::kBasicGif;
  }
  if (head.mime_type == "image/png") {
    return cors ? Input::kCorsPng : Input::kBasicPng;
  }
  if (head.mime_type == "image/jpeg") {
    return cors ? Input::kCorsJpeg : Input::kBasicJpeg;
  }
  if (head.mime_type == "image/webp") {
    return cors ? Input::kCorsWebp : Input::kBasicWebp;
  }
  return Input::kInline;
}

class Response final : public URLLoaderClient {
 public:
  Response(std::shared_ptr<Loads> loads,
           int request,
           RequestDestination destination,
           bool segment,
           FetchResponseType expected,
           mojo::PendingRemote<URLLoaderClient> client)
      : loads_(std::move(loads)),
        request_(request),
        media_(destination == RequestDestination::kVideo ||
               destination == RequestDestination::kAudio),
        audio_(destination == RequestDestination::kAudio),
        segment_(segment),
        expected_(expected),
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
    if (media_ || segment_) {
      const bool basic =
          media_ && !audio_ && expected_ == FetchResponseType::kBasic;
      if (!redirected_ && body && headers &&
          CompleteMedia(*head, audio_, basic) &&
          (!segment_ || headers->response_code() == 200)) {
        length_ = head->content_length;
      }
    } else if (expected_ != FetchResponseType::kOpaque) {
      if (!redirected_ && body && headers) {
        input_ = ReadableInput(*head, expected_);
        if (input_ != mojom::ImageInput::kInline) {
          length_ = head->content_length;
        }
      }
    } else if (!redirected_ && body && headers &&
               headers->response_code() == 200 &&
               head->response_type == FetchResponseType::kOpaque &&
               (head->mime_type == "image/jpeg" ||
                head->mime_type == "image/webp") &&
               head->network_accessed &&
               !head->was_fetched_via_service_worker &&
               !head->was_fetched_via_cache && !head->is_validated &&
               !head->was_in_prefetch_cache &&
               !headers->HasHeader("Content-Range") &&
               !headers->HasHeader("Content-Encoding") &&
               !headers->HasHeaderValue("Cache-Control", "no-store") &&
               !headers->HasHeaderValue("Cache-Control", "private") &&
               head->content_length > 0 && head->content_length <= 512 * 1024) {
      length_ = head->content_length;
      input_ = head->mime_type == "image/webp" ? mojom::ImageInput::kOpaqueWebp
                                               : mojom::ImageInput::kOpaqueJpeg;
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
    const bool complete =
        length_ && status.error_code == net::OK &&
        (!(media_ || segment_) || !status.exists_in_cache) &&
        status.encoded_body_length.InBytes() ==
            static_cast<uint64_t>(length_) &&
        status.decoded_body_length == status.encoded_body_length;
    if (segment_) {
      if (complete) {
        loads_->segments.Complete(request_, length_, base::TimeTicks::Now());
      }
      VLOG(1) << "gallium segment request=" << request_ << " bytes="
              << (complete ? length_ : 0);
    } else if (media_) {
      loads_->media.at(request_).Complete(complete ? length_ : 0);
      VLOG(1) << "gallium direct request=" << request_
              << " bytes=" << (complete ? length_ : 0)
              << " basic=" << (expected_ == FetchResponseType::kBasic);
    } else if (complete && !redirected_ &&
               (expected_ == FetchResponseType::kOpaque ||
                !status.exists_in_cache)) {
      loads_->entries.at(request_).Complete(length_, input_);
      VLOG(1) << "gallium image request=" << request_ << " bytes=" << length_
              << " input=" << static_cast<int>(input_);
    }
    client_->OnComplete(status);
  }
  std::shared_ptr<Loads> loads_;
  const int request_;
  const bool media_;
  const bool audio_;
  const bool segment_;
  const FetchResponseType expected_;
  mojo::Remote<URLLoaderClient> client_;
  bool redirected_ = false;
  int length_ = 0;
  mojom::ImageInput input_ = mojom::ImageInput::kInline;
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
    const bool same = loads_->origin.IsSameOriginWith(request.url);
    const bool basic_video =
        same && request.destination == RequestDestination::kVideo &&
        request.mode == RequestMode::kNoCors &&
        request.credentials_mode == CredentialsMode::kInclude &&
        !request.is_fetch_like_api && !request.request_body &&
        (request.url.SchemeIs("https") || net::IsLocalhost(request.url));
    const bool cors_media =
        !same &&
        (request.destination == RequestDestination::kVideo ||
         (request.destination == RequestDestination::kAudio &&
          loads_->origin.scheme() == "https" && !request.request_body)) &&
        request.mode == RequestMode::kCors &&
        request.credentials_mode == CredentialsMode::kSameOrigin &&
        request.url.SchemeIs("https");
    const bool media = (basic_video || cors_media) &&
                       !request.IsRevalidating() &&
                       request.headers.GetHeader("Range") == "bytes=0-";
    const bool segment = request.destination == RequestDestination::kEmpty &&
        request.is_fetch_like_api && request.mode == RequestMode::kCors &&
        request.credentials_mode == CredentialsMode::kOmit &&
        request.redirect_mode == RedirectMode::kError &&
        (request.load_flags & net::LOAD_DISABLE_CACHE) &&
        request.url.SchemeIs("https") && !request.IsRevalidating() &&
        !request.request_body && !request.headers.HasHeader("Range");
    const bool anonymous =
        request.mode == RequestMode::kCors &&
        request.credentials_mode == CredentialsMode::kSameOrigin;
    const bool image = request.destination == RequestDestination::kImage &&
                       (request.mode == RequestMode::kNoCors || anonymous) &&
                       !request.request_body && !request.IsRevalidating() &&
                       !request.headers.HasHeader("Range");
    const auto expected = same        ? FetchResponseType::kBasic
                          : anonymous ? FetchResponseType::kCors
                                      : FetchResponseType::kOpaque;
    if (loads_->media.contains(id)) {
      loads_->media.at(id).Revoke();
    } else if (loads_->entries.contains(id)) {
      loads_->entries.at(id).Revoke();
    } else if (!loads_->segments.InvalidateDuplicate(id) && id >= 0 &&
               (segment || (media && loads_->media.size() < 256) ||
                (image && loads_->entries.size() < 256)) &&
               request.method == "GET" &&
               request.request_initiator == loads_->origin &&
               request.url.SchemeIsHTTPOrHTTPS() && (!segment || !same) &&
               !request.url.has_username() && !request.url.has_password() &&
               !request.headers.HasHeader("Authorization") &&
               (!segment || loads_->segments.Start(id))) {
      if (image) {
        loads_->entries.try_emplace(id, id);
      }
      if (media) {
        loads_->media.try_emplace(
            id, request.destination == RequestDestination::kAudio);
      }
      auto response =
          std::make_unique<Response>(loads_, id, request.destination, segment,
                                     expected, std::move(client));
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

void ObserveSegmentAppend(content::RenderFrameHost& host,
                          const base::UnguessableToken& attachment,
                          int index, int request, int bytes) {
  auto it = Pages().find({host.GetFrameToken().value(), host.GetPageUkmSourceId()});
  if (it == Pages().end() || !host.IsInPrimaryMainFrame() || !host.IsActive()) return;
  auto loads = it->second.lock();
  const bool matched = loads && loads->origin == host.GetLastCommittedOrigin() &&
      loads->segments.Observe(attachment, index, request, bytes, base::TimeTicks::Now());
  VLOG(1) << "gallium append request=" << request << " bytes=" << bytes
          << " index=" << index << " matched=" << matched;
}

std::shared_ptr<SegmentReceipts::Pin> BindSegmentReceipts(
    content::RenderFrameHost& host,
    const base::UnguessableToken& attachment,
    int player,
    int layer,
    base::OnceClosure revoked) {
  auto it =
      Pages().find({host.GetFrameToken().value(), host.GetPageUkmSourceId()});
  if (it == Pages().end() || !host.IsInPrimaryMainFrame() || !host.IsActive()) {
    return nullptr;
  }
  auto loads = it->second.lock();
  if (!loads || loads->origin != host.GetLastCommittedOrigin()) {
    return nullptr;
  }
  return loads->segments.Bind(attachment, player, layer, base::TimeTicks::Now(),
                              std::move(revoked));
}

std::shared_ptr<const base::AtomicFlag> ApprovedMediaLoad(
    content::RenderFrameHost& host,
    int request,
    int player,
    int layer,
    base::OnceClosure revoked) {
  auto it =
      Pages().find({host.GetFrameToken().value(), host.GetPageUkmSourceId()});
  if (it == Pages().end() || !host.IsInPrimaryMainFrame() || !host.IsActive()) {
    return nullptr;
  }
  auto loads = it->second.lock();
  if (!loads || loads->origin != host.GetLastCommittedOrigin() ||
      !loads->media.contains(request)) {
    return nullptr;
  }
  return loads->media.at(request).Approve(player, layer, std::move(revoked));
}

std::shared_ptr<const base::AtomicFlag> ApprovedImageLoad(
    content::RenderFrameHost& host,
    const mojom::DisplayDraw& draw) {
  if (!host.IsInPrimaryMainFrame() || !host.IsActive()) {
    return nullptr;
  }
  auto it =
      Pages().find({host.GetFrameToken().value(), host.GetPageUkmSourceId()});
  if (it == Pages().end()) {
    return nullptr;
  }
  auto loads = it->second.lock();
  if (!loads || loads->origin != host.GetLastCommittedOrigin() ||
      !loads->entries.contains(draw.request)) {
    return nullptr;
  }
  return loads->entries.at(draw.request).Approve(draw);
}
}  // namespace gallium
