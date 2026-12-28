// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_COMMAND_TURN_H_
#define GALLIUM_SERVER_COMMAND_TURN_H_

#include <sys/socket.h>

#include <array>

#include "base/containers/span.h"
#include "base/containers/span_reader.h"
#include "base/functional/function_ref.h"

namespace gallium {

// After POLLIN, give queued input a bounded head start on the next large
// paint. Only this worker reads the socket. Peek at complete u32-prefixed
// commands so an extra read never waits for the remainder of a frame.
inline bool ReadCommandTurn(int socket, base::FunctionRef<bool()> read_one) {
  if (!read_one()) {
    return false;
  }
  constexpr int kMaxCommandsPerTurn = 8;
  std::array<uint8_t, 4096> buffer;
  const auto count =
      recv(socket, buffer.data(), buffer.size(), MSG_PEEK | MSG_DONTWAIT);
  if (count <= 0) {
    return true;
  }
  base::SpanReader queued(base::span(buffer).first(static_cast<size_t>(count)));
  for (int i = 1; i < kMaxCommandsPerTurn; ++i) {
    const auto size = queued.ReadU32BigEndian();
    if (!size || !queued.Skip(*size)) {
      break;
    }
    if (!read_one()) {
      return false;
    }
  }
  return true;
}

}  // namespace gallium
#endif  // GALLIUM_SERVER_COMMAND_TURN_H_
