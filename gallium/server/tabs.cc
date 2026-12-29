// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/tabs.h"

#include <sys/eventfd.h>

#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <utility>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/posix/eintr_wrapper.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "components/input/render_input_router.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"  // nogncheck
#include "content/browser/renderer_host/render_widget_host_view_base.h"  // nogncheck
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/media_player_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/extensions_browser_client.h"
#include "gallium/protocol/session.h"
#include "gallium/server/compose.h"
#include "gallium/server/files.h"
#include "gallium/server/image_grants.h"
#include "gallium/server/image_load.h"
#include "gallium/server/input.h"
#include "gallium/server/inspector.h"
#include "headless/lib/browser/headless_browser_context_impl.h"
#include "headless/lib/browser/headless_permission_manager.h"
#include "headless/lib/browser/headless_web_contents_impl.h"
#include "headless/public/headless_browser_context.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/input/input_event_result.mojom.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "url/gurl.h"

namespace gallium {
namespace {
using Client = std::shared_ptr<Attachment>;
using Page = headless::HeadlessWebContentsImpl;
constexpr size_t kMaxUrl = 16 * 1024;
constexpr size_t kMaxText = 64 * 1024;
constexpr size_t kMaxTabs = 32;
constexpr gfx::Rect kBounds(960, 540);

// All session state, including assignment and dispatch, lives on browser UI.
headless::HeadlessBrowserContext* g_context = nullptr;
int g_next_view = 0;
int g_sequence = 0;
int g_epoch = 0;
int g_ticket = 0;
uint64_t g_fence = 0;
struct Session;

using Host = content::RenderFrameHost;
using Widget = content::RenderWidgetHostImpl;

// Same-widget local frames contribute to one export, not separate slots.
Host* WidgetRoot(Host* host) {
  while (host && host->GetParent() &&
         host->GetParent()->GetRenderWidgetHost() ==
             host->GetRenderWidgetHost()) {
    host = host->GetParent();
  }
  return host;
}

Host* EmbeddingRoot(Host* host) {
  return WidgetRoot(host->GetParent());
}

bool InScope(Host* host, Host* main) {
  if (host->GetMainFrame() != main) {
    return false;
  }
  for (int hops = 0; host && host != main && hops < kMaxFrameHops; ++hops) {
    host = EmbeddingRoot(host);
  }
  return host == main;
}

viz::SurfaceId Current(Host* host) {
  if (!host->IsActive() || !host->IsRenderFrameLive()) {
    return {};
  }
  auto* widget = Widget::From(host->GetRenderWidgetHost());
  if (host->GetParent() && host->GetParent()->GetRenderWidgetHost() == widget) {
    return {};
  }
  auto* view = widget->GetView();
  if (!view || view->GetFrameSinkId() != widget->GetFrameSinkId()) {
    return {};
  }
  return viz::SurfaceId(view->GetFrameSinkId(), view->GetLocalSurfaceId());
}

struct Capture {
  blink::DocumentToken document;
  viz::SurfaceId surface;
  std::shared_ptr<const Frame> frame;
  base::flat_map<int, viz::SurfaceId> slots;
  size_t bytes;
  std::optional<ScrollBand> band;
  uint64_t paint;
  uint64_t fence;
  mojo::SharedRemote<mojom::ExportControl> control;
};

using Status = blink::mojom::PermissionStatus;
using PermissionReply =
    base::OnceCallback<void(const std::vector<content::PermissionResult>&)>;

class Tab final : public content::WebContentsObserver,
                  public content::RenderWidgetHost::InputEventObserver,
                  public content::RenderWidgetHostObserver {
 public:
  Tab(Session& session, content::WebContents* contents, int id)
      : WebContentsObserver(contents),
        files(contents),
        view(id),
        session_(session) {
    if (auto* client = extensions::ExtensionsBrowserClient::Get()) {
      client->CreateExtensionWebContentsObserver(contents);
    }
  }

  ~Tab() override {
    if (segment_pin_) {
      segment_pin_->Revoke();
    }
    StopInspection();
    StopObserving();
  }

  std::string Title() const {
    std::string title;
    base::TruncateUTF8ToByteSize(base::UTF16ToUTF8(web_contents()->GetTitle()),
                                 4096, &title);
    std::erase(title, '\0');
    return title;
  }

  void Select(const Client& client, bool claim_if_free = true);
  bool CurrentLease(const Client& client, int epoch) const {
    return grant_ && grant_->epoch == epoch && controller.lock() == client;
  }
  void CancelInput();
  void Forward(base::DictValue command);
  void State(const Client& client);
  void Render(const Client& client, bool reset);
  void Update(std::shared_ptr<const Frame> frame,
              InputSlots slots = {},
              const Capture* candidate = nullptr);
  void Receive(Host* host, Capture capture);
  bool SegmentOutput(const base::UnguessableToken& attachment,
                     Video video,
                     bool start);
  std::optional<Video> AudioOwner(content::ChildProcessId process,
                                  int layer,
                                  int player,
                                  int standalone_request,
                                  bool probe,
                                  bool stop);
  void Refresh(Host* deleted = nullptr);
  void Copy(const Client& client, int intent, bool cut);
  void Release(const Client& client);

  Status PermissionStatus(Host* frame) const;
  void RequestPermission(Host* frame, PermissionReply reply);
  void AnswerPermission(const base::DictValue& command);
  void ResetPermission();
  void Inspect(const Client& client, const base::DictValue& command);
  void StopInspection();
  void CancelPrompts() {
    StopInspection();
    files.Cancel();
    ResetPermission();
  }

  Files files;
  const int view;
  std::weak_ptr<Attachment> controller;
  int claim = 0;

 private:
  bool Inspectable(const Client& client);
  bool UpdateTicket(const Client& client);
  void EndInspection(const Client& client);
  void Inspected(base::ListValue rows, base::ListValue lines);
  int ticket_ = 0;
  viz::SurfaceId inspection_root_;
  std::set<int64_t> navigating_;
  std::unique_ptr<Inspector> inspector_;
  base::TimeTicks last_inspection_;
  base::OneShotTimer inspection_timer_;
  Host* Live(const viz::SurfaceId& surface);
  void Dispatch();
  void Query(const viz::SurfaceId& surface, gfx::PointF point);
  void Hit(viz::SurfaceId parent,
           gfx::PointF point,
           const viz::FrameSinkId& sink,
           const gfx::PointF& local);
  void Finish(Host* target, gfx::PointF point);
  void StopObserving();
  void Complete();
  void Flush(uint64_t tag);
  void Flushed(uint64_t tag);
  InputDrains<Widget> drains_;
  bool consumed_ = false;
  std::optional<blink::DocumentToken> uncertain_document_;
  std::optional<blink::DocumentToken> painted_document_;
  bool paint_failed_ = false;
  uint64_t high_water_ = 0;
  void DropFlush(uint64_t tag);
  void CloseAttachments();
  void Revoke();
  bool RetireLease();
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override;
  void OnInputEventAck(const content::RenderWidgetHost& host,
                       blink::mojom::InputEventResultSource source,
                       blink::mojom::InputEventResultState state,
                       const blink::WebInputEvent& event) override;
  raw_ptr<content::RenderWidgetHost> observed_ = nullptr;
  std::optional<ScrollGrant> grant_;
  WheelFence fence_;
  uint64_t paint_ = 0;
  base::TimeTicks wheel_time_;
  MediaPlayers players_;
  int audio_player_ = -1;
  int audio_request_ = -1;
  MediaReceipt::Pin CurrentStandalone(int player, int request, bool stop);
  void StandaloneRevoked(blink::DocumentToken document, int player, int request);
  std::shared_ptr<SegmentReceipts::Pin> segment_pin_;
  base::UnguessableToken segment_attachment_;
  std::optional<blink::DocumentToken> segment_document_;
  Video segment_video_;
  base::OneShotTimer segment_expiry_;
  void EndSegment(const base::UnguessableToken& attachment);
  bool CurrentVideo(bool pcm,
                    std::shared_ptr<const base::AtomicFlag>* pin = nullptr);
  void VideoRevoked(blink::DocumentToken document, Video video);
  void MediaMetadataChanged(const MediaPlayerInfo& info,
                            const content::MediaPlayerId& id) override;
  void MediaStartedPlaying(const MediaPlayerInfo& info,
                           const content::MediaPlayerId& id) override;
  void MediaStoppedPlaying(const MediaPlayerInfo& info,
                           const content::MediaPlayerId& id,
                           MediaStoppedReason reason) override;
  void MediaDestroyed(const content::MediaPlayerId& id) override;
  void RenderFrameDeleted(Host* host) override;
  void DidStartLoading() override;
  void DidStopLoading() override;
  void DidStartNavigation(content::NavigationHandle* navigation) override {
    if (navigation->IsInPrimaryMainFrame()) {
      navigating_.insert(navigation->GetNavigationId());
      EndSegment(segment_attachment_);
      if (auto owner = controller.lock();
          owner && owner->view == view && latest_ &&
          (latest_->video.layer || audio_player_ >= 0)) {
        Render(owner, true);
      }
      StopInspection();
      if (auto client = controller.lock(); client && client->view == view) {
        State(client);
      }
    }
    if (grant_ && navigation->IsSameDocument() && !fence_.tag) {
      // A history change during a press does not release the button.
      const bool resume = RetireLease();
      auto owner = controller.lock();
      if (owner && !owner->closed && owner->view == view) {
        Render(owner, true);
      }
      if (resume) {
        Dispatch();
      }
    } else if (grant_) {
      CancelInput();
    }
    if (navigation->IsInPrimaryMainFrame()) {
      CancelPrompts();
    }
  }
  void DidFinishNavigation(content::NavigationHandle*) override;
  void TitleWasSet(content::NavigationEntry*) override;
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override;
  void WebContentsDestroyed() override;
  void DidOpenRequestedURL(content::WebContents* child,
                           content::RenderFrameHost*,
                           const GURL&,
                           const content::Referrer&,
                           ui::mojom::WindowOpenDisposition,
                           ui::PageTransition,
                           bool,
                           bool) override;
  void OnTextCopiedToClipboard(content::RenderFrameHost* frame,
                               const std::u16string& text) override;

  void ResolvePermission(Status decision);
  Status decision_ = Status::ASK;
  std::optional<blink::DocumentToken> permission_document_;
  std::string permission_token_;
  PermissionReply permission_reply_;
  base::OneShotTimer permission_timer_;
  base::TimeTicks permission_gesture_;
  const base::raw_ref<Session> session_;
  std::map<content::GlobalRenderFrameHostId, Capture> captures_;
  std::shared_ptr<const Frame> latest_;
  int commit_ = 0;
  InputState input_;
  InputSlots slots_;
  viz::SurfaceId root_;
  // Earliest presentation still valid for the current documents and placements.
  int generation_ = 0;
  std::deque<base::DictValue> commands_;
  base::OneShotTimer timeout_;
  int intent_ = 0;
  base::TimeTicks copy_deadline_;
  base::WeakPtrFactory<Tab> segment_callbacks_{this};
  base::WeakPtrFactory<Tab> queries_{this};
  base::WeakPtrFactory<Tab> flush_callbacks_{this};
};

struct Session {
  explicit Session(uint64_t id) : id(id) {}
  const uint64_t id;
  std::map<int, std::unique_ptr<Tab>> tabs;
  std::set<Client> clients;
  int selected = 0;

