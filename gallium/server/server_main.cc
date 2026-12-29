// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/values.h"
#include "chrome/common/extensions/chrome_extensions_client.h"
#include "content/public/app/content_main.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "extensions/browser/extension_web_contents_observer.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/renderer_startup_helper.h"
#include "extensions/common/constants.h"
#include "extensions/common/extensions_client.h"
#include "gallium/server/extension_renderer_client.h"
#include "gallium/server/image_load.h"
#include "gallium/server/tabs.h"
#include "headless/lib/headless_content_client.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "ui/base/resource/resource_bundle.h"
// Linked by content/public/common; :switches itself is content-private.
#include "content/public/common/content_switches.h"  // nogncheck
#include "gallium/protocol/session.h"
#include "gallium/server/command_turn.h"
#include "gallium/server/compose.h"
#include "gallium/server/export.h"
#include "gallium/server/export.mojom.h"
#include "gallium/server/extension_browser_client.h"
#include "gallium/server/image_grants.h"
#include "headless/lib/browser/headless_browser_context_impl.h"
#include "headless/lib/browser/headless_browser_impl.h"
#include "headless/lib/browser/headless_content_browser_client.h"
#include "headless/lib/headless_content_main_delegate.h"
#include "headless/lib/renderer/headless_content_renderer_client.h"
#include "headless/public/headless_browser_context.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
// Public deps of //net; :sockaddr_util only allows net and Mojo direct deps.
#include "net/base/sockaddr_storage.h"     // nogncheck
#include "net/base/sockaddr_util_posix.h"  // nogncheck
#include "url/gurl.h"
#include "url/origin.h"

