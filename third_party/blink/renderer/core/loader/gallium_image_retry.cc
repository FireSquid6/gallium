// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/gallium_image_retry.h"

#include <string_view>

#include "base/command_line.h"
#include "cc/trees/layer_tree_export.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image.h"
#include "third_party/blink/renderer/platform/image-decoders/image_decoder.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader.h"
#include "third_party/blink/renderer/platform/weborigin/referrer.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {
namespace {

constexpr char kSwitch[] = "gallium-image-retry";
constexpr size_t kMaxRequests = 12;
constexpr size_t kConcurrency = 2;
constexpr size_t kMaxBytes = 512 * 1024;
constexpr int kMaxEdge = 512;

// Never normalize, remove or forward arbitrary query parameters.
constexpr bool IsPublicThumbnailQuery(std::string_view query) {
  return query ==
         "utm_source=en.wikipedia.org&utm_campaign=parser&utm_content="
         "thumbnail";
}
static_assert(!IsPublicThumbnailQuery("token=private"));
static_assert(
    !IsPublicThumbnailQuery("utm_source=en.wikipedia.org&utm_campaign=parser&"
                            "utm_content=thumbnail&token=private"));
static_assert(
    !IsPublicThumbnailQuery("utm_source=en.wikipedia.org&utm_campaign=parser&"
                            "utm_content=thumbnail&utm_content=thumbnail"));
static_assert(!IsPublicThumbnailQuery(
    "utm_source=en.wikipedia.org&utm_campaign=parser&utm_content=%74humbnail"));

bool AllowedURL(const SecurityOrigin& origin,
                const KURL& url,
                network::mojom::IPAddressSpace space) {
  if (!url.IsValid() || url.GetString().length() > 2048 ||
      !url.User().empty() || !url.Pass().empty() ||
      url.HasFragmentIdentifier() || origin.IsOpaque() ||
      origin.CanRequest(url)) {
    return false;
  }
  const auto mode =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(kSwitch);
  if (mode == "loopback-test") {
    return origin.Protocol() == "http" && origin.Host() == "127.0.0.1" &&
           url.ProtocolIs("http") && url.Host() == "127.0.0.1" &&
           url.Query().IsNull() &&
           space == network::mojom::IPAddressSpace::kLoopback;
  }
  if (!mode.empty() || origin.Protocol() != "https" || origin.Port() != 443 ||
      !url.ProtocolIs("https") || url.HasPort() ||
      space != network::mojom::IPAddressSpace::kPublic) {
    return false;
  }
  return url.Query().IsNull() ||
         (origin.ToString() == "https://en.wikipedia.org" &&
          url.Host() == "thumb.wikimedia.org" &&
          url.GetPath().starts_with("/wikipedia/commons/thumb/") &&
          IsPublicThumbnailQuery(url.Query().Utf8()));
}

bool OrdinaryResponse(const ResourceResponse& response, const KURL& url) {
  return response.HttpStatusCode() == 200 &&
         !response.WasFetchedViaServiceWorker() &&
         !response.FromSyntheticResponse() &&
         !response.IsSignedExchangeInnerResponse() &&
         response.CurrentRequestUrl() == url && response.ResponseUrl() == url &&
         (response.MimeType() == "image/jpeg" ||
          response.MimeType() == "image/png" ||
          response.MimeType() == "image/webp");
}

}  // namespace

ImageResource* CurrentGalliumImageResource(HTMLImageElement& element,
                                           ImageResourceContent& content) {
  if (!element.isConnected() || !element.complete() ||
      !element.GetLayoutObject() || element.CachedImage() != &content ||
      element.FastHasAttribute(html_names::kCrossoriginAttr)) {
    return nullptr;
  }
  return CurrentGalliumImageResource(element.GetDocument(), content);
}