  Tab& Add(content::WebContents* contents, int reserved) {
    auto tab = std::make_unique<Tab>(*this, contents, reserved);
    int view = tab->view;
    return *tabs.emplace(view, std::move(tab)).first->second;
  }

  Tab* NewTab() {
    if (tabs.size() >= kMaxTabs || !Issue(g_next_view)) {
      return nullptr;
    }
    const int reserved = g_next_view;
    headless::HeadlessWebContents::CreateParams params(g_context,
                                                       GURL("about:blank"));
    params.window_bounds = kBounds;
    auto* page = Page::From(g_context->CreateWebContents(params));
    return page ? &Add(page->web_contents(), reserved) : nullptr;
  }

  base::ListValue TabList() const {
    base::ListValue list;
    for (const auto& [view, tab] : tabs) {
      list.Append(base::DictValue()
                      .Set("view", view)
                      .Set("title", tab->Title())
                      .Set("claimed", !tab->controller.expired()));
    }
    return list;
  }

  void ShowList(const Client& client);

  void Notify() {
    for (const auto& client : clients) {
      auto found = tabs.find(client->view);
      if (found != tabs.end()) {
        found->second->State(client);
      } else if (!client->view) {
        ShowList(client);
      }
    }
  }
};

auto& Sessions() {
  static base::NoDestructor<std::map<uint64_t, Session>> sessions;
  return *sessions;
}

Tab* PrimaryTab(Host* frame) {
  for (auto& [id, session] : Sessions()) {
    for (auto& [view, tab] : session.tabs) {
      if (tab->web_contents()->GetPrimaryMainFrame() == frame) {
        return tab.get();
      }
    }
  }
  return nullptr;
}

class Permissions final : public headless::HeadlessPermissionManager {
 public:
  void RequestPermissionsFromCurrentDocument(
      Host* frame,
      const content::PermissionRequestDescription& request,
      PermissionReply reply) override {
    if (request.permissions.size() == 1 && request.user_gesture &&
        !request.embedded_permission_request_descriptor &&
        IsWindowManagement(request.permissions.front())) {
      if (auto* tab = PrimaryTab(frame)) {
        tab->RequestPermission(frame, std::move(reply));
        return;
      }
    }
    std::move(reply).Run(std::vector<content::PermissionResult>(
        request.permissions.size(), content::PermissionResult(Status::DENIED)));
  }

  content::PermissionResult GetPermissionResultForCurrentDocument(
      const blink::mojom::PermissionDescriptorPtr& descriptor,
      Host* frame,
      bool include_device) override {
    if (IsWindowManagement(descriptor)) {
      auto* tab = PrimaryTab(frame);
      return content::PermissionResult(tab ? tab->PermissionStatus(frame)
                                           : Status::DENIED);
    }
    // Preserve headless GPU behavior, but do not advertise unavailable prompts.
    if (descriptor && blink::PermissionDescriptorToPermissionType(descriptor) ==
                          blink::PermissionType::GPU) {
      return HeadlessPermissionManager::GetPermissionResultForCurrentDocument(
          descriptor, frame, include_device);
    }
    return content::PermissionResult(Status::DENIED);
  }

  void ResetPermission(blink::PermissionType type,
                       const GURL& requesting,
                       const GURL& embedding) override {
    if (type != blink::PermissionType::WINDOW_MANAGEMENT ||
        requesting != embedding) {
      return;
    }
    for (auto& [id, session] : Sessions()) {
      for (auto& [view, tab] : session.tabs) {
        if (tab->web_contents()
                ->GetPrimaryMainFrame()
                ->GetLastCommittedOrigin()
                .GetURL() == requesting) {
          tab->ResetPermission();
        }
      }
    }
  }