namespace gallium {
namespace {

constexpr int kMaxClients = 32;
std::atomic<int> g_clients{0};
constexpr base::TaskTraits kSocketTasks = {
    base::MayBlock(), base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

class SocketStream final : public SessionStream {
 public:
  explicit SocketStream(int fd) : fd_(fd) {}

  // One absolute bound across partial frames, not a fresh timeout per byte.
  base::TimeTicks deadline = base::TimeTicks::Max();

  size_t Read(base::span<char> buffer) override {
    base::ScopedBlockingCall blocking(FROM_HERE,
                                      base::BlockingType::WILL_BLOCK);
    if (!Wait(POLLIN)) {
      return 0;
    }
    ssize_t count = HANDLE_EINTR(recv(fd_, buffer.data(), buffer.size(),
                                      deadline.is_max() ? 0 : MSG_DONTWAIT));
    return count > 0 ? static_cast<size_t>(count) : 0;
  }

  bool Write(std::string_view bytes) override {
    base::ScopedBlockingCall blocking(FROM_HERE,
                                      base::BlockingType::WILL_BLOCK);
    while (!bytes.empty()) {
      if (!Wait(POLLOUT)) {
        return false;
      }
      int flags = MSG_NOSIGNAL | (deadline.is_max() ? 0 : MSG_DONTWAIT);
      ssize_t count =
          HANDLE_EINTR(send(fd_, bytes.data(), bytes.size(), flags));
      if (count <= 0) {
        return false;
      }
      bytes.remove_prefix(count);
    }
    return true;
  }

 private:
  bool Wait(short events) const {
    if (deadline.is_max()) {
      return true;
    }
    pollfd fd{fd_, events, 0};
    const auto left = deadline - base::TimeTicks::Now();
    return left.is_positive() &&
           poll(&fd, 1, left.InMillisecondsRoundedUp()) > 0 &&
           base::TimeTicks::Now() < deadline;
  }

  const int fd_;
};

// Visibility culling can add or remove leading lines without changing the
// remaining layer-local commands. Compare only already composed, live paint.
void SetPaint(base::DictValue& change,
              const base::ListValue& ops,
              const base::ListValue* prior) {
  size_t suffix = 0;
  while (prior && suffix < prior->size() && suffix < ops.size() &&
         (*prior)[prior->size() - 1 - suffix] == ops[ops.size() - 1 - suffix]) {
    ++suffix;
  }
  // A single short command can cost less than the suffix field.
  if (suffix < 2) {
    change.Set("ops", ops.Clone());
    return;
  }
  base::ListValue prefix;
  prefix.reserve(ops.size() - suffix);
  for (size_t index = 0; index < ops.size() - suffix; ++index) {
    prefix.Append(ops[index].Clone());
  }
  change.Set("ops", std::move(prefix));
  change.Set("suffix", static_cast<int>(suffix));
}

// Compare against what this socket actually sent, never the previous capture.
// `order` is authoritative: absent layers and unreferenced assets retire now.
std::string Update(const Frame& frame,
                   int commit,
                   const Frame* previous,
                   int base_id,
                   int view,
                   const ImageGrants& images,
                   ImageGrants::Offers& offers,
                   int video_layer = 0,
                   int audio_player = -1,
                   std::optional<ScrollGrant> grant = std::nullopt) {
  offers.clear();
  base::DictValue message;
  message.Set("view", view);
  message.Set("commit", commit);
  const auto& state = frame.state;
  if (const auto* error = state.FindString("error")) {
    message.Set("error", *error);
    return *base::WriteJson(message);
  }
  if (video_layer > 0) {
    message.Set("video", video_layer);
  } else if (audio_player >= 0) {
    message.Set("audioPlayer", audio_player);
  }
  if (grant) {
    message.Set("scroll", grant->Wire());
  }
  message.Set("base", base_id);
  message.Set("width", *state.FindInt("width"));
  message.Set("height", *state.FindInt("height"));
  const base::DictValue empty;
  const auto& old = previous ? previous->state : empty;
  const auto* order = state.FindList("order");
  if (!previous || *old.FindList("order") != *order) {
    message.Set("order", order->Clone());
  }
  base::ListValue layers;
  std::string geometry, paint;
  for (auto [key, value] : *state.FindDict("layers")) {
    const auto& layer = value.GetDict();
    const auto* prior =
        previous ? old.FindDict("layers")->FindDict(key) : nullptr;
    base::DictValue change;
    if (!prior || *prior->Find("geometry") != *layer.Find("geometry")) {
      change.Set("geometry", layer.Find("geometry")->Clone());
      geometry.append(key).append(",");
    }
    const auto* old_ops = prior ? prior->FindList("ops") : nullptr;
    const auto& ops = *layer.FindList("ops");
    if (!old_ops || *old_ops != ops) {
      SetPaint(change, ops, old_ops);
      paint.append(key).append(",");
    }
    if (!change.empty()) {
      change.Set("id", *layer.FindInt("id"));
      layers.Append(std::move(change));
    }
  }
  base::DictValue assets;
  const auto& live = *state.FindDict("assets");
  for (auto [key, value] : live) {
    if (previous && old.FindDict("assets")->contains(key)) {
      continue;
    }
    auto* asset = value.GetIfList();
    // Only this attachment may introduce a pending transfer.
    if (!asset || asset->empty() || (*asset)[0] == "pending") {
      return {};
    }
    if ((*asset)[0] == "static") {
      if (!frame.images.contains(key) || key.size() != 64 ||
          asset->size() != 4 || !(*asset)[3].is_string()) {
        return {};
      }
      int width = (*asset)[1].GetIfInt().value_or(0);
      int height = (*asset)[2].GetIfInt().value_or(0);
      if (width <= 0 || width > 1024 || height <= 0 || height > 1024 ||
          (*asset)[3].GetString().size() !=
              (size_t{4} * width * height + 2) / 3 * 4) {
        return {};
      }
      auto pending = images.Pending(offers, key, width, height);
      if (!pending) {
        return {};
      }
      assets.Set(key, std::move(*pending));
    } else {
      assets.Set(key, value.Clone());
    }
  }
  LOG(INFO) << "gallium update commit=" << commit << " source=" << frame.source
            << " base=" << base_id << " order=" << message.contains("order")
            << " geometry=" << geometry << " paint=" << paint
            << " assets=" << assets.size();
  message.Set("layers", std::move(layers));
  message.Set("assets", std::move(assets));
  return base::WriteJson(message).value_or("");
}

void Stream(int socket, SessionServer& server, SocketStream& stream) {
  auto client = std::make_shared<Attachment>(server);
  auto ui = content::GetUIThreadTaskRunner();
  if (!client->event.is_valid() ||
      !ui->PostTask(FROM_HERE, base::BindOnce(&Attach, client))) {
    return;
  }
  pollfd fds[] = {{socket, POLLIN, 0}, {client->event.get(), POLLIN, 0}};
  std::shared_ptr<const Frame> previous;
  int base_id = 0;
  int view = 0;
  int video_layer = 0;
  int audio_player = -1;
  ImageGrants images;
  using Result = ImageGrants::Result;
  auto live = [&]() -> ImagePublication::Ptr {
    if (client->closed ||
        !Directory().Current(client->reconnect_id, client->generation)) {
      return nullptr;
    }
    base::AutoLock lock(client->lock);
    if ((client->video_revoked && client->video_revoked->IsSet()) ||
        (client->segment &&
         !client->segment->Current(base::TimeTicks::Now()))) {
      return nullptr;
    }
    return client->live;
  };
  auto standalone_current = [&](const MediaReceipt::Pin& queued) {
    base::AutoLock lock(client->lock);
    return MediaReceipt::StandaloneCurrent(queued, client->standalone);
  };
  auto current = [&](const ImagePublication::Ptr& render) {
    return render && render == live();
  };
  auto write = [&](std::string_view json) { return server.SendSnapshot(json); };
  std::deque<int> audio_views;
  std::deque<SentGrant> baselines;
  size_t audio_dropped = 0;
  auto read_command = [&]() -> bool {
    auto json = server.ReadCommand();
    if (!json) {
      return false;
    }
    auto command = base::JSONReader::ReadDict(*json, base::JSON_PARSE_RFC, 3);
    const auto* op = command ? command->FindString("op") : nullptr;
    if (op && *op == "need") {
      return images.Need(*json, live());
    }
    if (op && *op == "imageAck") {
      return images.Ack(*json, base::TimeTicks::Now());
    }
    if (command &&
        (command->contains("epoch") || command->contains("window") ||
         command->contains("ahead") || command->contains("seq")) &&
        !std::ranges::any_of(baselines, [&](const SentGrant& sent) {
          return sent.Matches(*command);
        })) {
      // A revocation can cross a wheel in flight. Never accept the stale
      // baseline or disconnect the new owner. Reset only the current lease.
      if (baselines.empty() ||
          command->FindInt("epoch") != baselines.back().epoch) {
        return true;
      }
      command = base::DictValue()
                    .Set("op", "reset")
                    .Set("view", baselines.back().view)
                    .Set("epoch", baselines.back().epoch);
    }
    if (command && command->FindString("op") &&
        *command->FindString("op") == "audioAck") {
      if (audio_views.empty() || command->size() != 2 ||
          command->FindInt("view") != audio_views.front()) {
        return false;
      }
      audio_views.pop_front();
    } else if (!command || ++client->queued > 128 ||
               !ui->PostTask(FROM_HERE, base::BindOnce(&Dispatch, client,
                                                       std::move(*command)))) {
      return false;
    }
    return true;
  };
  while (!client->closed) {
    const auto now = base::TimeTicks::Now();
    if (images.Expired(now)) {
      break;
    }
    int timeout = images.deadline.is_max()
                      ? -1
                      : (images.deadline - now).InMillisecondsRoundedUp();
    if (images.Ready() && current(images.sent)) {
      timeout = 0;
    }
    if (poll(fds, 2, timeout) < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    const auto turn = base::TimeTicks::Now();
    stream.deadline = std::min(images.deadline, turn + ImageGrants::kTimeout);
    if (images.Expired(turn) ||
        (fds[0].revents && !ReadCommandTurn(socket, read_command))) {
      break;
    }
    if (!fds[1].revents) {
      if (images.SendImages(current, write) == Result::kFailed) {
        break;
      }
      continue;
    }
    eventfd_t updates;
    Outbox next;
    {
      base::AutoLock lock(client->lock);
      if (HANDLE_EINTR(eventfd_read(client->event.get(), &updates)) < 0) {
        break;
      }
      next = std::exchange(client->pending, {});
    }
    if ((!next.state.empty() && !server.SendSnapshot(next.state)) ||
        (!next.clipboard.empty() && !server.SendSnapshot(next.clipboard)) ||
        (!next.file.empty() && !server.SendSnapshot(next.file))) {
      break;
    }
    // A takeover/reset may have revoked this reply during an earlier write.
    if (!next.inspection.empty() && !client->closed &&
        Directory().Current(client->reconnect_id, client->generation) &&
        client->inspection_ticket == next.ticket &&
        !server.SendSnapshot(next.inspection)) {
      break;
    }
    if (next.destroyed) {
      break;
    }
    auto frame = next.render ? next.render->frame : nullptr;
    if (next.reset || next.view != view ||
        (previous && frame &&
         (!images.CanContinue(*next.render) ||
          previous->state.FindInt("width") != frame->state.FindInt("width") ||
          previous->state.FindInt("height") !=
              frame->state.FindInt("height")))) {
      previous.reset();
      images.Reset();
      base_id = 0;
    }
    if (!next.audio.empty()) {
      const auto age = base::TimeTicks::Now().since_origin() -
                       base::Microseconds(next.audio_ticks);
      // Reserve the fifth slot for a stop even under PCM backpressure.
      auto publication = live();
      if (!previous || next.view != view || !publication ||
          publication->view != view ||
          publication->frame->video != previous->video ||
          next.video_layer != video_layer ||
          next.audio_player != audio_player ||
          next.audio_epoch != client->audio_epoch ||
          (frame && frame->state.contains("error")) ||
          audio_views.size() >= (next.audio_stop ? 5u : 4u) ||
          (!next.audio_stop && age > base::Milliseconds(100)) ||
          (!next.video_layer && !standalone_current(next.standalone))) {
        ++audio_dropped;
      } else {
        if (!server.SendSnapshot(next.audio)) {
          break;
        }
        audio_views.push_back(view);
      }
    }
    if (!frame) {
      if (images.SendImages(current, write) == Result::kFailed) {
        break;
      }
      continue;
    }
    const int commit = next.render->commit;
    ImageGrants::Offers offers;
    auto json =
        Update(*frame, commit, previous.get(), base_id, next.view, images,
               offers, next.video_layer, next.audio_player, next.scroll);
    if (previous && json.size() > kMaxSnapshotBytes) {
      base_id = 0;
      json = Update(*frame, commit, nullptr, 0, next.view, images, offers,
                    next.video_layer, next.audio_player, next.scroll);
    }
    if (json.empty() || json.size() > kMaxSnapshotBytes) {
      frame = Unsupported();
      json = Update(*frame, commit, nullptr, 0, next.view, images, offers);
    }
    const bool error = frame->state.contains("error");
    auto result = Result::kCancelled;
    if (!error) {
      result = images.Introduce(next.render, !base_id, json, current, write,
                                std::move(offers));
    } else if (current(next.render) && !write(json)) {
      break;
    }
    if (result == Result::kFailed) {
      break;
    }
    RememberGrant(baselines, next.view, commit,
                  result == Result::kSent ? next.scroll : std::nullopt);
    LOG(INFO) << "gallium wire commit=" << commit << " base=" << base_id
              << " updates=" << updates << " bytes=" << json.size()
              << " error=" << error << " view=" << next.view;
    if (result == Result::kCancelled) {
      previous.reset();
      images.Reset();
      base_id = 0;
    } else {
      view = next.view;
      video_layer = next.video_layer;
      audio_player = error ? -1 : next.audio_player;
      previous = std::move(frame);
      base_id = commit;
      // Continuous paint must not starve a still-referenced image.
      if (images.SendImages(current, write) == Result::kFailed) {
        break;
      }
    }
  }
  LOG(INFO) << "gallium audio worker drops=" << audio_dropped;
  client->closed = true;
  ui->PostTask(FROM_HERE, base::BindOnce(&Detach, client));
}

class BrowserClient final : public headless::HeadlessContentBrowserClient,
                            public mojom::PageExport {
 public:
  explicit BrowserClient(headless::HeadlessBrowserImpl* browser)
      : HeadlessContentBrowserClient(browser) {}

  void WillCreateURLLoaderFactory(
      content::BrowserContext*,
      content::RenderFrameHost* frame,
      int,
      URLLoaderFactoryType type,
      const url::Origin& origin,
      const net::IsolationInfo&,
      std::optional<int64_t>,
      ukm::SourceIdObj page,
      network::URLLoaderFactoryBuilder& builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*,
      bool*,
      bool*,
      network::mojom::URLLoaderFactoryOverridePtr*,
      scoped_refptr<base::SequencedTaskRunner>,
      bool network_service) override {
    if (network_service && frame &&
        type == URLLoaderFactoryType::kDocumentSubResource) {
      ObserveImageLoads(*frame, page.ToInt64(), origin, builder);
    }
  }

  // Headless adds privileged command handlers and requires trusted clients.
  // Use content's default: no embedder domains, no headless session.
  std::unique_ptr<content::DevToolsManagerDelegate>
  CreateDevToolsManagerDelegate() override {
    return nullptr;
  }

  void AppendExtraCommandLineSwitches(base::CommandLine* command,
                                      int id) override {
    HeadlessContentBrowserClient::AppendExtraCommandLineSwitches(command, id);
    command->CopySwitchesFrom(*base::CommandLine::ForCurrentProcess(),
                              {"gallium-image-retry"});
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            kDevelopmentExtension)) {
      command->AppendSwitch(kDevelopmentExtension);
    }
  }

  bool ShouldEnableStrictSiteIsolation() override {
    return base::CommandLine::ForCurrentProcess()->HasSwitch(
               kDevelopmentExtension) ||
           HeadlessContentBrowserClient::ShouldEnableStrictSiteIsolation();
  }

  // Only isolated worlds in ordinary web pages are supported. Never host an
  // extension document, including a blob with an extension precursor origin.
  bool DoesSiteRequireDedicatedProcess(content::BrowserContext* context,
                                       const GURL& site) override {
    return site.SchemeIs(extensions::kExtensionScheme) ||
           HeadlessContentBrowserClient::DoesSiteRequireDedicatedProcess(
               context, site);
  }
  bool CanCommitURL(content::RenderProcessHost* host,
                    const GURL& url) override {
    return !url.SchemeIs(extensions::kExtensionScheme) &&
           url::Origin::Create(url).scheme() != extensions::kExtensionScheme &&
           HeadlessContentBrowserClient::CanCommitURL(host, url);
  }

  void ExposeInterfacesToRenderer(service_manager::BinderRegistry* binders,
                                  blink::AssociatedInterfaceRegistry* registry,
                                  content::RenderProcessHost* host) override {
    HeadlessContentBrowserClient::ExposeInterfacesToRenderer(binders, registry,
                                                             host);
    auto* client = extensions::ExtensionsBrowserClient::Get();
    if (client && client->IsValidContext(host->GetBrowserContext())) {
      registry->AddInterface<extensions::mojom::RendererHost>(
          base::BindRepeating(
              &extensions::RendererStartupHelper::BindForRenderer,
              host->GetID()));
    }
  }
  void RegisterAssociatedInterfaceBindersForRenderFrameHost(
      content::RenderFrameHost& frame,
      blink::AssociatedInterfaceRegistry& registry) override {
    HeadlessContentBrowserClient::
        RegisterAssociatedInterfaceBindersForRenderFrameHost(frame, registry);
    auto* client = extensions::ExtensionsBrowserClient::Get();
    if (client && client->IsValidContext(frame.GetBrowserContext())) {
      registry.AddInterface<extensions::mojom::LocalFrameHost>(
          base::BindRepeating(
              [](content::RenderFrameHost* host,
                 mojo::PendingAssociatedReceiver<
                     extensions::mojom::LocalFrameHost> receiver) {
                extensions::ExtensionWebContentsObserver::BindLocalFrameHost(
                    std::move(receiver), host);
              },
              &frame));
    }
  }

  void BindHostReceiverForRenderer(
      content::RenderProcessHost* host,
      mojo::GenericPendingReceiver receiver) override {
    if (auto page = receiver.As<mojom::PageExport>()) {
      receivers_.Add(this, std::move(page), Endpoint{host->GetID(), {}});
    }
  }

  void Register(mojo::PendingRemote<mojom::ExportControl> control) override {
    auto& endpoint = receivers_.current_context();
    if (!endpoint.control) {
      endpoint.control.Bind(std::move(control),
                            content::GetUIThreadTaskRunner());
    }
  }

  void SegmentAppend(const base::UnguessableToken& frame,
                     const base::UnguessableToken& document,
                     const base::UnguessableToken& attachment,
                     int32_t index, int32_t request, int32_t bytes) override {
    auto* host = content::RenderFrameHost::FromFrameToken(
        {receivers_.current_context().process, blink::LocalFrameToken(frame)});
    if (host && host->GetDocumentToken().value() == document) {
      ObserveSegmentAppend(*host, attachment, index, request, bytes);
    }
  }

  void SegmentOutput(const base::UnguessableToken& frame,
                     const base::UnguessableToken& document,
                     const base::UnguessableToken& attachment,
                     int32_t player,
                     int32_t layer,
                     bool start,
                     SegmentOutputCallback reply) override {
    auto* host = content::RenderFrameHost::FromFrameToken(
        {receivers_.current_context().process, blink::LocalFrameToken(frame)});
    std::move(reply).Run(
        host && host->GetDocumentToken().value() == document &&
        SetSegmentOutput(*host, attachment, player, layer, start));
  }

  void Audio(int32_t layer,
             int32_t player,
             int32_t standalone_request,
             int32_t claim,
             int64_t ticks,
             const std::vector<int16_t>& samples,
             bool stop,
             AudioCallback receipt) override {
    std::move(receipt).Run(PublishAudio(receivers_.current_context().process,
                                        layer, player, standalone_request,
                                        claim, ticks, samples, stop));
  }

  void Snapshot(const viz::LocalSurfaceId& surface,
                int32_t commit,
                const std::string& json,
                const base::flat_map<int32_t, viz::SurfaceId>& slots,
                int32_t video_layer,
                int32_t player,
                int32_t video_request,
                mojom::PaintStampPtr stamp,
                SnapshotCallback receipt) override {
    base::ScopedClosureRunner received(std::move(receipt));
    auto frame = ParseCapture(commit, json, slots.size(),
                              {video_layer, player, video_request});
    if (!frame) {
      Publish(receivers_.current_context().process, surface, Unsupported(), {},
              0, std::move(stamp));
      return;
    }
    auto& endpoint = receivers_.current_context();
    Publish(endpoint.process, surface, std::move(frame), slots, json.size(),
            std::move(stamp), endpoint.control);
  }

 private:
  struct Endpoint {
    content::ChildProcessId process;
    mojo::SharedRemote<mojom::ExportControl> control;
  };
  mojo::ReceiverSet<mojom::PageExport, Endpoint> receivers_;
};

class RendererClient final : public headless::HeadlessContentRendererClient {
 public:
  void RenderThreadStarted() override { StartRendererExport(); }
};

class ContentClient final : public headless::HeadlessContentClient {
 public:
  void AddAdditionalSchemes(Schemes* schemes) override {
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            kDevelopmentExtension)) {
      schemes->standard_schemes.push_back(extensions::kExtensionScheme);
      schemes->extension_schemes.push_back(extensions::kExtensionScheme);
    }
  }
};

