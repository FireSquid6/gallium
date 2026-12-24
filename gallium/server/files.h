// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_FILES_H_
#define GALLIUM_SERVER_FILES_H_

#include <memory>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "components/download/public/common/download_item.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/weak_document_ptr.h"

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace gallium {
struct Attachment;
class Scratch;

class Files final : public download::DownloadItem::Observer {
 public:
  static void Install(content::BrowserContext* context,
                      Files* (*lookup)(content::RenderFrameHost*));
  explicit Files(content::WebContents* contents);
  ~Files() override;
  void Arm(const std::shared_ptr<Attachment>& client,
           int claim,
           content::RenderFrameHost* frame);
  void Cancel();
  void NewDocument();
  void Reply(const base::DictValue& command);

 private:
  class Downloads;
  using Item = download::DownloadItem;
  using Listener = scoped_refptr<content::FileSelectListener>;
  void Open(content::RenderFrameHost* frame,
            Listener listener,
            const blink::mojom::FileChooserParams& params);
  bool Current() const;
  bool Prompt(content::RenderFrameHost* frame, int size);
  void Send(base::DictValue message);
  void Prepared(std::u16string name, base::FilePath path);
  void OnDownloadUpdated(Item* item) override;
  void OnDownloadDestroyed(Item* item) override;
  void Complete(std::string bytes);

  std::weak_ptr<Attachment> client_;
  int view_ = 0;
  int claim_ = 0;
  base::FilePath path_;
  content::WeakDocumentPtr document_;
  base::TimeTicks gesture_;
  std::string download_guid_;
  int id_ = 0;
  int size_ = 0;
  base::OneShotTimer timeout_;
  Listener listener_;
  base::OnceCallback<void(base::FilePath)> approve_;
  raw_ptr<Item> item_ = nullptr;
  scoped_refptr<Scratch> pending_;
  std::vector<scoped_refptr<Scratch>> uploads_;
  base::WeakPtrFactory<Files> operations_{this};
  base::WeakPtrFactory<Files> lifetime_{this};
};
}  // namespace gallium
#endif  // GALLIUM_SERVER_FILES_H_
