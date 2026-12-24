// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_SSH_STREAM_H_
#define GALLIUM_CLIENT_SSH_STREAM_H_

#include <string>
#include <string_view>

#include "base/files/scoped_file.h"
#include "base/process/process.h"
#include "base/synchronization/lock.h"
#include "gallium/client/ssh_command.h"
#include "gallium/protocol/session.h"

namespace gallium {

// One system ssh child per attachment. Use on a dedicated blocking thread.
class SshStream final : public SessionStream {
 public:
  SshStream();
  ~SshStream() override;

  // Empty on successful launch. Authentication happens during the handshake.
  std::u16string_view Start(std::string_view destination);
  SshFailure Disconnected();
  // A static page may have no new commits indefinitely.
  bool WaitForSnapshot();
  // Interrupt startup or both workers without closing/reusing the fd.
  void Shutdown();
  size_t Read(base::span<char> buffer) override;
  bool Write(std::string_view bytes) override;

 private:
  bool WaitForData(int timeout_ms);
  void DrainDiagnostics();

  base::Lock startup_lock_;
  bool cancelled_ GUARDED_BY(startup_lock_) = false;
  base::ScopedFD socket_;
  base::ScopedFD errors_;
  std::string diagnostics_;
  base::Process process_;
};

}  // namespace gallium

#endif  // GALLIUM_CLIENT_SSH_STREAM_H_