class MainDelegate final : public headless::HeadlessContentMainDelegate {
 public:
  explicit MainDelegate(std::unique_ptr<headless::HeadlessBrowserImpl> browser)
      : MainDelegate(browser.get(), std::move(browser)) {}

  content::ContentClient* CreateContentClient() override {
    return &content_client_;
  }
  void PreSandboxStartup() override {
    HeadlessContentMainDelegate::PreSandboxStartup();
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            kDevelopmentExtension)) {
      const auto pack = base::PathService::CheckedGet(base::DIR_ASSETS)
                            .Append("gallium_extensions.pak");
      CHECK(base::PathExists(pack));
      ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
          pack, ui::kScaleFactorNone);
      static base::NoDestructor<extensions::ChromeExtensionsClient> common;
      extensions::ExtensionsClient::Set(common.get());
    }
  }
  content::ContentBrowserClient* CreateContentBrowserClient() override {
    browser_client_ = std::make_unique<BrowserClient>(browser_);
    return browser_client_.get();
  }
  content::ContentRendererClient* CreateContentRendererClient() override {
    renderer_client_ =
        base::CommandLine::ForCurrentProcess()->HasSwitch(kDevelopmentExtension)
            ? CreateExtensionRenderer()
            : std::make_unique<RendererClient>();
    return renderer_client_.get();
  }

 private:
  MainDelegate(headless::HeadlessBrowserImpl* ptr,
               std::unique_ptr<headless::HeadlessBrowserImpl>&& browser)
      : HeadlessContentMainDelegate(std::move(browser)), browser_(ptr) {}
  const raw_ptr<headless::HeadlessBrowserImpl> browser_;
  std::unique_ptr<BrowserClient> browser_client_;
  ContentClient content_client_;
  std::unique_ptr<content::ContentRendererClient> renderer_client_;
};

