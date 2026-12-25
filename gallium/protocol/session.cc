// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/protocol/session.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "base/base64.h"
#include "base/check.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/time/default_tick_clock.h"
#include "base/version_info/version_info_values.h"
#include "gallium/protocol/buildflags.h"

namespace gallium {

bool ValidDisplayName(std::string_view name) {
  constexpr std::string_view allowed =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._- ";
  return !name.empty() && name.size() <= 128 && name.front() != '.' &&
         base::ContainsOnlyChars(name, allowed);
}

std::optional<std::string> DecodeFile(int size, const std::string* encoded) {
  std::string bytes;
  if (size < 0 || size > kMaxFileBytes || !encoded ||
      encoded->size() != 4u * ((size + 2) / 3) ||
      !base::Base64Decode(*encoded, &bytes) ||
      bytes.size() != static_cast<size_t>(size) ||
      base::Base64Encode(bytes) != *encoded) {
    return std::nullopt;
  }
  return bytes;
}

namespace {

using Status = SessionStatus;
using Frame = base::expected<std::string, Status>;

constexpr size_t kMaxName = 128;
constexpr size_t kMaxSessions = 128;
constexpr size_t kMaxAttachments = 256;
constexpr auto kReconnectLifetime = base::Minutes(10);
constexpr size_t kIdBytes = 16;
constexpr size_t kMaxFrame = 32 * 1024;
static_assert(5 + kMaxSessions * (1 + kMaxName) <= kMaxFrame);

bool ValidName(std::string_view name) {
  if (name.empty() || name.size() > kMaxName ||
      base::TrimWhitespaceASCII(name, base::TRIM_ALL) != name) {
    return false;
  }
  auto is_control = [](unsigned char byte) {
    return byte < 0x20 || byte == 0x7f;
  };
  return std::ranges::none_of(name, is_control) && base::IsStringUTF8(name);
}

bool ValidId(std::string_view id) {
  return id.size() == 2 * kIdBytes &&
         id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string Identity(std::string_view build_id) {
  CHECK(ValidName(build_id));
  return base::StrCat({"gallium/11\t", build_id});
}

bool ReadExactly(SessionStream& stream, base::span<char> remaining) {
  while (!remaining.empty()) {
    size_t count = stream.Read(remaining);
    if (!count || count > remaining.size()) {
      return false;
    }
    remaining = remaining.subspan(count);
  }
  return true;
}

Frame ReadFrame(SessionStream& stream) {
  std::array<uint8_t, 2> header;
  if (!ReadExactly(stream, base::as_writable_chars(base::span(header)))) {
    return base::unexpected(Status::kDisconnected);
  }
  size_t size = base::U16FromBigEndian(header);
  if (!size || size > kMaxFrame) {
    return base::unexpected(Status::kProtocolError);
  }
  std::string body(size, '\0');
  if (!ReadExactly(stream, base::span(body))) {
    return base::unexpected(Status::kDisconnected);
  }
  return body;
}

bool WriteFrame(SessionStream& stream, std::string_view body) {
  CHECK(!body.empty() && body.size() <= kMaxFrame);
  auto header = base::U16ToBigEndian(base::checked_cast<uint16_t>(body.size()));
  return stream.Write(base::StrCat({base::as_string_view(header), body}));
}

bool WriteJson(SessionStream& stream, std::string_view json) {
  auto header = base::U32ToBigEndian(base::checked_cast<uint32_t>(json.size()));
  return stream.Write(base::as_string_view(header)) && stream.Write(json);
}

Frame ReadJson(SessionStream& stream, size_t limit) {
  std::array<uint8_t, 4> header;
  if (!ReadExactly(stream, base::as_writable_chars(base::span(header)))) {
    return base::unexpected(Status::kDisconnected);
  }
  size_t size = base::U32FromBigEndian(header);
  if (!size || size > limit) {
    return base::unexpected(Status::kProtocolError);
  }
  std::string json(size, '\0');
  if (!ReadExactly(stream, base::span(json))) {
    return base::unexpected(Status::kDisconnected);
  }
  return json;
}

}  // namespace

bool ValidSweepAngles(double start, double end) {
  return std::abs(start) <= 262144 && std::abs(end) <= 262144 &&
         end - start == 360 &&
         static_cast<float>(end) - static_cast<float>(start) == 360;
}

bool ValidRadialGradient(float cx, float cy, float radius) {
  constexpr float limit = 262144;
  return std::abs(cx) <= limit && std::abs(cy) <= limit &&
         radius >= 1.f / 256 && radius <= limit;
}

bool ValidGradientMatrix(const std::array<float, 6>& matrix) {
  const auto [a, b, c, d, tx, ty] = matrix;
  constexpr float limit = 262144;
  // Bound both the local transform and the inverse used for sampling.
  const float determinant = a * d - b * c;
  return std::abs(tx) <= limit && std::abs(ty) <= limit &&
         std::isfinite(determinant) && std::abs(determinant) >= 1.f / 16384 &&
         std::max({std::abs(a), std::abs(b), std::abs(c), std::abs(d)}) <=
             128 * std::min(1.f, std::abs(determinant));
}

std::string_view SessionBuildId() {
  constexpr std::string_view configured = BUILDFLAG(GALLIUM_BUILD_ID);
  if constexpr (configured.empty()) {
    return "m8-" LAST_CHANGE;
  } else {
    return configured;
  }
}

SessionClient::SessionClient(SessionStream& stream, std::string_view build_id)
    : stream_(stream), identity_(Identity(build_id)) {}
SessionClient::~SessionClient() = default;

SessionStatus SessionClient::Handshake() {
  if (ready_) {
    return Status::kProtocolError;
  }
  if (!WriteFrame(*stream_, base::StrCat({"hello\t", identity_}))) {
    return Status::kDisconnected;
  }
  auto reply = ReadFrame(*stream_);
  if (!reply.has_value()) {
    return reply.error();
  }
  if (*reply == "incompatible") {
    return Status::kIncompatible;
  }
  if (*reply != base::StrCat({"ready\t", identity_})) {
    return Status::kProtocolError;
  }
  ready_ = true;
  return Status::kOk;
}

Frame SessionClient::Exchange(std::string_view request) {
  if (!ready_ || !reconnect_id_.empty()) {
    return base::unexpected(Status::kProtocolError);
  }
  // Don't allow another request until the entire reply has been validated.
  ready_ = false;
  if (!WriteFrame(*stream_, request)) {
    return base::unexpected(Status::kDisconnected);
  }
  return ReadFrame(*stream_);
}

base::expected<SessionNames, SessionStatus> SessionClient::List() {
  auto reply = Exchange("list");
  if (!reply.has_value()) {
    return base::unexpected(reply.error());
  }
  std::string_view remaining = *reply;
  constexpr std::string_view prefix = "names";
  if (!remaining.starts_with(prefix)) {
    return base::unexpected(Status::kProtocolError);
  }
  remaining.remove_prefix(prefix.size());
  SessionNames names;
  while (!remaining.empty()) {
    if (remaining.front() != '\t' || names.size() == kMaxSessions) {
      return base::unexpected(Status::kProtocolError);
    }
    remaining.remove_prefix(1);
    auto name = remaining.substr(0, remaining.find('\t'));
    if (!ValidName(name) || std::ranges::contains(names, name)) {
      return base::unexpected(Status::kProtocolError);
    }
    names.emplace_back(name);
    remaining.remove_prefix(name.size());
  }
  ready_ = true;
  return names;
}

SessionStatus SessionClient::Create(std::string_view name) {
  if (!ValidName(name)) {
    return Status::kInvalidName;
  }
  auto reply = Exchange(base::StrCat({"create\t", name}));
  if (!reply.has_value()) {
    return reply.error();
  }
  ready_ = *reply == "created" || *reply == "exists" || *reply == "full";
  if (*reply == "exists") {
    return Status::kAlreadyExists;
  }
  if (*reply == "full") {
    return Status::kFull;
  }
  return ready_ ? Status::kOk : Status::kProtocolError;
}

SessionStatus SessionClient::Select(std::string_view name) {
  return ValidName(name) ? SelectOrResume("select", name)
                         : Status::kInvalidName;
}

SessionStatus SessionClient::Resume(std::string_view id) {
  return ValidId(id) ? SelectOrResume("resume", id) : Status::kProtocolError;
}

SessionStatus SessionClient::SelectOrResume(std::string_view verb,
                                            std::string_view value) {
  auto reply = Exchange(base::StrCat({verb, "\t", value}));
  if (!reply.has_value()) {
    return reply.error();
  }
  if (*reply == "missing" || (verb == "select" && *reply == "full")) {
    ready_ = true;
    return *reply == "missing" ? Status::kNotFound : Status::kFull;
  }
  auto fields = base::SplitStringOnce(*reply, '\t');
  if (!fields || fields->first != "selected" || !ValidId(fields->second) ||
      (verb == "resume" && fields->second != value)) {
    return Status::kProtocolError;
  }
  reconnect_id_ = fields->second;
  ready_ = true;
  return Status::kOk;
}

SessionStatus SessionClient::SendCommand(std::string_view json) {
  if (!ready_ || reconnect_id_.empty() || write_failed_ || json.empty() ||
      json.size() > kMaxCommandBytes) {
    return Status::kProtocolError;
  }
  if (!WriteJson(*stream_, json)) {
    // A terminal server message may still be buffered before EOF.
    write_failed_ = true;
    return Status::kDisconnected;
  }
  return Status::kOk;
}

Frame SessionClient::ReadSnapshot() {
  if (!ready_ || reconnect_id_.empty()) {
    return base::unexpected(Status::kProtocolError);
  }
  auto tag = ReadFrame(*stream_);
  if (!tag.has_value() || *tag != "snapshot") {
    ready_ = false;
    return base::unexpected(tag.has_value() ? Status::kProtocolError
                                            : tag.error());
  }
  auto json = ReadJson(*stream_, kMaxSnapshotBytes);
  if (!json.has_value()) {
    ready_ = false;
  }
  return json;
}

SessionDirectory::SessionDirectory()
    : SessionDirectory(*base::DefaultTickClock::GetInstance()) {}
SessionDirectory::SessionDirectory(const base::TickClock& clock)
    : clock_(clock) {}
SessionDirectory::~SessionDirectory() = default;

bool SessionDirectory::Contains(uint64_t id) {
  base::AutoLock lock(lock_);
  return names_.contains(id);
}

bool SessionDirectory::Destroy(uint64_t id) {
  base::AutoLock lock(lock_);
  std::erase_if(attachments_,
                [id](const auto& entry) { return entry.second.session == id; });
  return names_.erase(id) != 0;
}

SessionDirectory::Attachment* SessionDirectory::Active(std::string_view id,
                                                       uint64_t generation) {
  auto entry = attachments_.find(id);
  if (entry == attachments_.end() || entry->second.generation != generation ||
      !entry->second.expires.is_max()) {
    return nullptr;
  }
  return &entry->second;
}

bool SessionDirectory::Current(std::string_view id, uint64_t generation) {
  base::AutoLock lock(lock_);
  return Active(id, generation) != nullptr;
}

bool SessionDirectory::Remember(std::string_view id,
                                uint64_t generation,
                                int view) {
  base::AutoLock lock(lock_);
  auto* attachment = Active(id, generation);
  if (!attachment || view < 0) {
    return false;
  }
  attachment->view = view;
  return true;
}

void SessionDirectory::Release(std::string_view id, uint64_t generation) {
  base::AutoLock lock(lock_);
  if (auto* attachment = Active(id, generation)) {
    attachment->expires = clock_->NowTicks() + kReconnectLifetime;
  }
}

SessionServer::SessionServer(SessionStream& stream, std::string_view build_id)
    : stream_(stream), identity_(Identity(build_id)) {}
SessionServer::~SessionServer() = default;

bool SessionServer::SendSnapshot(std::string_view json) {
  if (selected_.empty() || json.empty() || json.size() > kMaxSnapshotBytes) {
    return false;
  }
  return WriteFrame(*stream_, "snapshot") && WriteJson(*stream_, json);
}

Frame SessionServer::ReadCommand() {
  if (selected_.empty()) {
    return base::unexpected(Status::kProtocolError);
  }
  return ReadJson(*stream_, kMaxCommandBytes);
}

SessionStatus SessionServer::ServeOne(SessionDirectory& directory) {
  if (!selected_.empty()) {
    return Status::kProtocolError;
  }
  auto request = ReadFrame(*stream_);
  if (!request.has_value()) {
    return request.error();
  }
  if (!ready_) {
    if (!request->starts_with("hello\t")) {
      return Status::kProtocolError;
    }
    if (*request != base::StrCat({"hello\t", identity_})) {
      return WriteFrame(*stream_, "incompatible") ? Status::kIncompatible
                                                  : Status::kDisconnected;
    }
    ready_ = WriteFrame(*stream_, base::StrCat({"ready\t", identity_}));
    return ready_ ? Status::kOk : Status::kDisconnected;
  }
  std::string reply = Dispatch(*request, directory);
  if (reply.empty()) {
    return Status::kProtocolError;
  }
  if (WriteFrame(*stream_, reply)) {
    return Status::kOk;
  }
  if (!reconnect_id_.empty()) {
    directory.Release(reconnect_id_, generation_);
  }
  return Status::kDisconnected;
}

std::string SessionServer::Dispatch(std::string_view request,
                                    SessionDirectory& directory) {
  if (request == "list") {
    base::AutoLock lock(directory.lock_);
    std::string reply = "names";
    for (const auto& [id, name] : directory.names_) {
      base::StrAppend(&reply, {"\t", name});
    }
    return reply;
  }
  auto fields = base::SplitStringOnce(request, '\t');
  if (!fields || !ValidName(fields->second)) {
    return {};
  }
  const auto& [verb, name] = *fields;
  base::AutoLock lock(directory.lock_);
  auto& attachments = directory.attachments_;
  if (verb == "resume") {
    if (!ValidId(name)) {
      return {};
    }
    auto record = attachments.find(name);
    if (record == attachments.end()) {
      return "missing";
    }
    auto& attachment = record->second;
    if (attachment.expires <= directory.clock_->NowTicks() ||
        attachment.generation == UINT64_MAX) {
      attachments.erase(record);
      return "missing";
    }
    attachment.expires = base::TimeTicks::Max();
    generation_ = ++attachment.generation;
    resume_view_ = attachment.view;
    selected_id_ = attachment.session;
    selected_ = directory.names_.at(selected_id_);
    reconnect_id_ = name;
    return base::StrCat({"selected\t", reconnect_id_});
  }
  auto entry = std::ranges::find_if(directory.names_, [name](const auto& item) {
    return item.second == name;
  });
  bool exists = entry != directory.names_.end();
  if (verb == "create") {
    if (exists) {
      return "exists";
    }
    if (directory.names_.size() == kMaxSessions || !directory.next_id_) {
      return "full";
    }
    directory.names_.emplace(directory.next_id_++, name);
    return "created";
  }
  if (verb == "select") {
    if (!exists) {
      return "missing";
    }
    if (attachments.size() == kMaxAttachments) {
      auto oldest = std::ranges::min_element(
          attachments, {},
          [](const auto& item) { return item.second.expires; });
      if (oldest->second.expires.is_max()) {
        return "full";
      }
      attachments.erase(oldest);
    }
    std::array<uint8_t, kIdBytes> bytes;
    do {
      base::RandBytes(bytes);
      reconnect_id_ = base::HexEncodeLower(bytes);
    } while (attachments.contains(reconnect_id_));
    selected_ = name;
    selected_id_ = entry->first;
    auto& attachment = attachments[reconnect_id_];
    attachment.session = selected_id_;
    generation_ = attachment.generation;
    return base::StrCat({"selected\t", reconnect_id_});
  }
  return {};
}

}  // namespace gallium