 private:
  static bool IsWindowManagement(
      const blink::mojom::PermissionDescriptorPtr& descriptor) {
    return descriptor && !descriptor->extension &&
           blink::PermissionDescriptorToPermissionType(descriptor) ==
               blink::PermissionType::WINDOW_MANAGEMENT;
  }
};

Status Tab::PermissionStatus(Host* frame) const {
  auto owner = controller.lock();
  const auto& origin = frame->GetLastCommittedOrigin();
  if (!owner || owner->closed || owner->view != view ||
      !Directory().Current(owner->reconnect_id, owner->generation) ||
      !frame->IsActive() || !frame->IsRenderFrameLive() ||
      !origin.GetURL().SchemeIsHTTPOrHTTPS() ||
      !origin.IsSameOriginWith(web_contents()->GetVisibleURL()) ||
      web_contents()->GetVisibleURL().spec().size() > kMaxUrl ||
      !network::IsOriginPotentiallyTrustworthy(origin) ||
      !frame->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kWindowManagement)) {
    return Status::DENIED;
  }
  return permission_document_ == frame->GetDocumentToken() ? decision_
                                                           : Status::ASK;
}

void Tab::RequestPermission(Host* frame, PermissionReply reply) {
  Status status = PermissionStatus(frame);
  if (status != Status::ASK || permission_reply_ ||
      permission_gesture_ <= base::TimeTicks::Now() ||
      web_contents()->GetFocusedFrame() != frame ||
      web_contents()->GetController().GetPendingEntry() ||
      !frame->ConsumeTransientUserActivation()) {
    std::move(reply).Run({content::PermissionResult(
        status == Status::GRANTED ? status : Status::DENIED)});
    return;
  }
  permission_gesture_ = {};
  permission_document_ = frame->GetDocumentToken();
  permission_reply_ = std::move(reply);
  permission_token_ = base::UnguessableToken::Create().ToString();
  permission_timer_.Start(FROM_HERE, base::Seconds(30), this,
                          &Tab::ResetPermission);
  State(controller.lock());
}

void Tab::AnswerPermission(const base::DictValue& command) {
  auto* token = command.FindString("token");
  auto* action = command.FindString("action");
  auto* frame = web_contents()->GetPrimaryMainFrame();
  if (!permission_reply_ || !token || *token != permission_token_) {
    return;
  }
  if (command.size() != 5 || !action ||
      (*action != "allow" && *action != "deny") ||
      permission_timer_.desired_run_time() <= base::TimeTicks::Now() ||
      PermissionStatus(frame) != Status::ASK ||
      permission_document_ != frame->GetDocumentToken() ||
      web_contents()->GetFocusedFrame() != frame ||
      web_contents()->GetController().GetPendingEntry()) {
    ResetPermission();
    return;
  }
  ResolvePermission(*action == "allow" ? Status::GRANTED : Status::DENIED);
}

void Tab::ResolvePermission(Status decision) {
  permission_timer_.Stop();
  permission_token_.clear();
  decision_ = decision;
  if (auto reply = std::move(permission_reply_)) {
    auto owner = controller.lock();
    if (owner && !owner->closed && owner->view == view &&
        !web_contents()->IsBeingDestroyed()) {
      State(owner);
    }
    std::move(reply).Run({content::PermissionResult(decision)});
  }
}

void Tab::ResetPermission() {
  permission_gesture_ = {};
  permission_document_.reset();
  ResolvePermission(Status::ASK);
}

void Session::ShowList(const Client& client) {
  client->RevokeRender();
  client->view = 0;
  Directory().Remember(client->reconnect_id, client->generation, 0);
  auto state = base::WriteJson(base::DictValue()
                                   .Set("kind", "state")
                                   .Set("view", 0)
                                   .Set("tabs", TabList())
                                   .Set("url", "")
                                   .Set("title", "")
                                   .Set("back", false)
                                   .Set("forward", false)
                                   .Set("loading", false)
                                   .Set("control", false)
                                   .Set("claim", 0));
  base::AutoLock lock(client->lock);
  client->pending = {};
  client->pending.reset = true;
  client->pending.state = std::move(*state);
  client->Wake();
}

void Destroyed(const Client& client) {
  base::AutoLock lock(client->lock);
  client->pending = {};
  client->live.reset();
  client->pending.destroyed = true;
  client->pending.state = R"({"kind":"sessionDestroyed"})";
  client->Wake();
}

bool Tab::Inspectable(const Client& client) {
  if (!client || client->closed || client->selecting || client->view != view ||
      !claim || controller.lock() != client || !navigating_.empty() ||
      !Directory().Current(client->reconnect_id, client->generation)) {
    return false;
  }
  auto* main = web_contents()->GetPrimaryMainFrame();
  auto capture = captures_.find(main->GetGlobalId());
  return !main->GetWebUI() &&
         main->GetLastCommittedURL().spec().size() <= kMaxUrl &&
         main->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() &&
         !main->GetLastCommittedOrigin().opaque() &&
         main->GetLastCommittedURL() == web_contents()->GetVisibleURL() &&
         Live(root_) == main && capture != captures_.end() &&
         capture->second.surface == root_ && capture->second.paint &&
         capture->second.document == main->GetDocumentToken() &&
         uncertain_document_ != capture->second.document;
}

void Tab::StopInspection() {
  if (auto client = controller.lock(); client && ticket_) {
    int expected = ticket_;
    client->inspection_ticket.compare_exchange_strong(expected, 0);
    base::AutoLock lock(client->lock);
    if (client->pending.ticket == ticket_) {
      client->pending.inspection.clear();
    }
  }
  ticket_ = 0;
  inspection_timer_.Stop();
  inspector_.reset();
}

bool Tab::UpdateTicket(const Client& client) {
  if (controller.lock() != client) {
    return false;
  }
  int previous = ticket_;
  if (!Inspectable(client)) {
    StopInspection();
  } else if (!ticket_ || root_ != inspection_root_) {
    StopInspection();
    if (Issue(g_ticket)) {
      inspection_root_ = root_;
      client->inspection_ticket = ticket_ = g_ticket;
    }
  }
  return previous != ticket_;
}

void Tab::EndInspection(const Client& client) {
  StopInspection();
  if (!client->closed && client->view == view && controller.lock() == client) {
    State(client);
  }
}

void Tab::Inspect(const Client& client, const base::DictValue& command) {
  auto* action = command.FindString("action");
  if (!action || command.size() != 5 || !ticket_ ||
      command.FindInt("ticket") != ticket_ || !Inspectable(client) ||
      root_ != inspection_root_) {
    return;
  }
  if (*action == "close") {
    EndInspection(client);
    return;
  }
  if (*action != (inspector_ ? "refresh" : "open")) {
    return;
  }
  auto now = base::TimeTicks::Now();
  auto delay = last_inspection_ + base::Milliseconds(200) - now;
  if (delay.is_positive()) {
    if (!inspection_timer_.IsRunning()) {
      inspection_timer_.Start(
          FROM_HERE, delay,
          base::BindOnce(&Tab::Inspect, base::Unretained(this), client,
                         command.Clone()));
    }
    return;
  }
  inspection_timer_.Stop();
  last_inspection_ = now;
  if (!inspector_) {
    inspector_ = std::make_unique<Inspector>(
        *web_contents()->GetPrimaryMainFrame(),
        base::BindRepeating(&Tab::Inspectable, base::Unretained(this), client),
        base::BindOnce(&Tab::EndInspection, base::Unretained(this), client));
    if (!inspector_->Start()) {
      EndInspection(client);
      return;
    }
  }
  inspector_->Snapshot(base::BindOnce(&Tab::Inspected, base::Unretained(this)));
}

void Tab::Inspected(base::ListValue rows, base::ListValue lines) {
  auto client = controller.lock();
  if (!ticket_ || !Inspectable(client) || inspection_root_ != root_) {
    return;
  }
  auto json = base::WriteJson(base::DictValue()
                                  .Set("kind", "inspection")
                                  .Set("view", view)
                                  .Set("claim", claim)
                                  .Set("ticket", ticket_)
                                  .Set("dom", std::move(rows))
                                  .Set("console", std::move(lines)));
  if (!json || json->size() > 256 * 1024) {
    return;
  }
  base::AutoLock lock(client->lock);
  client->pending.view = view;
  client->pending.ticket = ticket_;
  client->pending.inspection = std::move(*json);
  client->Wake();
}

void Tab::State(const Client& client) {
  auto& contents = *web_contents();
  auto& history = contents.GetController();
  const auto& url = contents.GetVisibleURL().spec();
  auto fields = base::DictValue()
                    .Set("kind", "state")
                    .Set("view", view)
                    .Set("url", url.size() <= kMaxUrl ? url : "")
                    .Set("title", Title())
                    .Set("tabs", session_->TabList())
                    .Set("back", history.CanGoBack())
                    .Set("forward", history.CanGoForward())
                    .Set("loading", contents.IsLoading())
                    .Set("control", controller.lock() == client)
                    .Set("claim", controller.lock() == client ? claim : 0);
  UpdateTicket(client);
  if (ticket_ && controller.lock() == client) {
    fields.Set("ticket", ticket_);
  }
  if (permission_reply_ && controller.lock() == client) {
    fields.Set("windowManagement",
               base::DictValue()
                   .Set("origin", contents.GetPrimaryMainFrame()
                                      ->GetLastCommittedOrigin()
                                      .Serialize())
                   .Set("token", permission_token_));
  }
  auto state = base::WriteJson(fields);
  LOG(INFO) << "gallium state view=" << view
            << " loading=" << contents.IsLoading()
            << " tabs=" << session_->tabs.size();
  base::AutoLock lock(client->lock);
  auto& pending = client->pending;
  if (controller.lock() != client) {
    pending.audio.clear();
    pending.file.clear();
  }
  if (pending.view && pending.view != view) {
    pending = {};
  }
  pending.view = view;
  pending.state = std::move(*state);
  client->Wake();
}

void Tab::CloseAttachments() {
  for (const auto& client : session_->clients) {
    if (client->view == view) {
      client->closed = true;
      client->Wake();
    }
  }
}

void Tab::Render(const Client& client, bool reset) {
  if (client->selecting) {
    return;
  }
  const int previous_ticket = ticket_;
  if (reset && controller.lock() == client) {
    StopInspection();
  }
  if (UpdateTicket(client) || previous_ticket != ticket_) {
    State(client);
  }
  auto frame = latest_;
  if (frame && frame->has_inline_draw) {
    auto* main = web_contents()->GetPrimaryMainFrame();
    if (frame->InlineRevoked() || !slots_.empty() || !navigating_.empty() ||
        !main->IsActive() || Live(root_) != main ||
        frame->origin != ImageOrigin{root_, main->GetFrameToken().value(),
                                     main->GetDocumentToken().value()}) {
      frame = Unsupported();
      reset = true;
    }
  }
  if (reset && !Issue(g_sequence)) {
    CloseAttachments();
    return;
  }
  std::shared_ptr<const base::AtomicFlag> pin;
  if (frame && frame->video.layer &&
      (controller.lock() != client || client->view != view || !claim ||
       client->closed ||
       !Directory().Current(client->reconnect_id, client->generation) ||
       !CurrentVideo(false, &pin))) {
    frame = WithoutVideo(*frame);
  }
  const int layer = frame ? frame->video.layer : 0;
  int standalone = -1;
  MediaReceipt::Pin audio_pin;
  if (audio_player_ >= 0 && controller.lock() == client &&
      client->view == view) {
    audio_pin = CurrentStandalone(audio_player_, audio_request_, false);
    if (audio_pin) {
      standalone = audio_player_;
    } else {
      audio_player_ = audio_request_ = -1;
      reset = true;
    }
  }
  base::AutoLock lock(client->lock);
  auto& pending = client->pending;
  pending.view = view;
  if (client->live && (!frame || client->live->frame->video != frame->video)) {
    reset = true;
  }
  if (reset || (!layer && standalone < 0)) {
    ++client->audio_epoch;
    pending.audio.clear();
    pending.audio_stop = false;
  }
  pending.video_layer = layer;
  pending.audio_player = standalone;
  client->standalone = std::move(audio_pin);
  client->video_revoked = std::move(pin);
  client->segment = frame && frame->video.request == mojom::kSegmentVideo
                        ? segment_pin_
                        : nullptr;
  if (reset) {
    client->audio_since =
        base::TimeTicks::Now().since_origin().InMicroseconds();
  }
  pending.reset |= reset || (latest_ && latest_->state.contains("error"));
  pending.scroll = controller.lock() == client ? grant_ : std::nullopt;
  client->live =
      frame ? ImagePublication::Publish(
                  frame, view, controller.lock() == client ? claim : 0,
                  reset ? g_sequence : commit_, reset ? nullptr : client->live)
            : nullptr;
  pending.render = client->live;
  client->Wake();
}

void Tab::Select(const Client& client, bool claim_if_free) {
  client->RevokeRender();
  client->selecting = true;
  if (claim_if_free && controller.expired()) {
    controller = client;
  }
  client->view = session_->selected = view;
  Directory().Remember(client->reconnect_id, client->generation, view);
  if (controller.lock() == client) {
    CancelInput();
    CancelPrompts();
    if (!Issue(claim)) {
      client->selecting = false;
      CloseAttachments();
      return;
    }
    LOG(INFO) << "gallium control view=" << view << " claim=" << claim;
    web_contents()->Focus();
    web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost()->Focus();
  }
  // Queue the selected view and its claim before any render can wake the
  // worker. Force the first render to be a baseline even on cached paint.
  State(client);
  Refresh();
  client->selecting = false;
  Render(client, true);
}

void Tab::StopObserving() {
  if (observed_) {
    observed_->RemoveInputEventObserver(this);
    observed_->RemoveObserver(this);
    observed_ = nullptr;
  }
}

void Tab::RenderWidgetHostDestroyed(content::RenderWidgetHost*) {
  StopObserving();
  CancelInput();
}

void Tab::Revoke() {
  StopObserving();
  fence_ = {};
  grant_.reset();
}

bool Tab::RetireLease() {
  Revoke();
  if (!RetireWheels(commands_)) {
    return false;
  }
  queries_.InvalidateWeakPtrs();
  timeout_.Stop();
  return !commands_.empty();
}

void Tab::CancelInput() {
  const bool uncertain = fence_.tag != 0;
  const bool withdraw = grant_.has_value();
  Revoke();
  intent_ = 0;
  queries_.InvalidateWeakPtrs();
  timeout_.Stop();
  commands_.clear();
  input_.Cancel();
  if (uncertain) {
    // A lost tag cannot certify either the old snapshot or an intermediate
    // capture. Fail closed for everyone until new authoritative content.
    uncertain_document_ = painted_document_;
    captures_.clear();
    generation_ = 0;
    paint_failed_ = true;
    latest_ = Unsupported();
    if (!Issue(g_sequence)) {
      CloseAttachments();
      return;
    }
    commit_ = g_sequence;
    for (const auto& client : session_->clients) {
      if (client->view == view) {
        Render(client, false);
      }
    }
  } else if (withdraw) {
    auto owner = controller.lock();
    if (owner && owner->view == view && !owner->closed && latest_) {
      Render(owner, true);
    }
  }
}

Host* Tab::Live(const viz::SurfaceId& surface) {
  auto* main = web_contents()->GetPrimaryMainFrame();
  if (!surface.is_valid() || Current(main) != root_) {
    return nullptr;
  }
  auto edge = slots_.find(surface);
  if (surface != root_ && (edge == slots_.end() || !edge->second.ready)) {
    return nullptr;
  }
  for (const auto& [id, capture] : captures_) {
    if (capture.surface != surface) {
      continue;
    }
    auto* host = Host::FromID(id);
    if (!host || host->GetMainFrame() != main ||
        !MatchesStamp(Current(host), host->GetDocumentToken().value(), surface,
                      capture.document.value())) {
      return nullptr;
    }
    auto* widget_view = Widget::From(host->GetRenderWidgetHost())->GetView();
    if (!widget_view) {
      return nullptr;
    }
    auto size = widget_view->GetCompositorViewportPixelSize();
    if (widget_view->GetDeviceScaleFactor() != 1 ||
        capture.frame->state.FindInt("width") != size.width() ||
        capture.frame->state.FindInt("height") != size.height()) {
      return nullptr;
    }
    if (host != main && (edge == slots_.end() ||
                         Live(edge->second.parent) != EmbeddingRoot(host))) {
      return nullptr;
    }
    return host;
  }
  return nullptr;
}

void Tab::Forward(base::DictValue command) {
  switch (Admit(command, grant_ ? grant_->epoch : 0, generation_, g_sequence,
                commands_.size())) {
    case Admission::kDrop:
      return;
    case Admission::kCancel:
      CancelInput();
      return;
    case Admission::kRoute:
      break;
  }
  if (command.contains("seq") || command.contains("epoch") ||
      command.contains("window") || command.contains("ahead")) {
    if (!grant_ || !Live(root_) ||
        !fence_.Accept(*grant_, command, input_.idle(), commands_.size())) {
      CancelInput();
      return;
    }
    VLOG(1) << "gallium wheel accepted=" << fence_.accepted
            << " earlier=" << commands_.size() << " idle=" << input_.idle();
  }
  commands_.push_back(std::move(command));
  if (commands_.size() == 1) {
    Dispatch();
  }
}

void Tab::Dispatch() {
  const auto& command = commands_.front();
  auto* op = command.FindString("op");
  if (*op == "key" || *op == "copy" || *op == "cut" || *op == "paste") {
    auto* focused = web_contents()->GetFocusedFrame();
    auto* root = WidgetRoot(focused);
    Finish(root && Live(Current(root)) == root ? focused : nullptr, {});
    return;
  }
  int x = command.FindInt("x").value_or(-1);
  int y = command.FindInt("y").value_or(-1);
  if (!gfx::Rect(web_contents()->GetContainerBounds().size()).Contains(x, y)) {
    Finish(nullptr, {});
    return;
  }
  // No submitted Viz hit-test data: ask Blink and fail closed.
  timeout_.Start(FROM_HERE, base::Seconds(2), this, &Tab::CancelInput);
  Query(root_, gfx::PointF(x, y));
}

void Tab::Query(const viz::SurfaceId& surface, gfx::PointF point) {
  auto* host = Live(surface);
  auto* router =
      host ? Widget::From(host->GetRenderWidgetHost())->GetRenderInputRouter()
           : nullptr;
  if (!router || !router->input_target_client().is_bound() ||
      !router->input_target_client().is_connected()) {
    Finish(nullptr, {});
    return;
  }
  router->input_target_client()->FrameSinkIdAt(
      point, 0,
      base::BindOnce(&Tab::Hit, queries_.GetWeakPtr(), surface, point));
}

void Tab::Hit(viz::SurfaceId parent,
              gfx::PointF point,
              const viz::FrameSinkId& sink,
              const gfx::PointF& local) {
  auto* host = Live(parent);
  if (host && sink == parent.frame_sink_id() &&
      AllowsHit(slots_, parent, parent, point, local)) {
    Finish(host, point);
    return;
  }
  for (const auto& [surface, slot] : slots_) {
    if (host && surface.frame_sink_id() == sink && slot.parent == parent &&
        AllowsHit(slots_, parent, surface, point, local)) {
      Query(surface, local);
      return;
    }
  }
  Finish(nullptr, {});
}

void Tab::Finish(Host* target, gfx::PointF point) {
  timeout_.Stop();
  auto owner = controller.lock();
  const auto& command = commands_.front();
  if (!target || !owner || owner->closed || owner->view != view ||
      command.FindInt("claim") != claim) {
    CancelInput();
    return;
  }
  auto* op = command.FindString("op");
  if (*op == "copy" || *op == "cut") {
    Copy(owner, command.FindInt("intent").value_or(0), *op == "cut");
  } else if (*op == "paste") {
    auto* text = command.FindString("text");
    if (text && !text->empty() && text->size() <= kMaxText &&
        !text->contains('\0')) {
      {
        ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
        writer.WriteText(base::UTF8ToUTF16(*text));
      }
      web_contents()->Paste();
    }
  } else {
    auto* type = command.FindString("type");
    if (type && *type == "down" && (*op == "mouse" || *op == "key")) {
      files.Arm(owner, claim, target);
      permission_gesture_ = target == web_contents()->GetPrimaryMainFrame()
                                ? base::TimeTicks::Now() + base::Seconds(5)
                                : base::TimeTicks();
    }
    const bool sequenced = command.contains("seq");
    wheel_time_ = base::TimeTicks::Now();
    if (sequenced) {
      if (!grant_ || command.FindInt("epoch") != grant_->epoch ||
          !Directory().Current(owner->reconnect_id, owner->generation) ||
          target != web_contents()->GetPrimaryMainFrame() ||
          Live(root_) != target || g_fence == UINT64_MAX ||
          !fence_.Start(++g_fence, *command.FindInt("seq"), input_.idle()) ||
          !drains_.Begin(Widget::From(target->GetRenderWidgetHost()),
                         fence_.tag)) {
        CancelInput();
        return;
      }
      consumed_ = false;
      observed_ = target->GetRenderWidgetHost();
      observed_->AddObserver(this);
      observed_->AddInputEventObserver(this);
      timeout_.Start(FROM_HERE, base::Seconds(2), this, &Tab::CancelInput);
    }
    input_.Forward(*web_contents(), *target, point, command, wheel_time_);
    if (sequenced) {
      return;
    }
  }
  Complete();
}

void Tab::OnInputEventAck(const content::RenderWidgetHost& host,
                          blink::mojom::InputEventResultSource source,
                          blink::mojom::InputEventResultState state,
                          const blink::WebInputEvent& event) {
  using Type = blink::WebInputEvent::Type;
  using Phase = WheelFence::Phase;
  if (&host != observed_) {
    return;
  }
  if (event.GetType() == Type::kMouseWheel &&
      event.TimeStamp() == wheel_time_ &&
      static_cast<const blink::WebMouseWheelEvent&>(event).phase ==
          blink::WebMouseWheelEvent::kPhaseBegan) {
    const bool consumed =
        state == blink::mojom::InputEventResultState::kConsumed;
    if (fence_.WheelAck(consumed) && consumed) {
      // No gesture is generated. Drain callbacks and obtain a real pose,
      // then revoke instead of acknowledging the cancelled prediction.
      consumed_ = true;
      content::GetUIThreadTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&Tab::Flush, queries_.GetWeakPtr(), fence_.tag));
    }
  } else if (event.GetType() == Type::kGestureScrollUpdate &&
             event.TimeStamp() == wheel_time_) {
    fence_.Advance(Phase::kUpdate);
  } else if (event.GetType() == Type::kGestureScrollEnd &&
             fence_.Advance(Phase::kEnd)) {
    // A nonblocking end can be acknowledged on the browser stack. Let it
    // unwind, then enqueue the flush on the very same widget input pipe.
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&Tab::Flush, queries_.GetWeakPtr(), fence_.tag));
  }
}