void Serve(base::ScopedFD client) {
  SocketStream stream(client.get());
  SessionServer server(stream, SessionBuildId());
  while (server.ServeOne(Directory()) == SessionStatus::kOk) {
    if (!server.selected().empty()) {
      Stream(client.get(), server, stream);
      Directory().Release(server.reconnect_id(), server.generation());
      break;
    }
  }
  --g_clients;
}

base::ScopedFD UnixSocket(int type) {
  base::ScopedFD descriptor(socket(AF_UNIX, type | SOCK_CLOEXEC, 0));
  PCHECK(descriptor.is_valid());
  return descriptor;
}

void NotifyReady() {
  std::string path = base::Environment().GetVar("NOTIFY_SOCKET").value_or("");
  bool abstract = path.starts_with('@');
  net::SockaddrStorage address;
  CHECK(net::FillUnixAddress(std::string_view(path).substr(abstract ? 1 : 0),
                             abstract, &address));
  auto notify = UnixSocket(SOCK_DGRAM);
  constexpr std::string_view ready = "READY=1";
  PCHECK(sendto(notify.get(), ready.data(), ready.size(), 0, address.addr(),
                address.addr_len) == static_cast<ssize_t>(ready.size()));
}

void CheckPrivateDirectory(const std::string& path) {
  struct stat info;
  PCHECK(lstat(path.c_str(), &info) == 0);
  CHECK(S_ISDIR(info.st_mode) && info.st_uid == getuid() &&
        !(info.st_mode & 0077));
}

