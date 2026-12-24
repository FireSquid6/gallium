// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/local_file.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/base64.h"
#include "base/files/file.h"
#include "base/strings/string_number_conversions.h"
#include "gallium/protocol/session.h"

namespace gallium {
namespace {
// Pin the selection without opening a device, FIFO, or any symlink component.
base::ScopedFD Pin(const base::FilePath& path) {
  if (!path.IsAbsolute() || path.ReferencesParent()) {
    return {};
  }
  base::ScopedFD pinned;
  for (const auto& part : path.GetComponents()) {
    pinned.reset(
        openat(pinned.get(), part.c_str(), O_PATH | O_CLOEXEC | O_NOFOLLOW));
    if (!pinned.is_valid()) {
      return {};
    }
  }
  return pinned;
}

std::string Descriptor(int fd) {
  return "/proc/self/fd/" + base::NumberToString(fd);
}
}  // namespace

std::optional<base::DictValue> ReadUpload(const base::FilePath& selected) {
  auto pinned = Pin(selected);
  struct stat info;
  if (!pinned.is_valid() || fstat(pinned.get(), &info) ||
      !S_ISREG(info.st_mode) || info.st_size < 0 ||
      info.st_size > kMaxFileBytes) {
    return std::nullopt;
  }
  base::File file(open(Descriptor(pinned.get()).c_str(), O_RDONLY | O_CLOEXEC));
  std::string bytes(info.st_size + 1, '\0');
  if (!file.IsValid() || file.ReadAtCurrentPos(base::as_writable_byte_span(
                             bytes)) != static_cast<size_t>(info.st_size)) {
    return std::nullopt;
  }
  bytes.resize(info.st_size);
  std::string name = selected.BaseName().value();
  if (!ValidDisplayName(name)) {
    name = "upload.bin";
  }
  return base::DictValue()
      .Set("action", "upload")
      .Set("name", name)
      .Set("size", static_cast<int>(bytes.size()))
      .Set("data", base::Base64Encode(bytes));
}

bool SaveDownload(const base::FilePath& selected, const std::string& bytes) {
  auto dir = Pin(selected.DirName());
  if (!dir.is_valid() || bytes.empty() || bytes.size() > kMaxFileBytes) {
    return false;
  }
  // Publish only a full write, atomically and without replacing any entry.
  base::File file(
      openat(dir.get(), ".", O_TMPFILE | O_WRONLY | O_CLOEXEC, 0600));
  if (!file.IsValid() ||
      !file.WriteAtCurrentPosAndCheck(base::as_byte_span(bytes)) ||
      !file.Flush()) {
    return false;
  }
  return linkat(AT_FDCWD, Descriptor(file.GetPlatformFile()).c_str(), dir.get(),
                selected.BaseName().value().c_str(), AT_SYMLINK_FOLLOW) == 0;
}
}  // namespace gallium