void Tab::Flush(uint64_t tag) {
  auto* main = Live(root_);
  if (fence_.tag == tag && main && main->GetRenderWidgetHost() == observed_ &&
      drains_.Allows(Widget::From(observed_), tag)) {
    Widget::From(observed_)->WaitForInputProcessed(
        mojo::WrapCallbackWithDropHandler(
            base::BindOnce(&Tab::Flushed, flush_callbacks_.GetWeakPtr(), tag),
            base::BindOnce(&Tab::DropFlush, flush_callbacks_.GetWeakPtr(),
                           tag)));
  }
}

void Tab::DropFlush(uint64_t tag) {
  if (tag == fence_.tag) {
    CancelInput();
  }
}

void Tab::Flushed(uint64_t tag) {
  if (tag != fence_.tag) {
    return;
  }
  auto* main = Live(root_);
  if (main && main->GetRenderWidgetHost() == observed_ &&
      !Widget::From(observed_)->IsHidden() && fence_.Flushed(tag)) {
    auto& capture = captures_.at(main->GetGlobalId());
    if (capture.control) {
      VLOG(1) << "gallium wheel flushed tag=" << tag;
      capture.control->Fence(root_.local_surface_id(), capture.document.value(),
                             tag);
    }
  }
}

void Tab::Complete() {
  timeout_.Stop();
  StopObserving();
  commands_.pop_front();
  if (!commands_.empty()) {
    Dispatch();
  }
}

