// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_INSPECTOR_H_
#define GALLIUM_SERVER_INSPECTOR_H_

#include <deque>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/isolated_world_ids.h"

namespace gallium {

inline constexpr int kInspectorWorld =
    content::ISOLATED_WORLD_ID_CONTENT_END + 1;

class Inspector final : public content::DevToolsAgentHostClient {
 public:
  using Host = content::DevToolsAgentHost;
  Inspector(content::RenderFrameHost& frame,
            base::RepeatingCallback<bool()> valid,
            base::OnceClosure close);
  ~Inspector() override;
  bool Start();
  void Snapshot(
      base::OnceCallback<void(base::ListValue, base::ListValue)> reply);

 private:
  void DispatchProtocolMessage(Host*, base::span<const uint8_t>) override;
  void AgentHostClosed(Host*) override;
  bool MayAttachToURL(const GURL&, bool) override;
  bool MayAttachToRenderFrameHost(content::RenderFrameHost*) override;
  bool MayAttachToWorker(Host*) override;
  bool IsTrusted() override;
  bool MayReadLocalFiles() override;
  bool MayWriteLocalFiles() override;
  bool AllowUnsafeOperations() override;
  void Fail();
  void ReadDOM();
  void Received(base::Value value);

  content::WeakDocumentPtr document_;
  base::RepeatingCallback<bool()> valid_;
  scoped_refptr<Host> host_;
  int context_ = 0;
  bool enabled_ = false;
  base::TimeTicks interval_;
  int events_ = 0;
  size_t remaining_bytes_ = 4 * 1024 * 1024;
  base::OnceClosure close_;
  base::OneShotTimer shutdown_;
  std::deque<std::string> lines_;
  base::OnceCallback<void(base::ListValue, base::ListValue)> reply_;
  base::WeakPtrFactory<Inspector> weak_{this};
};

}  // namespace gallium
#endif  // GALLIUM_SERVER_INSPECTOR_H_
