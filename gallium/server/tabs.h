// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_TABS_H_
#define GALLIUM_SERVER_TABS_H_

#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>

#include "base/files/scoped_file.h"
#include "base/synchronization/lock.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/public/common/child_process_id.h"

namespace headless {
class HeadlessBrowserContext;
}

namespace gallium {
inline bool ValidViewport(const base::DictValue& value) {
  int width = value.FindInt("width").value_or(0);
  int height = value.FindInt("height").value_or(0);
  return width > 0 && width <= 2048 && height > 0 && height <= 2048;
}

struct Frame {
  int source;
  base::DictValue state;
};

struct Outbox {
  int view = 0;
  bool reset = false;
  bool destroyed = false;
  std::string state;
  std::string clipboard;
  std::shared_ptr<const Frame> frame;
  int commit = 0;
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
  base::Lock lock;
  Outbox pending GUARDED_BY(lock);

  // UI sequence only.
  int view = 0;
  void Wake();
};

class SessionDirectory;
SessionDirectory& Directory();
void StartTabs(headless::HeadlessBrowserContext* context);
void Attach(std::shared_ptr<Attachment> client);
void Dispatch(std::shared_ptr<Attachment> client, base::DictValue command);
void Detach(std::shared_ptr<Attachment> client);
void Publish(content::ChildProcessId process,
             const base::UnguessableToken& surface,
             std::shared_ptr<const Frame> frame);
}  // namespace gallium

#endif  // GALLIUM_SERVER_TABS_H_
