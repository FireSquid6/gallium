// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_SSH_COMMAND_H_
#define GALLIUM_CLIENT_SSH_COMMAND_H_

#include <string>
#include <string_view>
#include <vector>

namespace gallium {

// An empty argv rejects the destination before starting a process.
std::vector<std::string> SshCommand(std::string_view destination);
struct SshFailure {
  std::u16string_view message;
  bool retry = false;
};

SshFailure ClassifySshExit(int exit_code, std::string_view diagnostics);

}  // namespace gallium

#endif  // GALLIUM_CLIENT_SSH_COMMAND_H_
