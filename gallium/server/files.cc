// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/files.h"

#include <utility>

#include "base/base64.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "components/download/public/common/download_create_info.h"
#include "components/download/public/common/download_task_runner.h"
#include "content/browser/download/download_manager_impl.h"  // nogncheck
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "gallium/protocol/session.h"
#include "gallium/server/tabs.h"
#include "headless/lib/browser/headless_web_contents_impl.h"
#include "net/http/http_response_headers.h"

namespace gallium {
using Host = content::RenderFrameHost;
using Mode = blink::mojom::FileChooserParams::Mode;

// Deletion follows all Chromium file tasks even if the tab disappears
// mid-write.
class Scratch : public base::RefCountedDeleteOnSequence<Scratch> {
 public:
  Scratch() : RefCountedDeleteOnSequence(download::GetDownloadTaskRunner()) {}

  base::FilePath Prepare(std::optional<std::string> upload) {
    // systemd also removes the verified 0700 runtime directory on service exit.
    if (!dir_.CreateUniqueTempDirUnderPath(RuntimeDirectory(), "transfer-")) {
      return {};
    }
    base::FilePath path;
    auto file = base::CreateAndOpenTemporaryFileInDir(dir_.GetPath(), &path);
    if (!file.IsValid() || (upload && !file.WriteAtCurrentPosAndCheck(
                                          base::as_byte_span(*upload)))) {
      return {};
    }
    return path;
  }

 private:
  friend class base::RefCountedDeleteOnSequence<Scratch>;
  friend class base::DeleteHelper<Scratch>;
  ~Scratch() = default;
  base::ScopedTempDir dir_;
};

class Files::Downloads final : public content::DownloadManagerDelegate {
 public:
  explicit Downloads(Files* (*lookup)(Host*)) : lookup_(lookup) {}

  // Bind the initiating document and controller before the network round trip.
  // A delayed response cannot consume a different click after a takeover.
  void SanitizeDownloadParameters(
      download::DownloadUrlParameters* params) override {
    params->set_cross_origin_redirects(network::mojom::RedirectMode::kError);
    auto* frame = Host::FromID(params->render_process_host_id(),
                               params->render_frame_host_routing_id());
    auto* files = frame ? lookup_(frame) : nullptr;
    if (files && files->Current() && !files->id_ &&
        !files->gesture_.is_null() &&
        base::TimeTicks::Now() - files->gesture_ <= base::Seconds(5) &&
        params->has_user_gesture() && params->content_initiated() &&
        params->guid().empty()) {
      files->download_guid_ =
          base::Uuid::GenerateRandomV4().AsLowercaseString();
      params->set_guid(files->download_guid_);
    }
  }

  void CheckDownloadAllowed(
      const content::WebContents::Getter& getter,
      const GURL& url,
      const std::string& method,
      std::optional<url::Origin> initiator,
      bool redirect,
      bool content_initiated,
      const std::string& mime,
      std::optional<ui::PageTransition> transition,
      content::CheckDownloadAllowedCallback callback) override {
    auto* contents = getter.Run();
    auto* frame = contents ? contents->GetPrimaryMainFrame() : nullptr;
    auto* files = frame ? lookup_(frame) : nullptr;
    if (!files || files->download_guid_.empty() || !files->Current() ||
        !content_initiated || redirect || method != "GET" ||
        !url.SchemeIsHTTPOrHTTPS() || url.has_username() ||
        url.has_password() ||
        !frame->GetLastCommittedOrigin().IsSameOriginWith(url) ||
        initiator != frame->GetLastCommittedOrigin()) {
      std::move(callback).Run(false);
      return;
    }
    DownloadManagerDelegate::CheckDownloadAllowed(
        getter, url, method, initiator, redirect, content_initiated, mime,
        transition, std::move(callback));
  }