void Tab::Release(const Client& client) {
  if (controller.lock() == client) {
    CancelPrompts();
    CancelInput();
    audio_player_ = audio_request_ = -1;
    controller.reset();
    LOG(INFO) << "gallium release view=" << view << " claim=" << claim;
  }
}

void Tab::Update(std::shared_ptr<const Frame> frame,
                 InputSlots slots,
                 const Capture* candidate) {
  auto root = frame->state.contains("error")
                  ? viz::SurfaceId()
                  : Current(web_contents()->GetPrimaryMainFrame());
  const bool changed = root != root_ || slots != slots_ || !generation_;
  if (changed) {
    if (fence_.tag) {
      CancelInput();
      return;
    }
    // The replacement below supersedes the old-root lease; don't reissue
    // an old-root reset while that replacement is being assembled.
    Revoke();
    CancelInput();
    root_ = root;
    slots_ = std::move(slots);
    if (g_sequence == INT_MAX) {
      CloseAttachments();
      return;
    }
    generation_ = g_sequence + 1;
  }
  auto owner = controller.lock();
  auto* widget = Widget::From(
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost());
  const bool eligible =
      widget && !widget->IsHidden() && drains_.Allows(widget, fence_.tag) &&
      candidate && candidate->band && candidate->control &&
      uncertain_document_ != candidate->document && owner &&
      owner->view == view && !owner->closed &&
      Directory().Current(owner->reconnect_id, owner->generation) &&
      Live(root_) == web_contents()->GetPrimaryMainFrame();
  // Equal pixels do not imply the same request or active GIF frame.
  const bool images_changed = latest_ && (latest_->images != frame->images ||
                                          latest_->gifs != frame->gifs);
  const bool frame_changed =
      !fence_.tag && (!latest_ || latest_->video != frame->video ||
                      latest_->state != frame->state || images_changed);
  const bool compatible =
      eligible &&
      (!grant_ ||
       (candidate->paint == paint_ &&
        fence_.CanContinue(grant_->band, *candidate->band, frame_changed)));
  using Result = WheelFence::Result;
  const auto result = drains_.Publish(fence_, candidate ? candidate->fence : 0,
                                      compatible, consumed_);
  if (result == Result::kHold) {
    if (images_changed) {
      CancelInput();
    }
    return;
  }
  const bool settled = result == Result::kAck;
  bool publish = changed || settled;
  bool resume = false;
  if (result == Result::kRevoke && grant_) {
    resume = RetireLease();
    publish = true;
  } else if (compatible) {
    if (!grant_ && Issue(g_epoch)) {
      grant_ = ScrollGrant{*candidate->band, g_epoch, claim, 1, 0};
      paint_ = candidate->paint;
      publish = true;
    } else if (grant_) {
      if (!SameWindow(*latest_, grant_->band, *frame, *candidate->band) &&
          !Issue(grant_->window)) {
        CloseAttachments();
        return;
      }
      grant_->band = *candidate->band;
      grant_->ack = fence_.ack;
    }
  }
  if (!publish && !frame_changed) {
    return;
  }
  if (!Issue(g_sequence)) {
    CloseAttachments();
    return;
  }
  latest_ = std::move(frame);
  commit_ = g_sequence;
  if (grant_) {
    LOG(INFO) << "gallium scroll commit=" << commit_
              << " epoch=" << grant_->epoch << " window=" << grant_->window
              << " y=" << grant_->band.y << " lo=" << grant_->band.lo
              << " hi=" << grant_->band.hi << " ack=" << grant_->ack;
  }
  LOG(INFO) << "gallium publish commit=" << commit_
            << " source=" << latest_->source << " view=" << view;
  for (const auto& client : session_->clients) {
    if (client->view == view) {
      Render(client, false);
    }
  }
  if (settled) {
    VLOG(1) << "gallium wheel settled tag=" << candidate->fence
            << " commit=" << commit_;
    Complete();
  } else if (resume) {
    Dispatch();
  }
}

bool Tab::SegmentOutput(const base::UnguessableToken& attachment,
                        Video video,
                        bool start) {
  auto* main = web_contents()->GetPrimaryMainFrame();
  if (!start) {
    if (video == segment_video_) {
      EndSegment(attachment);
    }
    return false;
  }
  auto owner = controller.lock();
  if (segment_pin_ || !owner || owner->closed || owner->view != view ||
      !claim || !Directory().Current(owner->reconnect_id, owner->generation) ||
      !navigating_.empty() || !main->IsActive() ||
      !players_.Allows(video, false)) {
    return false;
  }
  auto end = base::BindOnce(&Tab::EndSegment, segment_callbacks_.GetWeakPtr(),
                            attachment);
  segment_pin_ =
      BindSegmentReceipts(*main, attachment, video.player, video.layer,
                          base::BindPostTaskToCurrentDefault(std::move(end)));
  if (!segment_pin_) {
    return false;
  }
  segment_attachment_ = attachment;
  segment_document_ = main->GetDocumentToken();
  segment_video_ = video;
  segment_expiry_.Start(
      FROM_HERE, segment_pin_->expires() - base::TimeTicks::Now(),
      base::BindOnce(&Tab::EndSegment, segment_callbacks_.GetWeakPtr(),
                     attachment));
  VLOG(1) << "gallium pinned batch " << attachment << " player=" << video.player
          << " layer=" << video.layer;
  return true;
}

void Tab::EndSegment(const base::UnguessableToken& attachment) {
  if (!segment_pin_ || segment_attachment_ != attachment) {
    return;
  }
  segment_pin_->Revoke();
  segment_pin_.reset();
  segment_expiry_.Stop();
  VLOG(1) << "gallium retired batch " << attachment;
  if (auto owner = controller.lock(); owner && owner->view == view && latest_ &&
                                      latest_->video == segment_video_) {
    Render(owner, true);
  }
}

void Tab::VideoRevoked(blink::DocumentToken document, Video video) {
  auto owner = controller.lock();
  if (owner && owner->view == view && latest_ && latest_->video == video &&
      web_contents()->GetPrimaryMainFrame()->GetDocumentToken() == document) {
    Render(owner, true);
  }
}