void Listen() {
  const auto runtime = RuntimeDirectory();
  CheckPrivateDirectory(runtime.DirName().value());
  CheckPrivateDirectory(runtime.value());
  std::string path = runtime.Append("server.sock").value();
  net::SockaddrStorage address;
  CHECK(net::FillUnixAddress(path, false, &address));
  auto listener = UnixSocket(SOCK_STREAM);
  // RuntimeDirectory belongs to the unit. Never unlink another listener.
  PCHECK(bind(listener.get(), address.addr(), address.addr_len) == 0);
  PCHECK(chmod(path.c_str(), 0600) == 0);
  PCHECK(listen(listener.get(), kMaxClients) == 0);
  NotifyReady();

  for (;;) {
    base::ScopedBlockingCall blocking(FROM_HERE,
                                      base::BlockingType::WILL_BLOCK);
    base::ScopedFD client(
        HANDLE_EINTR(accept4(listener.get(), nullptr, nullptr, SOCK_CLOEXEC)));
    PCHECK(client.is_valid());
    if (g_clients.load() >= kMaxClients) {
      continue;
    }
    ++g_clients;
    if (!base::ThreadPool::PostTask(
            FROM_HERE, kSocketTasks,
            base::BindOnce(&Serve, std::move(client)))) {
      return;
    }
  }
}