  void Gate(const download::DownloadCreateInfo& info,
            content::DownloadManagerImpl::ApproveFile approve) {
    auto* frame = Host::FromID(info.render_process_id, info.render_frame_id);
    auto* files = frame ? lookup_(frame) : nullptr;
    const auto& headers = info.response_headers;
    if (!files || info.guid.empty() || info.guid != files->download_guid_ ||
        !info.has_user_gesture || !info.is_content_initiated ||
        info.method != "GET" ||
        info.result != download::DOWNLOAD_INTERRUPT_REASON_NONE ||
        info.url_chain.size() != 1 || !info.url().SchemeIsHTTPOrHTTPS() ||
        info.url().has_username() || info.url().has_password() ||
        !frame->GetLastCommittedOrigin().IsSameOriginWith(info.url()) ||
        info.request_initiator != frame->GetLastCommittedOrigin() ||
        info.fetched_via_service_worker || info.transient || info.offset ||
        !info.save_info || !info.save_info->file_path.empty() ||
        info.save_info->file.IsValid() || info.save_info->offset || !headers ||
        headers->response_code() != 200 ||
        headers->HasHeader("Content-Encoding") ||
        headers->HasHeader("Transfer-Encoding") || info.total_bytes <= 0 ||
        info.total_bytes > kMaxFileBytes ||
        headers->GetContentLength() !=
            base::ByteSize(static_cast<uint64_t>(info.total_bytes)) ||
        !files->Prompt(frame, info.total_bytes)) {
      std::move(approve).Run({});
      return;
    }
    files->approve_ = std::move(approve);
  }

  bool DetermineDownloadTarget(
      Item* item,
      download::DownloadTargetCallback* callback) override {
    auto* frame = content::DownloadItemUtils::GetRenderFrameHost(item);
    auto* files = frame ? lookup_(frame) : nullptr;
    download::DownloadTargetInfo target;
    if (files && files->item_ == item && files->Current() &&
        !item->IsDangerous() && !item->IsInsecure()) {
      target.target_path = target.intermediate_path = files->path_;
    }
    std::move(*callback).Run(std::move(target));
    return true;
  }

  void AttachExtraInfo(Item* item) override {
    auto* frame = content::DownloadItemUtils::GetRenderFrameHost(item);
    auto* files = frame ? lookup_(frame) : nullptr;
    if (files && files->Current() && !files->path_.empty() &&
        item->GetForcedFilePath() == files->path_ && !files->item_) {
      files->item_ = item;
      item->AddObserver(files);
    }
  }

 private:
  Files* (*lookup_)(Host*);
};

void Files::Install(content::BrowserContext* context, Files* (*lookup)(Host*)) {
  static base::NoDestructor<Downloads> downloads(lookup);
  auto* manager =
      static_cast<content::DownloadManagerImpl*>(context->GetDownloadManager());
  manager->SetDelegate(downloads.get());
  manager->SetFileGate(
      base::BindRepeating(&Downloads::Gate, base::Unretained(downloads.get())));
}

Files::Files(content::WebContents* contents) {
  headless::HeadlessWebContentsImpl::From(contents)->SetFileChooser(
      base::BindRepeating(&Files::Open, lifetime_.GetWeakPtr()));
}

Files::~Files() {
  Cancel();
}

void Files::Arm(const std::shared_ptr<Attachment>& client,
                int claim,
                Host* frame) {
  if (id_) {
    return;
  }
  download_guid_.clear();
  gesture_ = {};
  if (!frame->IsInPrimaryMainFrame()) {
    return;
  }
  client_ = client;
  view_ = client->view;
  claim_ = claim;
  document_ = frame->GetWeakDocumentPtr();
  gesture_ = base::TimeTicks::Now();
}

bool Files::Current() const {
  auto client = client_.lock();
  auto* frame = document_.AsRenderFrameHostIfValid();
  return client && !client->closed && client->view == view_ && frame &&
         frame->IsActive() && frame->IsInPrimaryMainFrame() &&
         Directory().Current(client->reconnect_id, client->generation);
}

void Files::Send(base::DictValue message) {
  auto client = client_.lock();
  if (!client || client->closed || client->view != view_) {
    return;
  }
  auto json = base::WriteJson(std::move(message)
                                  .Set("kind", "file")
                                  .Set("id", id_)
                                  .Set("claim", claim_)
                                  .Set("view", view_));
  base::AutoLock lock(client->lock);
  client->pending.view = view_;
  client->pending.file = std::move(*json);
  client->Wake();
}

bool Files::Prompt(Host* frame, int size) {
  static int next_id = 0;
  if (id_ || !Current() || frame != document_.AsRenderFrameHostIfValid() ||
      gesture_.is_null() ||
      base::TimeTicks::Now() - gesture_ > base::Seconds(5) ||
      !frame->GetLastCommittedOrigin().GetURL().SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  gesture_ = {};
  download_guid_.clear();
  id_ = ++next_id;
  size_ = size;
  Send(base::DictValue()
           .Set("action", size ? "save" : "open")
           .Set("origin", frame->GetLastCommittedOrigin().Serialize())
           .Set("size", size));
  timeout_.Start(FROM_HERE, base::Minutes(2), this, &Files::Cancel);
  return true;
}

void Files::Open(Host* frame,
                 Listener listener,
                 const blink::mojom::FileChooserParams& params) {
  if (params.mode != Mode::kOpen || params.open_writable ||
      params.use_media_capture || uploads_.size() >= 8 || !Prompt(frame, 0)) {
    listener->FileSelectionCanceled();
    return;
  }
  listener_ = std::move(listener);
}

void Files::Reply(const base::DictValue& command) {
  if (!id_ || command.FindInt("id") != id_) {
    return;
  }
  const auto* action = command.FindString("action");
  if (!Current() || pending_ || !action) {
    Cancel();
    return;
  }
  std::optional<std::string> bytes;
  std::u16string name;
  if (*action == "upload" && listener_ && command.size() == 8) {
    bytes = DecodeFile(command.FindInt("size").value_or(-1),
                       command.FindString("data"));
    const auto* filename = command.FindString("name");
    if (!bytes || !filename || !ValidDisplayName(*filename)) {
      Cancel();
      return;
    }
    name = base::UTF8ToUTF16(*filename);
  } else if (*action != "save" || !approve_ || command.size() != 5) {
    Cancel();
    return;
  }
  pending_ = base::MakeRefCounted<Scratch>();
  download::GetDownloadTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&Scratch::Prepare, pending_, std::move(bytes)),
      base::BindOnce(&Files::Prepared, operations_.GetWeakPtr(),
                     std::move(name)));
}