bool Tab::CurrentVideo(bool pcm, std::shared_ptr<const base::AtomicFlag>* pin) {
  auto* main = web_contents()->GetPrimaryMainFrame();
  auto root = captures_.find(main->GetGlobalId());
  if (!latest_ || !latest_->video.layer || !navigating_.empty() ||
      !main->IsActive() || Live(root_) != main || root == captures_.end() ||
      root->second.document != main->GetDocumentToken() ||
      root->second.frame->video != latest_->video) {
    return false;
  }
  const Video video = latest_->video;
  if (video.request == mojom::kSegmentVideo) {
    return segment_pin_ && segment_video_ == video &&
           segment_document_ == main->GetDocumentToken() &&
           segment_pin_->Current(base::TimeTicks::Now()) &&
           players_.Allows(video, pcm);
  }
  if (video.request < 0 || !players_.Allows(video, pcm, pin != nullptr)) {
    return false;
  }
  base::OnceClosure revoked;
  if (pin) {
    revoked = base::BindPostTaskToCurrentDefault(
        base::BindOnce(&Tab::VideoRevoked, segment_callbacks_.GetWeakPtr(),
                       main->GetDocumentToken(), video));
  }
  auto approval = ApprovedMediaLoad(*main, video.request, video.player,
                                    video.layer, std::move(revoked));
  if (!approval) {
    return false;
  }
  if (pin) {
    *pin = std::move(approval);
  }
  return true;
}

void Tab::StandaloneRevoked(blink::DocumentToken document,
                            int player,
                            int request) {
  auto owner = controller.lock();
  if (!owner || owner->view != view || audio_player_ != player ||
      audio_request_ != request ||
      web_contents()->GetPrimaryMainFrame()->GetDocumentToken() != document) {
    return;
  }
  {
    base::AutoLock lock(owner->lock);
    if (!owner->standalone || !owner->standalone->IsSet()) {
      return;
    }
  }
  Render(owner, true);
}

MediaReceipt::Pin Tab::CurrentStandalone(int player, int request, bool stop) {
  auto* main = web_contents()->GetPrimaryMainFrame();
  auto root = captures_.find(main->GetGlobalId());
  if (!latest_ || latest_->video.layer || latest_->state.contains("error") ||
      !navigating_.empty() || !main->IsActive() || Live(root_) != main ||
      root == captures_.end() ||
      root->second.document != main->GetDocumentToken() ||
      root->second.frame->video.layer || web_contents()->IsAudioMuted()) {
    return nullptr;
  }
  auto revoked = base::BindPostTaskToCurrentDefault(
      base::BindOnce(&Tab::StandaloneRevoked, segment_callbacks_.GetWeakPtr(),
                     main->GetDocumentToken(), player, request));
  auto pin = ApprovedMediaLoad(*main, request, player, 0, std::move(revoked));
  return pin && players_.Standalone(player, request, stop) ? pin : nullptr;
}

std::optional<Video> Tab::AudioOwner(content::ChildProcessId process,
                                     int layer,
                                     int player,
                                     int standalone_request,
                                     bool probe,
                                     bool stop) {
  if (!layer) {
    auto client = controller.lock();
    if (!client || client->view != view || !claim || client->closed ||
        (audio_player_ < 0 && !probe) ||
        !Directory().Current(client->reconnect_id, client->generation) ||
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() !=
            process ||
        !CurrentStandalone(player, standalone_request, stop)) {
      return std::nullopt;
    }
    if (audio_player_ < 0) {
      audio_player_ = player;
      audio_request_ = standalone_request;
      Render(client, true);
    }
    if (audio_player_ != player || audio_request_ != standalone_request) {
      return std::nullopt;
    }
    return Video{};
  }
  // A player cannot change load or layer. PCM can only use the existing pin.
  if (!latest_ || latest_->video.layer != layer ||
      latest_->video.player != player ||
      latest_->video.request != standalone_request || !CurrentVideo(!stop) ||
      web_contents()->IsAudioMuted() ||
      web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() != process) {
    return std::nullopt;
  }
  return latest_->video;
}

void Tab::MediaMetadataChanged(const MediaPlayerInfo& info,
                               const content::MediaPlayerId& id) {
  if (id.frame_routing_id !=
      web_contents()->GetPrimaryMainFrame()->GetGlobalId()) {
    return;
  }
  const bool allowed = CurrentVideo(false);
  const bool playing = CurrentVideo(true);
  players_.Metadata(id.player_id, info.has_video, info.has_audio);
  if (segment_pin_ &&
      (!players_.Allows(segment_video_, false) ||
       (id.player_id == segment_video_.player && !info.has_audio))) {
    EndSegment(segment_attachment_);
  }
  auto owner = controller.lock();
  if (owner && owner->view == view &&
      (audio_player_ >= 0 || (!allowed && latest_ && latest_->video.layer) ||
       allowed != CurrentVideo(false) || playing != CurrentVideo(true))) {
    Render(owner, true);
  }
}

void Tab::MediaStartedPlaying(const MediaPlayerInfo& info,
                              const content::MediaPlayerId& id) {
  if (id.frame_routing_id ==
      web_contents()->GetPrimaryMainFrame()->GetGlobalId()) {
    players_.Playing(id.player_id, info.has_audio, info.has_video);
  }
}

void Tab::MediaStoppedPlaying(const MediaPlayerInfo&,
                              const content::MediaPlayerId& id,
                              MediaStoppedReason) {
  if (id.frame_routing_id ==
      web_contents()->GetPrimaryMainFrame()->GetGlobalId()) {
    players_.Playing(id.player_id, false);
    if (auto owner = controller.lock();
        owner && owner->view == view && audio_player_ == id.player_id) {
      Render(owner, true);
    }
    if (auto owner = controller.lock(); owner && owner->view == view &&
                                        latest_ &&
                                        latest_->video.player == id.player_id) {
      ++owner->audio_epoch;
    }
  }
}

void Tab::MediaDestroyed(const content::MediaPlayerId& id) {
  MediaMetadataChanged({false, false}, id);
}

void Tab::Receive(Host* host, Capture capture) {
  auto* widget = Widget::From(host->GetRenderWidgetHost());
  widget->ForceFirstFrameAfterNavigationTimeout();
  widget->SynchronizeVisualPropertiesIgnoringPendingAck();
  if (host == web_contents()->GetPrimaryMainFrame()) {
    if (painted_document_ != capture.document) {
      painted_document_ = capture.document;
      high_water_ = 0;
    }
    if (capture.paint < high_water_) {
      return;
    }
    high_water_ = capture.paint;
    if (segment_pin_ && latest_ && latest_->video == segment_video_ &&
        capture.frame->video != segment_video_) {
      EndSegment(segment_attachment_);
    }
  }
  auto prior = captures_.find(host->GetGlobalId());
  if (prior != captures_.end() && prior->second.surface == capture.surface &&
      prior->second.document == capture.document &&
      prior->second.paint > capture.paint) {
    return;
  }
  captures_.insert_or_assign(host->GetGlobalId(), std::move(capture));
  Refresh();
}

void Tab::Refresh(Host* deleted) {
  auto* main = web_contents()->GetPrimaryMainFrame();
  std::map<viz::SurfaceId, ChildFrame> children;
  bool ambiguous = false;
  bool single = true;
  std::set<content::GlobalRenderFrameHostId> live;
  size_t bytes = 0;
  main->ForEachRenderFrameHost([&](Host* host) {
    single &= host == main;
    if (host == deleted || ambiguous) {
      return;
    }
    const auto surface = Current(host);
    if (!surface.is_valid() || !InScope(host, main)) {
      return;
    }
    auto found = captures_.find(host->GetGlobalId());
    const bool current = found != captures_.end() &&
                         surface == found->second.surface &&
                         host->GetDocumentToken() == found->second.document;
    if (current) {
      live.insert(found->first);
      bytes += found->second.bytes;
    }
    if (host == main) {
      return;
    }
    auto* widget = Widget::From(host->GetRenderWidgetHost());
    if (!current) {
      // The previous child size may never have produced a Viz ACK.
      widget->SynchronizeVisualPropertiesIgnoringPendingAck();
    }
    auto* child_view = widget->GetView();
    if (!child_view || child_view->GetDeviceScaleFactor() != 1 ||
        Current(host) != surface) {
      return;
    }
    auto size = child_view->GetCompositorViewportPixelSize();
    ChildFrame child{
        Current(EmbeddingRoot(host)), nullptr, {}, size.width(), size.height()};
    if (current) {
      child.frame = found->second.frame.get();
      child.slots = found->second.slots;
    }
    ambiguous = children.size() >= 128 ||
                !children.emplace(surface, std::move(child)).second;
  });
  std::erase_if(captures_,
                [&](const auto& item) { return !live.contains(item.first); });
  if (ambiguous || bytes > 2 * kMaxSnapshotBytes || captures_.size() > 129) {
    children.clear();
    captures_.clear();
    paint_failed_ = true;
  }
  paint_failed_ |= deleted == main;
  auto root = captures_.find(main->GetGlobalId());
  if (root == captures_.end()) {
    if (latest_) {
      Update(paint_failed_ ? Unsupported() : Waiting());
    }
    return;
  }
  paint_failed_ = false;
  const auto& capture = root->second;
  if (capture.slots.empty()) {
    Update(capture.frame, {}, single ? &capture : nullptr);
    return;
  }
  InputSlots approved;
  auto frame = Compose(capture.surface, *capture.frame, capture.slots, children,
                       &approved);
  Update(std::move(frame), std::move(approved));
}

void Tab::RenderFrameDeleted(Host* host) {
  // A pending widget can already have a visible placeholder without a capture.
  if (captures_.erase(host->GetGlobalId()) || host->GetParent()) {
    Refresh(host);
  }
}

