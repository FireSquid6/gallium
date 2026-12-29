// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_TABS_H_
#define GALLIUM_SERVER_TABS_H_

#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/scoped_file.h"
#include "base/synchronization/atomic_flag.h"
#include "base/synchronization/lock.h"
#include "base/values.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "content/public/common/child_process_id.h"
#include "gallium/protocol/scroll.h"
#include "gallium/server/export.mojom.h"
#include "gallium/server/media_receipt.h"
#include "gallium/server/segment_receipts.h"
#include "mojo/public/cpp/bindings/shared_remote.h"

namespace content {
class RenderFrameHost;
}

namespace headless {
class HeadlessBrowserContext;
}

namespace gallium {
struct Frame;
struct ImagePublication;

struct Outbox {
  int view = 0;
  bool reset = false;
  bool destroyed = false;
  std::string state;
  std::string clipboard;
  std::string file;
  int ticket = 0;
  std::string inspection;
  int video_layer = 0;
  int audio_player = -1;
  MediaReceipt::Pin standalone;
  std::string audio;
  int64_t audio_ticks = 0;
  uint64_t audio_epoch = 0;
  bool audio_stop = false;
  std::shared_ptr<const ImagePublication> render;
  std::optional<ScrollGrant> scroll;
};

// One identity and bounded mailbox per selected connection. Only the socket
// worker consumes the mailbox; no socket work runs on Chromium's UI thread.
class SessionServer;
struct Attachment {
  explicit Attachment(const SessionServer& server);
  ~Attachment();
  const uint64_t session;
  const std::string reconnect_id;
  const uint64_t generation;
  const bool resumed;
  const base::ScopedFD event;
  std::atomic<bool> closed{false};
  std::atomic<int> queued{0};
  std::atomic<int> inspection_ticket{0};
  std::atomic<uint64_t> audio_epoch{0};
  base::Lock lock;
  Outbox pending GUARDED_BY(lock);
  std::shared_ptr<const ImagePublication> live GUARDED_BY(lock);
  std::shared_ptr<const SegmentReceipts::Pin> segment GUARDED_BY(lock);
  std::shared_ptr<const base::AtomicFlag> video_revoked GUARDED_BY(lock);
  MediaReceipt::Pin standalone GUARDED_BY(lock);
  void RevokeRender();

  // UI sequence only.
  int view = 0;
  int64_t audio_since = 0;
  bool selecting = false;
  void Wake();
};

class SessionDirectory;
SessionDirectory& Directory();
base::FilePath RuntimeDirectory();
void StartTabs(headless::HeadlessBrowserContext* context);
void Attach(std::shared_ptr<Attachment> client);
void Dispatch(std::shared_ptr<Attachment> client, base::DictValue command);
void Detach(std::shared_ptr<Attachment> client);
void Publish(content::ChildProcessId process,
             const viz::LocalSurfaceId& surface,
             std::shared_ptr<Frame> frame,
             const base::flat_map<int, viz::SurfaceId>& slots,
             size_t bytes,
             mojom::PaintStampPtr stamp = nullptr,
             mojo::SharedRemote<mojom::ExportControl> control = {});
bool SetSegmentOutput(content::RenderFrameHost& host,
                      const base::UnguessableToken& attachment,
                      int player,
                      int layer,
                      bool start);
int PublishAudio(content::ChildProcessId process,
                 int layer,
                 int player,
                 int standalone_request,
                 int claim,
                 int64_t ticks,
                 const std::vector<int16_t>& samples,
                 bool stop);
}  // namespace gallium

#endif  // GALLIUM_SERVER_TABS_H_
