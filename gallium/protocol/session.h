// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_PROTOCOL_SESSION_H_
#define GALLIUM_PROTOCOL_SESSION_H_

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/types/expected.h"

namespace gallium {

// Shared by the picker and server binaries built in the same output tree.
std::string_view SessionBuildId();

// Blocking byte stream. Read returns a short count or zero on EOF/error;
// Write sends all bytes or fails. Must outlive the endpoint.
class SessionStream {
 public:
  virtual ~SessionStream() = default;
  virtual size_t Read(base::span<char> buffer) = 0;
  virtual bool Write(std::string_view bytes) = 0;
};

enum class SessionStatus {
  kOk,
  kDisconnected,
  kProtocolError,
  kIncompatible,
  kInvalidName,
  kAlreadyExists,
  kFull,
  kNotFound,
};

using SessionNames = std::vector<std::string>;
inline constexpr size_t kMaxSnapshotBytes = 2 * 1024 * 1024;
inline constexpr size_t kImageChunkBytes = 64 * 1024;
inline constexpr size_t kMaxImageBytes = 1024 * 1024;
inline constexpr size_t kStaticDrawBytes = 2 * kMaxImageBytes;
// Internal capture only. Extra space is exclusively for static asset bodies.
inline constexpr size_t kCaptureLimit = 2 * kMaxSnapshotBytes;
inline constexpr size_t kMaxPaintOps = 8192;
inline constexpr int kMaxShadowSigma = 48;
bool ValidGradientMatrix(const std::array<float, 6>& matrix);
bool ValidSweepAngles(double start, double end);
bool ValidRadialGradient(float cx, float cy, float radius);
inline constexpr std::array<float, 20> kInvertRGB = {
    -1, 0, 0, 0, 1, 0, -1, 0, 0, 1, 0, 0, -1, 0, 1, 0, 0, 0, 1, 0};

inline constexpr size_t kMaxCommandBytes = 128 * 1024;
// One complete file fits in one command, with no chunk queue or partial state.
inline constexpr int kMaxFileBytes = 64 * 1024;
bool ValidDisplayName(std::string_view name);
std::optional<std::string> DecodeFile(int size, const std::string* encoded);

// Handshake through Select or Resume on one sequence. After selection a single
// reader and a single writer may run concurrently on a duplex stream.
class SessionClient {
 public:
  SessionClient(SessionStream& stream, std::string_view build_id);
  SessionClient(const SessionClient&) = delete;
  SessionClient& operator=(const SessionClient&) = delete;
  ~SessionClient();

  [[nodiscard]] SessionStatus Handshake();
  [[nodiscard]] base::expected<SessionNames, SessionStatus> List();
  [[nodiscard]] SessionStatus Create(std::string_view name);
  [[nodiscard]] SessionStatus Select(std::string_view name);
  [[nodiscard]] SessionStatus Resume(std::string_view id);
  const std::string& reconnect_id() const { return reconnect_id_; }
  [[nodiscard]] SessionStatus SendCommand(std::string_view json);
  [[nodiscard]] base::expected<std::string, SessionStatus> ReadSnapshot();

 private:
  base::expected<std::string, SessionStatus> Exchange(std::string_view request);
  SessionStatus SelectOrResume(std::string_view verb, std::string_view value);

  const raw_ref<SessionStream> stream_;
  const std::string identity_;
  std::atomic<bool> ready_ = false;
  std::string reconnect_id_;
  bool write_failed_ = false;
};

// One directory per running server, shared across connections.
class SessionDirectory {
 public:
  SessionDirectory();
  explicit SessionDirectory(const base::TickClock& clock);
  ~SessionDirectory();

  bool Contains(uint64_t id);
  bool Destroy(uint64_t id);

  // Release after streaming ends. A newer Resume fences the old generation
  // even if its disconnect has not yet been detected.
  bool Remember(std::string_view id, uint64_t generation, int view);
  bool Current(std::string_view id, uint64_t generation);
  void Release(std::string_view id, uint64_t generation);

 private:
  friend class SessionServer;
  struct Attachment {
    uint64_t session;
    uint64_t generation = 1;
    int view = 0;
    base::TimeTicks expires = base::TimeTicks::Max();
  };
  Attachment* Active(std::string_view id, uint64_t generation)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);
  const raw_ref<const base::TickClock> clock_;
  base::Lock lock_;
  std::map<std::string, Attachment, std::less<>> attachments_ GUARDED_BY(lock_);
  uint64_t next_id_ GUARDED_BY(lock_) = 1;
  std::map<uint64_t, std::string> names_ GUARDED_BY(lock_);
};

class SessionServer {
 public:
  SessionServer(SessionStream& stream, std::string_view build_id);
  SessionServer(const SessionServer&) = delete;
  SessionServer& operator=(const SessionServer&) = delete;
  ~SessionServer();

  // Close the connection on any non-kOk result. Application errors are
  // delivered to the client without terminating the connection.
  [[nodiscard]] SessionStatus ServeOne(SessionDirectory& directory);
  const std::string& selected() const { return selected_; }
  uint64_t selected_id() const { return selected_id_; }
  const std::string& reconnect_id() const { return reconnect_id_; }
  bool resumed() const { return generation_ > 1; }
  int resume_view() const { return resume_view_; }
  uint64_t generation() const { return generation_; }
  [[nodiscard]] base::expected<std::string, SessionStatus> ReadCommand();
  [[nodiscard]] bool SendSnapshot(std::string_view json);

 private:
  std::string Dispatch(std::string_view request, SessionDirectory& directory);

  const raw_ref<SessionStream> stream_;
  const std::string identity_;
  bool ready_ = false;
  std::string selected_;
  uint64_t selected_id_ = 0;
  std::string reconnect_id_;
  uint64_t generation_ = 0;
  int resume_view_ = 0;
};

}  // namespace gallium

#endif  // GALLIUM_PROTOCOL_SESSION_H_