void Tab::DidStartLoading() {
  intent_ = 0;
  session_->Notify();
}
void Tab::DidStopLoading() {
  session_->Notify();
}
void Tab::DidFinishNavigation(content::NavigationHandle* navigation) {
  navigating_.erase(navigation->GetNavigationId());
  if (navigation->IsInPrimaryMainFrame()) {
    StopInspection();
  }
  if (navigation->HasCommitted() && !navigation->IsSameDocument() &&
      navigation->GetRenderFrameHost()->IsActive()) {
    for (const auto& client : session_->clients) {
      if (client->view == view) {
        client->RevokeRender();
      }
    }
    generation_ = 0;
    if (navigation->IsInPrimaryMainFrame()) {
      if (fence_.tag) {
        uncertain_document_ = painted_document_;
      }
      Revoke();
      paint_failed_ = false;
    }
    CancelInput();
    if (navigation->IsInPrimaryMainFrame()) {
      ResetPermission();
      files.NewDocument();
      players_ = {};
      audio_player_ = audio_request_ = -1;
      captures_.clear();
    } else {
      captures_.erase(navigation->GetRenderFrameHost()->GetGlobalId());
    }
    Refresh();
  } else if (navigation->IsInPrimaryMainFrame() && CurrentVideo(false)) {
    if (auto owner = controller.lock(); owner && owner->view == view) {
      Render(owner, true);
    }
  }
  session_->Notify();
}
void Tab::TitleWasSet(content::NavigationEntry*) {
  session_->Notify();
}
void Tab::PrimaryMainFrameRenderProcessGone(base::TerminationStatus) {
  StopInspection();
  session_->Notify();
  ResetPermission();
  files.NewDocument();
  intent_ = 0;
  players_ = {};
  audio_player_ = audio_request_ = -1;
  captures_.clear();
  paint_failed_ = true;
  Update(Unsupported());
}

void Tab::WebContentsDestroyed() {
  ResetPermission();
  auto& session = *session_;
  auto dying = session.tabs.extract(view);
  if (session.tabs.empty()) {
    session.selected = 0;
    for (const auto& client : session.clients) {
      session.ShowList(client);
    }
    return;
  }
  if (session.selected == view) {
    session.selected = session.tabs.begin()->first;
  }
  for (const auto& client : session.clients) {
    if (client->view == view) {
      session.tabs.at(session.selected)->Select(client, false);
    }
  }
  session.Notify();
}

void Tab::DidOpenRequestedURL(content::WebContents* child,
                              content::RenderFrameHost*,
                              const GURL&,
                              const content::Referrer&,
                              ui::mojom::WindowOpenDisposition,
                              ui::PageTransition,
                              bool,
                              bool) {
  // Headless registers the child after notifying the opener's observers.
  content::GetUIThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](uint64_t id, int opener,
             base::WeakPtr<content::WebContents> child) {
            auto* page = Page::From(child.get());
            if (!page) {
              return;
            }
            auto found = Sessions().find(id);
            if (found == Sessions().end() ||
                !found->second.tabs.contains(opener) ||
                found->second.tabs.size() >= kMaxTabs || !Issue(g_next_view)) {
              page->Close();
              return;
            }
            auto& session = found->second;
            const int reserved = g_next_view;
            page->SetBounds(kBounds);
            auto& tab = session.Add(child.get(), reserved);
            auto client = session.tabs.at(opener)->controller.lock();
            if (client && client->view == opener && !client->closed) {
              session.tabs.at(opener)->CancelPrompts();
              session.tabs.at(opener)->CancelInput();
              tab.Select(client);
            }
            session.Notify();
          },
          session_->id, view, child->GetWeakPtr()));
}

void Tab::Copy(const Client& client, int intent, bool cut) {
  if (intent <= 0 || !web_contents()->GetFocusedFrame() ||
      client != controller.lock()) {
    return;
  }
  intent_ = intent;
  // A cancelled copy has no completion callback. Don't leave it armed forever.
  copy_deadline_ = base::TimeTicks::Now() + base::Seconds(5);
  if (cut) {
    web_contents()->Cut();
  } else {
    web_contents()->Copy();
  }
}

void Tab::OnTextCopiedToClipboard(content::RenderFrameHost* frame,
                                  const std::u16string& text) {
  auto client = controller.lock();
  if (!intent_ || !client || client->closed || client->view != view ||
      frame != web_contents()->GetFocusedFrame() ||
      base::TimeTicks::Now() > copy_deadline_) {
    return;
  }
  int intent = std::exchange(intent_, 0);
  if (text.size() > kMaxText) {
    return;
  }
  auto utf8 = base::UTF16ToUTF8(text);
  if (utf8.size() > kMaxText || utf8.contains('\0')) {
    return;
  }
  auto message = base::WriteJson(base::DictValue()
                                     .Set("kind", "clipboard")
                                     .Set("view", view)
                                     .Set("intent", intent)
                                     .Set("text", std::move(utf8)));
  base::AutoLock lock(client->lock);
  client->pending.view = view;
  client->pending.clipboard = std::move(*message);
  client->Wake();
}
}  // namespace

SessionDirectory& Directory() {
  // Socket workers can remain blocked during browser shutdown.
  static base::NoDestructor<SessionDirectory> directory;
  return *directory;
}

Attachment::Attachment(const SessionServer& server)
    : session(server.selected_id()),
      reconnect_id(server.reconnect_id()),
      generation(server.generation()),
      resumed(server.resumed()),
      event(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)),
      view(server.resume_view()) {}
Attachment::~Attachment() = default;
void Attachment::RevokeRender() {
  base::AutoLock guard(lock);
  ++audio_epoch;
  pending.audio.clear();
  pending.audio_stop = false;
  live.reset();
  segment.reset();
  video_revoked.reset();
  standalone.reset();
  pending.render.reset();
  pending.reset = true;
}
void Attachment::Wake() {
  if (HANDLE_EINTR(eventfd_write(event.get(), 1)) < 0 && errno != EAGAIN) {
    PLOG(ERROR) << "gallium notify";
  }
}

void StartTabs(headless::HeadlessBrowserContext* context) {
  g_context = context;
  auto* profile = headless::HeadlessBrowserContextImpl::From(context);
  profile->SetPermissionControllerDelegate(std::make_unique<Permissions>());
  Files::Install(profile, [](Host* frame) -> Files* {
    auto* tab = PrimaryTab(frame);
    return tab ? &tab->files : nullptr;
  });
}

void Attach(Client client) {
  if (!Directory().Current(client->reconnect_id, client->generation)) {
    Destroyed(client);
    return;
  }
  auto [entry, first] =
      Sessions().try_emplace(client->session, client->session);
  auto& session = entry->second;
  if (client->resumed) {
    // The old SSH connection may not have noticed the link loss yet.
    for (auto prior : session.clients) {
      if (prior->reconnect_id == client->reconnect_id) {
        prior->closed = true;
        prior->Wake();
        Detach(prior);
        break;
      }
    }
    session.clients.insert(client);
    auto tab = session.tabs.find(client->view);
    LOG(INFO) << "gallium resume session=" << client->session
              << " view=" << client->view
              << " live=" << (tab != session.tabs.end());
    if (tab != session.tabs.end()) {
      tab->second->Select(client, false);
    } else {
      session.ShowList(client);
    }
    return;
  }
  session.clients.insert(client);
  if (first) {
    if (auto* tab = session.NewTab()) {
      session.selected = tab->view;
    }
  }
  if (session.selected) {
    session.tabs.at(session.selected)->Select(client);
    session.Notify();
  } else {
    session.ShowList(client);
  }
}

void Detach(Client client) {
  auto found = Sessions().find(client->session);
  if (found == Sessions().end()) {
    return;
  }
  auto& session = found->second;
  if (!session.clients.erase(client)) {
    return;
  }
  for (auto& [id, tab] : session.tabs) {
    tab->Release(client);
  }
  LOG(INFO) << "gallium detach session=" << client->session;
  session.Notify();
}