void ServeProfile(headless::HeadlessBrowserContextImpl* profile, bool ready) {
  if (!ready) {
    auto* browser = profile->browser();
    browser->BrowserMainThread()->PostTask(
        FROM_HERE,
        base::BindOnce(&headless::HeadlessBrowserImpl::ShutdownWithExitCode,
                       browser->GetWeakPtr(), EXIT_FAILURE));
    return;
  }
  StartTabs(profile);
  base::ThreadPool::PostTask(FROM_HERE, kSocketTasks, base::BindOnce(&Listen));
}

void OnBrowserStart(headless::HeadlessBrowser* browser) {
  auto* context = browser->CreateBrowserContext();
  CHECK(context);
  auto* profile = headless::HeadlessBrowserContextImpl::From(context);
  CHECK(!profile->IsOffTheRecord()) << "Gallium requires --user-data-dir";
  LOG(INFO) << "gallium shared profile=" << profile->GetPath();
  browser->SetDefaultBrowserContext(context);
  const auto& command = *base::CommandLine::ForCurrentProcess();
  if (command.HasSwitch(kDevelopmentExtension)) {
    if (!command.GetSwitchValueNative(kDevelopmentExtension).empty() ||
        !content::SiteIsolationPolicy::UseDedicatedProcessesForAllSites()) {
      LOG(ERROR) << "Development extension requires site isolation and accepts "
                    "no path";
      ServeProfile(profile, false);
      return;
    }
    StartDevelopmentExtensions(
        profile, base::BindOnce(&ServeProfile, base::Unretained(profile)));
    return;
  }
  ServeProfile(profile, true);
}

}  // namespace

base::FilePath RuntimeDirectory() {
  return base::FilePath("/run/user")
      .Append(base::NumberToString(getuid()))
      .Append("gallium");
}
}  // namespace gallium

int main(int argc, const char** argv) {
  base::CommandLine::Init(argc, argv);
  const bool child =
      base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kProcessType);
  std::unique_ptr<headless::HeadlessBrowserImpl> browser;
  if (!child) {
    // Keep Chromium's render clock without opening a host playback device.
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        "disable-audio-output");
    browser = std::make_unique<headless::HeadlessBrowserImpl>(
        base::BindOnce(&gallium::OnBrowserStart));
  }
  gallium::MainDelegate delegate(std::move(browser));
  content::ContentMainParams params(&delegate);
  params.argc = argc;
  params.argv = argv;
  int result = content::ContentMain(std::move(params));
  if (child) {
    base::Process::TerminateCurrentProcessImmediately(result);
  }
  return result;
}
