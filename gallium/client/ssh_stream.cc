// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/ssh_stream.h"

#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>

#include "base/posix/eintr_wrapper.h"
#include "base/process/launch.h"
#include "base/time/time.h"

namespace gallium {

SshStream::SshStream() = default;

SshStream::~SshStream() {
  socket_.reset();
  if (process_.IsValid() && !process_.WaitForExitWithTimeout({}, nullptr)) {
    process_.Terminate(0, true);
  }
}

std::u16string_view SshStream::Start(std::string_view destination) {
  auto argv = SshCommand(destination);
  if (argv.empty()) {
    return u"Enter an SSH alias, hostname or user@host, without options.";
  }

  int pair[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) {
    return u"Cannot create a local socket for SSH.";
  }
  base::ScopedFD child(pair[1]);
  {
    base::AutoLock lock(startup_lock_);
    socket_.reset(pair[0]);
    if (cancelled_) {
      return u"Cancelled.";
    }
  }
  const timeval timeout{.tv_sec = 30, .tv_usec = 0};
  if (setsockopt(socket_.get(), SOL_SOCKET, SO_SNDTIMEO, &timeout,
                 sizeof(timeout)) != 0) {
    return u"Cannot configure the local SSH socket.";
  }
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) {
    return u"Cannot create a diagnostics socket for SSH.";
  }
  errors_.reset(pair[0]);
  base::ScopedFD child_errors(pair[1]);
  base::LaunchOptions options;
  options.kill_on_parent_death = true;
  options.environment["LC_ALL"] = "C";
  options.fds_to_remap = {{child.get(), STDIN_FILENO},
                          {child.get(), STDOUT_FILENO},
                          {child_errors.get(), STDERR_FILENO}};
  process_ = base::LaunchProcess(argv, options);
  if (!process_.IsValid()) {
    return u"Cannot launch system SSH.";
  }
  return {};
}

SshFailure SshStream::Disconnected() {
  Shutdown();
  int exit_code;
  if (!process_.WaitForExitWithTimeout(base::Seconds(5), &exit_code)) {
    return {u"No response from SSH or the remote Gallium bridge."};
  }
  process_.Close();
  DrainDiagnostics();
  return ClassifySshExit(exit_code, diagnostics_);
}

void SshStream::DrainDiagnostics() {
  // Keep only the tail and yield to protocol I/O even on noisy connections.
  constexpr size_t kLimit = 8192;
  std::array<char, 4096> buffer;
  for (int reads = 0; errors_.is_valid() && reads < 64; ++reads) {
    ssize_t count = HANDLE_EINTR(
        recv(errors_.get(), buffer.data(), buffer.size(), MSG_DONTWAIT));
    if (count <= 0) {
      if (!count || errno != EAGAIN) {
        errors_.reset();
      }
      return;
    }
    diagnostics_.append(buffer.data(), static_cast<size_t>(count));
    if (diagnostics_.size() > kLimit) {
      diagnostics_.erase(0, diagnostics_.size() - kLimit);
    }
  }
}

bool SshStream::WaitForData(int timeout_ms) {
  const auto start = base::TimeTicks::Now();
  while (true) {
    pollfd fds[] = {{socket_.get(), POLLIN, 0}, {errors_.get(), POLLIN, 0}};
    int remaining = timeout_ms;
    if (timeout_ms >= 0) {
      const auto elapsed = (base::TimeTicks::Now() - start).InMilliseconds();
      if (elapsed >= timeout_ms) {
        return false;
      }
      remaining -= static_cast<int>(elapsed);
    }
    if (HANDLE_EINTR(poll(fds, 2, remaining)) <= 0) {
      return false;
    }
    if (fds[1].revents) {
      DrainDiagnostics();
    }
    if (fds[0].revents) {
      return fds[0].revents & POLLIN;
    }
  }
}

bool SshStream::WaitForSnapshot() {
  return WaitForData(-1);
}

void SshStream::Shutdown() {
  base::AutoLock lock(startup_lock_);
  cancelled_ = true;
  if (socket_.is_valid()) {
    shutdown(socket_.get(), SHUT_RDWR);
  }
}

size_t SshStream::Read(base::span<char> buffer) {
  if (!WaitForData(30000)) {
    return 0;
  }
  const ssize_t count =
      HANDLE_EINTR(recv(socket_.get(), buffer.data(), buffer.size(), 0));
  return count > 0 ? static_cast<size_t>(count) : 0;
}

bool SshStream::Write(std::string_view bytes) {
  while (!bytes.empty()) {
    const ssize_t count = HANDLE_EINTR(
        send(socket_.get(), bytes.data(), bytes.size(), MSG_NOSIGNAL));
    if (count <= 0) {
      // On peer exit drain pending messages; on a send timeout wake the reader.
      if (count == 0 || errno != EPIPE) {
        Shutdown();
      }
      return false;
    }
    bytes.remove_prefix(count);
  }
  return true;
}

}  // namespace gallium