void Dispatch(Client client, base::DictValue command) {
  --client->queued;
  auto* op = command.FindString("op");
  if (!op || client->closed || command.FindInt("view") != client->view ||
      !Directory().Current(client->reconnect_id, client->generation)) {
    return;
  }
  auto found = Sessions().find(client->session);
  if (found == Sessions().end()) {
    return;
  }
  auto& session = found->second;
  if (*op == "destroySession") {
    CHECK(Directory().Destroy(client->session));
    for (const auto& attached : session.clients) {
      Destroyed(attached);
    }
    session.clients.clear();
    // Close synchronously removes the tab via WebContentsDestroyed.
    while (!session.tabs.empty()) {
      Page::From(session.tabs.begin()->second->web_contents())->Close();
    }
    Sessions().erase(found);
    return;
  }
  if (*op == "newTab") {
    if (auto* added = session.NewTab()) {
      if (client->view &&
          session.tabs.at(client->view)->controller.lock() == client) {
        session.tabs.at(client->view)->CancelPrompts();
        session.tabs.at(client->view)->CancelInput();
      }
      added->Select(client);
      for (const auto& attached : session.clients) {
        if (!attached->view && session.tabs.size() == 1) {
          added->Select(attached);
        }
      }
      session.Notify();
    }
    return;
  }
  if (*op == "selectTab") {
    auto target = session.tabs.find(command.FindInt("target").value_or(0));
    if (target != session.tabs.end() && target->first != client->view) {
      if (client->view &&
          session.tabs.at(client->view)->controller.lock() == client) {
        session.tabs.at(client->view)->CancelPrompts();
        session.tabs.at(client->view)->CancelInput();
      }
      target->second->Select(client);
      session.Notify();
    }
    return;
  }
  if (!client->view) {
    return;
  }
  auto& tab = *session.tabs.at(client->view);
  if (*op == "reset") {
    if (command.contains("epoch") &&
        !tab.CurrentLease(client, command.FindInt("epoch").value_or(0))) {
      return;
    }
    client->RevokeRender();
    client->selecting = true;
    if (tab.controller.lock() == client) {
      tab.CancelInput();
      tab.ResetPermission();
    }
    tab.Refresh();
    client->selecting = false;
    tab.Render(client, true);
    return;
  }
  auto owner = tab.controller.lock();
  if (*op == "takeover" && owner != client) {
    const bool observing = owner && owner->view == tab.view;
    if (observing) {
      owner->RevokeRender();
      owner->selecting = true;
    }
    if (owner) {
      tab.Release(owner);
    }
    tab.Select(client);
    session.Notify();
    if (observing) {
      owner->selecting = false;
      tab.Render(owner, true);
    }
    return;
  }
  if (owner != client || command.FindInt("claim") != tab.claim) {
    return;
  }
  if (*op == "inspect") {
    tab.Inspect(client, command);
    return;
  }
  if (*op == "permission") {
    tab.AnswerPermission(command);
    return;
  }
  if (*op == "file") {
    tab.files.Reply(command);
    return;
  }
  auto* contents = tab.web_contents();
  auto& history = contents->GetController();
  if (*op == "resize" || *op == "navigate" || *op == "back" ||
      *op == "forward" || *op == "reload" || *op == "closeTab") {
    tab.CancelInput();
  }
  if (*op == "resize" && ValidViewport(command)) {
    for (const auto& attached : session.clients) {
      if (attached->view == tab.view) {
        attached->RevokeRender();
      }
    }
    Page::From(contents)->SetBounds(
        gfx::Rect(*command.FindInt("width"), *command.FindInt("height")));
    // No Viz frame metadata will acknowledge the previous resize.
    content::RenderWidgetHostImpl::From(
        contents->GetPrimaryMainFrame()->GetRenderWidgetHost())
        ->SynchronizeVisualPropertiesIgnoringPendingAck();
    tab.Refresh();
    for (const auto& attached : session.clients) {
      if (attached->view == tab.view) {
        tab.Render(attached, true);
      }
    }
  } else if (*op == "closeTab") {
    Page::From(contents)->Close();
  } else if (*op == "navigate") {
    auto* text = command.FindString("url");
    if (text && text->size() <= kMaxUrl && !text->contains('\0')) {
      GURL url(*text);
      if (url.is_valid() &&
          (url.SchemeIsHTTPOrHTTPS() || url.spec() == "about:blank")) {
        Page::From(contents)->OpenURL(url);
      }
    }
  } else if (*op == "back" && history.CanGoBack()) {
    history.GoBack();
  } else if (*op == "forward" && history.CanGoForward()) {
    history.GoForward();
  } else if (*op == "reload") {
    history.Reload(content::ReloadType::NORMAL, true);
  } else if (*op == "mouse" || *op == "wheel" || *op == "key" ||
             *op == "copy" || *op == "cut" || *op == "paste") {
    tab.Forward(std::move(command));
  }
}

bool SetSegmentOutput(Host& host,
                      const base::UnguessableToken& attachment,
                      int player,
                      int layer,
                      bool start) {
  auto* tab = PrimaryTab(&host);
  return tab && tab->SegmentOutput(
                    attachment, {layer, player, mojom::kSegmentVideo}, start);
}

int PublishAudio(content::ChildProcessId process,
                 int layer,
                 int player,
                 int standalone_request,
                 int claim,
                 int64_t ticks,
                 const std::vector<int16_t>& samples,
                 bool stop) {
  const auto now = base::TimeTicks::Now().since_origin().InMicroseconds();
  if (player < 0 || layer < 0 ||
      (standalone_request < 0 &&
       (!layer || standalone_request != mojom::kSegmentVideo)) ||
      ticks < now - 100000 || ticks > now || samples.size() > 9600 ||
      samples.size() % 2 || (stop && !samples.empty())) {
    return 0;
  }
  Tab* owner = nullptr;
  Video video;
  for (auto& [name, session] : Sessions()) {
    for (auto& [id, tab] : session.tabs) {
      if (auto current =
              tab->AudioOwner(process, layer, player, standalone_request,
                              samples.empty() && !stop, stop)) {
        video = *current;
        if (owner) {
          return 0;
        }
        owner = tab.get();
      }
    }
  }
  auto client = owner ? owner->controller.lock() : nullptr;
  if (!client || client->closed || client->view != owner->view ||
      ticks <= client->audio_since ||
      !Directory().Current(client->reconnect_id, client->generation)) {
    return 0;
  }
  base::AutoLock lock(client->lock);
  if (!client->live || client->live->claim != owner->claim ||
      client->live->view != owner->view ||
      client->live->frame->video != video) {
    return 0;
  }
  if (samples.empty() && !stop) {
    return owner->claim;
  }
  if (claim != owner->claim) {
    return 0;
  }
  auto json = base::WriteJson(
      base::DictValue()
          .Set("kind", "audio")
          .Set("view", owner->view)
          .Set("claim", owner->claim)
          .Set(layer ? "layer" : "player", layer ? layer : player)
          .Set("ticks", static_cast<double>(ticks))
          .Set("pcm", base::Base64Encode(base::as_byte_span(samples))));
  if (!json) {
    return 0;
  }
  if (client->pending.audio_stop) {
    return 0;
  }
  client->pending.view = owner->view;
  client->pending.video_layer = layer;
  client->pending.audio_player = layer ? -1 : player;
  client->pending.standalone = client->standalone;
  if (stop) {
    // Cancel PCM already dequeued by the worker before publishing the stop.
    ++client->audio_epoch;
    client->audio_since = now;
  }
  client->pending.audio = std::move(*json);
  client->pending.audio_ticks = ticks;
  client->pending.audio_epoch = client->audio_epoch;
  client->pending.audio_stop = stop;
  client->Wake();
  return stop ? 0 : claim;
}

void Publish(content::ChildProcessId process,
             const viz::LocalSurfaceId& surface,
             std::shared_ptr<Frame> frame,
             const base::flat_map<int, viz::SurfaceId>& slots,
             size_t bytes,
             mojom::PaintStampPtr stamp,
             mojo::SharedRemote<mojom::ExportControl> control) {
  Tab* owner = nullptr;
  Host* match = nullptr;
  bool ambiguous = false;
  for (auto& [name, session] : Sessions()) {
    for (auto& [id, tab] : session.tabs) {
      auto* main = tab->web_contents()->GetPrimaryMainFrame();
      main->ForEachRenderFrameHost([&](Host* host) {
        if (host->GetProcess()->GetID() != process ||
            host->GetMainFrame() != main ||
            Current(host).local_surface_id() != surface) {
          return;
        }
        ambiguous |= match != nullptr;
        match = host;
        owner = tab.get();
      });
    }
  }
  if (!match || ambiguous || !surface.is_valid()) {
    return;
  }
  auto* main = owner->web_contents()->GetPrimaryMainFrame();
  if (!InScope(match, main)) {
    return;
  }
  VLOG(1) << "gallium widget view=" << owner->view
          << " pid=" << match->GetProcess()->GetProcess().Pid()
          << " origin=" << match->GetLastCommittedOrigin().Serialize()
          << " slots=" << slots.size()
          << " size=" << frame->state.FindInt("width").value_or(0) << "x"
          << frame->state.FindInt("height").value_or(0);
  if (!stamp || !stamp->generation ||
      !MatchesStamp(
          Current(match), match->GetDocumentToken().value(),
          viz::SurfaceId(match->GetRenderWidgetHost()->GetFrameSinkId(),
                         surface),
          stamp->document)) {
    return;
  }
  if (frame->video.layer && match != main) {
    frame = Unsupported();
  }
  std::optional<ScrollBand> band;
  if (stamp && stamp->generation && stamp->mover && match == main &&
      slots.empty() && !frame->video.layer &&
      bytes <= kMaxSnapshotBytes - 512) {
    ScrollBand proposed{stamp->y, stamp->maximum, stamp->lo, stamp->hi,
                        stamp->mover};
    if (ScrollPaint(frame->state, proposed)) {
      band = proposed;
    }
  }
  frame->PinImages({Current(match), match->GetFrameToken().value(),
                    match->GetDocumentToken().value()});
  if (!frame->AdmitDraws(
          stamp->draws,
          [&](const mojom::DisplayDraw& draw) {
            return ApprovedImageLoad(*match, draw);
          },
          match == main && slots.empty() && !stamp->mover &&
              !frame->video.layer)) {
    frame = Unsupported();
    band.reset();
  }
  owner->Receive(match,
                 {match->GetDocumentToken(), Current(match), std::move(frame),
                  slots, bytes, band, stamp ? stamp->generation : 0,
                  stamp ? stamp->fence : 0, std::move(control)});
}
}  // namespace gallium