ImageResource* CurrentGalliumImageResource(Document& document,
                                           ImageResourceContent& content) {
  const auto& response = content.GetResponse();
  if (!document.IsActive() || !document.IsInOutermostMainFrame() ||
      !content.InspectorId() || !content.IsLoaded() ||
      content.ErrorOccurred() || !content.HasImage() ||
      content.IsAutomaticUpgrade() || content.IsCorsSameOrigin() ||
      response.GetType() != network::mojom::FetchResponseType::kOpaque ||
      !OrdinaryResponse(response, content.Url())) {
    return nullptr;
  }
  auto* backing = DynamicTo<ImageResource>(
      document.Fetcher()->CachedResource(content.Url()));
  if (!backing || backing->GetContent() != &content ||
      backing->RedirectChainSize() || backing->IsCacheValidator() ||
      response.CacheControlContainsNoStore() ||
      response.HttpHeaderField(http_names::kCacheControl)
          .ContainsIgnoringAsciiCase("private")) {
    return nullptr;
  }
  const auto& request = backing->GetResourceRequest();
  if (request.GetMode() != network::mojom::RequestMode::kNoCors ||
      request.GetRequestDestination() !=
          network::mojom::RequestDestination::kImage ||
      request.HttpMethod() != http_names::kGET ||
      request.GetWebBundleTokenParams() ||
      !request.HttpHeaderField(http_names::kAuthorization).empty() ||
      !request.RequestorOrigin() ||
      !request.RequestorOrigin()->IsSameOriginWith(
          document.GetExecutionContext()->GetSecurityOrigin())) {
    return nullptr;
  }
  return backing;
}

namespace {

bool Eligible(HTMLImageElement& element, ImageResourceContent& content) {
  if (!CurrentGalliumImageResource(element, content) ||
      !AllowedURL(*element.GetExecutionContext()->GetSecurityOrigin(),
                  content.Url(), content.GetResponse().AddressSpace())) {
    return false;
  }
  Image* image = content.GetImage();
  return image->IsBitmapImage() && image->HasDefaultOrientation() &&
         image->width() > 0 && image->width() <= kMaxEdge &&
         image->height() > 0 && image->height() <= kMaxEdge &&
         !image->MaybeAnimated() && image->FrameCount() == 1 &&
         image->DensityCorrectedSize() == image->Size();
}

class Retries;

class Retry final : public GarbageCollected<Retry>, public RawResourceClient {
 public:
  Retry(Retries& owner,
        HTMLImageElement& element,
        ImageResourceContent& content,
        const gfx::RectF& src,
        const gfx::Rect& dst);
  void Trace(Visitor* visitor) const override;
  void Start();
  void Cancel();
  bool Matches(HTMLImageElement& element) const { return element_ == &element; }
  bool Uses(const KURL& url) const { return url_ == url; }
  scoped_refptr<cc::GalliumImageHint> ForDraw(const gfx::RectF& src,
                                              const gfx::Rect& dst) const {
    return hint_ && Current() && src_ == src && dst_ == dst ? hint_ : nullptr;
  }

 private:
  bool Current() const;
  void Finish();
  void Expire() {
    if (active_) {
      Cancel();
    }
  }
  void Publish(const ResourceResponse&);
  void ResponseReceived(Resource*, const ResourceResponse&) override;
  void DataReceived(Resource*, base::span<const char>) override;
  void NotifyFinished(Resource*) override;
  bool RedirectReceived(Resource*,
                        const ResourceRequest&,
                        const ResourceResponse&) override {
    return false;
  }
  String DebugName() const override { return "GalliumImageRetry"; }