void Files::Prepared(std::u16string name, base::FilePath path) {
  if (!Current() || path.empty()) {
    Cancel();
    return;
  }
  if (approve_) {
    path_ = path;
    std::move(approve_).Run(std::move(path));
    return;
  }
  auto native = blink::mojom::NativeFileInfo::New();
  native->file_path = std::move(path);
  native->display_name = std::move(name);
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  files.push_back(
      blink::mojom::FileChooserFileInfo::NewNativeFile(std::move(native)));
  uploads_.push_back(std::move(pending_));
  auto listener = std::move(listener_);
  id_ = 0;
  timeout_.Stop();
  listener->FileSelected(std::move(files), {}, Mode::kOpen);
}

void Files::OnDownloadUpdated(Item* item) {
  if (item->GetState() == Item::IN_PROGRESS) {
    return;
  }
  item->RemoveObserver(this);
  item_ = nullptr;
  // Removing an item synchronously inside UpdateObservers is not allowed.
  auto* context = content::DownloadItemUtils::GetBrowserContext(item);
  content::GetUIThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<content::BrowserContext> context, std::string guid) {
            if (context) {
              if (auto* done =
                      context->GetDownloadManager()->GetDownloadByGuid(guid)) {
                done->Remove();
              }
            }
          },
          context->GetWeakPtr(), item->GetGuid()));
  if (item->GetState() != Item::COMPLETE || !Current() ||
      item->GetFullPath() != path_ || item->GetReceivedBytes() != size_ ||
      item->IsDangerous() || item->IsInsecure()) {
    Cancel();
    return;
  }
  download::GetDownloadTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](base::FilePath path) {
            std::string bytes;
            if (!base::ReadFileToStringWithMaxSize(path, &bytes,
                                                   kMaxFileBytes)) {
              bytes.clear();
            }
            return bytes;
          },
          path_),
      base::BindOnce(&Files::Complete, operations_.GetWeakPtr()));
}

void Files::OnDownloadDestroyed(Item*) {
  item_ = nullptr;
  Cancel();
}

void Files::Complete(std::string bytes) {
  if (Current() && bytes.size() == static_cast<size_t>(size_)) {
    Send(base::DictValue()
             .Set("action", "data")
             .Set("size", size_)
             .Set("data", base::Base64Encode(bytes)));
    id_ = 0;
  }
  Cancel();
}

void Files::Cancel() {
  gesture_ = {};
  download_guid_.clear();
  if (id_) {
    Send(base::DictValue().Set("action", "cancel"));
    id_ = 0;
  }
  timeout_.Stop();
  operations_.InvalidateWeakPtrs();
  if (item_) {
    item_->RemoveObserver(this);
    auto* item = item_.get();
    item_ = nullptr;
    item->Remove();
  }
  pending_.reset();
  path_.clear();
  if (listener_) {
    std::exchange(listener_, nullptr)->FileSelectionCanceled();
  }
  if (approve_) {
    std::move(approve_).Run({});
  }
}

void Files::NewDocument() {
  Cancel();
  uploads_.clear();
}
}  // namespace gallium