  Member<Retries> owner_;
  WeakMember<HTMLImageElement> element_;
  WeakMember<LayoutObject> layout_;
  WeakMember<ImageResourceContent> original_;
  const uint64_t inspector_id_;
  const KURL url_;
  const gfx::Size size_;
  const gfx::RectF src_;
  const gfx::Rect dst_;
  bool active_ = false;
  scoped_refptr<SharedBuffer> bytes_;
  scoped_refptr<cc::GalliumImageHint> hint_;
};

class Retries final : public GarbageCollected<Retries>,
                      public Supplement<Document>,
                      public ExecutionContextLifecycleObserver {
 public:
  static constexpr char kSupplementName[] = "GalliumImageRetries";
  explicit Retries(Document& document)
      : Supplement<Document>(document),
        ExecutionContextLifecycleObserver(document.GetExecutionContext()) {}
  void Trace(Visitor* visitor) const override {
    visitor->Trace(entries_);
    Supplement<Document>::Trace(visitor);
    ExecutionContextLifecycleObserver::Trace(visitor);
  }
  void ContextDestroyed() override {
    stopped_ = true;
    for (auto& entry : entries_) {
      entry->Cancel();
    }
  }
  void ContextEnteredBackForwardCache() override { ContextDestroyed(); }
  void Cancel(Element& element) {
    auto* img = DynamicTo<HTMLImageElement>(element);
    if (img) {
      for (auto& entry : entries_) {
        if (entry->Matches(*img)) {
          entry->Cancel();
        }
      }
    }
  }
  scoped_refptr<cc::GalliumImageHint> Draw(HTMLImageElement& element,
                                           ImageResourceContent& content,
                                           const gfx::RectF& src,
                                           const gfx::Rect& dst) {
    for (auto& entry : entries_) {
      if (entry->Uses(content.Url())) {
        return entry->Matches(element) ? entry->ForDraw(src, dst) : nullptr;
      }
    }
    if (!stopped_ && entries_.size() < kMaxRequests) {
      entries_.push_back(
          MakeGarbageCollected<Retry>(*this, element, content, src, dst));
      Schedule();
    }
    return nullptr;
  }
  void Finished() {
    --active_;
    Schedule();
  }

 private:
  void Schedule() {
    if (!stopped_ && !scheduled_ && next_ < entries_.size() &&
        active_ < kConcurrency) {
      scheduled_ = true;
      GetSupplementable()
          ->GetTaskRunner(TaskType::kDOMManipulation)
          ->PostTask(FROM_HERE,
                     BindOnce(&Retries::Pump, WrapWeakPersistent(this)));
    }
  }
  void Pump() {
    scheduled_ = false;
    if (!stopped_ && active_ < kConcurrency && next_ < entries_.size()) {
      ++active_;
      entries_[next_++]->Start();
      Schedule();
    }
  }
  HeapVector<Member<Retry>> entries_;
  wtf_size_t next_ = 0;
  size_t active_ = 0;
  bool scheduled_ = false;
  bool stopped_ = false;
};

Retry::Retry(Retries& owner,
             HTMLImageElement& element,
             ImageResourceContent& content,
             const gfx::RectF& src,
             const gfx::Rect& dst)
    : owner_(&owner),
      element_(&element),
      layout_(element.GetLayoutObject()),
      original_(&content),
      inspector_id_(content.InspectorId()),
      url_(content.Url()),
      size_(content.GetImage()->Size()),
      src_(src),
      dst_(dst) {}

void Retry::Trace(Visitor* visitor) const {
  visitor->Trace(owner_);
  visitor->Trace(element_);
  visitor->Trace(layout_);
  visitor->Trace(original_);
  RawResourceClient::Trace(visitor);
}

bool Retry::Current() const {
  return element_ && original_ && layout_ &&
         &element_->GetDocument() == owner_->GetSupplementable() &&
         element_->GetLayoutObject() == layout_ &&
         original_->InspectorId() == inspector_id_ &&
         original_->Url() == url_ && Eligible(*element_, *original_) &&
         original_->GetImage()->Size() == size_;
}

void Retry::Start() {
  active_ = true;
  if (!Current()) {
    Finish();
    return;
  }
  Document& document = element_->GetDocument();
  ResourceRequest request(url_);
  request.SetSkipServiceWorker(true);
  request.SetCacheMode(mojom::blink::FetchCacheMode::kNoStore);
  request.SetRedirectMode(network::mojom::RedirectMode::kError);
  request.SetReferrerString(Referrer::NoReferrer());
  request.SetReferrerPolicy(network::mojom::ReferrerPolicy::kNever);
  document.GetTaskRunner(TaskType::kNetworking)
      ->PostDelayedTask(FROM_HERE,
                        BindOnce(&Retry::Expire, WrapWeakPersistent(this)),
                        base::Seconds(60));
  request.SetPriority(ResourceLoadPriority::kLow);
  ResourceLoaderOptions options(nullptr);
  options.initiator_info.name = fetch_initiator_type_names::kInternal;
  options.data_buffering_policy = kDoNotBufferData;
  options.exclude_from_resource_timing = true;
  options.gallium_image_retry = true;
  FetchParameters params(std::move(request), options);
  params.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
  params.SetRequestDestination(network::mojom::RequestDestination::kImage);
  params.SetCrossOriginAccessControl(
      document.GetExecutionContext()->GetSecurityOrigin(),
      network::mojom::CredentialsMode::kOmit);
  RawResource::Fetch(params, document.Fetcher(), this);
}

void Retry::Cancel() {
  element_ = nullptr;
  if (hint_) {
    hint_->revoked.Set();
    hint_.reset();
  }
  Resource* resource = GetResource();
  Finish();
  if (resource && resource->Loader()) {
    resource->Loader()->Cancel();
  }
}

void Retry::Finish() {
  ClearResource();
  bytes_.reset();
  if (active_) {
    active_ = false;
    owner_->Finished();
  }
}

void Retry::ResponseReceived(Resource* resource,
                             const ResourceResponse& response) {
  const auto& request = resource->GetResourceRequest();
  if (!Current() || !OrdinaryResponse(response, url_) || response.WasCached() ||
      response.RequestIncludeCredentials() ||
      resource->RedirectChainSize() != 0 ||
      request.GetMode() != network::mojom::RequestMode::kCors ||
      request.GetCredentialsMode() != network::mojom::CredentialsMode::kOmit ||
      !request.GetSkipServiceWorker() || !request.ReferrerString().empty() ||
      !request.HttpHeaderField(http_names::kAuthorization).empty() ||
      !request.RequestorOrigin() ||
      !request.RequestorOrigin()->IsSameOriginWith(
          element_->GetExecutionContext()->GetSecurityOrigin()) ||
      response.AddressSpace() != original_->GetResponse().AddressSpace() ||
      response.GetType() != network::mojom::FetchResponseType::kCors ||
      !response.IsCorsSameOrigin() ||
      response.ExpectedContentLength() > int64_t{kMaxBytes}) {
    Cancel();
    return;
  }
  bytes_ = SharedBuffer::Create();
}

void Retry::DataReceived(Resource*, base::span<const char> data) {
  if (!bytes_ || data.size() > kMaxBytes - bytes_->size()) {
    Cancel();
    return;
  }
  bytes_->Append(data);
}

void Retry::NotifyFinished(Resource* resource) {
  const auto& response = resource->GetResponse();
  if (!resource->ErrorOccurred() && Current() && bytes_ && !bytes_->empty() &&
      response.GetType() == network::mojom::FetchResponseType::kCors &&
      ImageDecoder::SniffMimeType(bytes_) == response.MimeType()) {
    Publish(response);
  }
  Finish();
}

void Retry::Publish(const ResourceResponse& response) {
  // BitmapImage creates a lazy generator. Bound the intrinsic dimensions before
  // requesting a paint frame; only the exporter's normal budgeted decode runs.
  auto bitmap =
      BitmapImage::Create(nullptr, false, response.IsCorsSameOrigin());
  if (bitmap->SetData(std::move(bytes_), true) != Image::kSizeAvailable ||
      bitmap->Size() != size_ || bitmap->DensityCorrectedSize() != size_ ||
      !bitmap->HasDefaultOrientation() || bitmap->MaybeAnimated() ||
      bitmap->FrameCount() != 1) {
    return;
  }
  auto image = bitmap->PaintImageForCurrentFrame();
  if (!image || image.is_read_back_disallowed() ||
      !image.GetImageHeaderMetadata() || image.HasGainmapInfo() ||
      image.GetSkImageInfo().bytesPerPixel() > 4 ||
      image.completion_state() != cc::PaintImage::CompletionState::kDone ||
      image.animation_type() != cc::PaintImage::AnimationType::kStatic) {
    return;
  }
  hint_ = base::MakeRefCounted<cc::GalliumImageHint>(std::move(image));
  layout_->SetShouldDoFullPaintInvalidationWithoutLayoutChange(
      PaintInvalidationReason::kImage);
}

}  // namespace

scoped_refptr<cc::GalliumImageHint> GalliumHintForDraw(
    HTMLImageElement& element,
    ImageResourceContent& content,
    const gfx::RectF& src,
    const gfx::Rect& dst) {
  if (!cc::GetLayerTreeExport() ||
      !base::CommandLine::ForCurrentProcess()->HasSwitch(kSwitch) ||
      !Eligible(element, content)) {
    return nullptr;
  }
  auto& document = element.GetDocument();
  auto* retries = Supplement<Document>::From<Retries>(document);
  if (!retries) {
    retries = MakeGarbageCollected<Retries>(document);
    Supplement<Document>::ProvideTo(document, retries);
  }
  return retries->Draw(element, content, src, dst);
}

void CancelGalliumImageRetry(Element& element) {
  if (cc::GetLayerTreeExport()) {
    if (auto* retries =
            Supplement<Document>::From<Retries>(element.GetDocument())) {
      retries->Cancel(element);
    }
  }
}

}  // namespace blink
