// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/ssh_command.h"

namespace gallium {

std::vector<std::string> SshCommand(std::string_view destination) {
  // OpenSSH may expand %h, %n and %r in shell commands from trusted config.
  constexpr std::string_view kSafe =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";
  const size_t at = destination.find('@');
  if (at != std::string_view::npos) {
    const auto user = destination.substr(0, at);
    if (user.empty() || user.starts_with('-') ||
        user.find_first_not_of(kSafe) != std::string_view::npos) {
      return {};
    }
  }
  const auto host =
      destination.substr(at == std::string_view::npos ? 0 : at + 1);
  if (host.empty() || host.starts_with('-') ||
      host.find_first_not_of(std::string(kSafe) + ":") !=
          std::string_view::npos) {
    return {};
  }
  return {"ssh",
          "-T",
          "-oBatchMode=yes",
          "-oStrictHostKeyChecking=yes",
          "-oVerifyHostKeyDNS=no",
          "-oPermitLocalCommand=no",
          "-oStdinNull=no",
          "-oClearAllForwardings=yes",
          "-oControlPath=none",
          "-oForwardAgent=no",
          "-oForwardX11=no",
          "-oForkAfterAuthentication=no",
          "-oEscapeChar=none",
          "-oConnectTimeout=15",
          "-oServerAliveInterval=5",
          "-oServerAliveCountMax=3",
          "--",
          std::string(destination),
          "~/gallium/gallium_bridge"};
}

SshFailure ClassifySshExit(int exit_code, std::string_view diagnostics) {
  switch (exit_code) {
    case 42:
      return {
          u"Gallium is not running. On the destination, run:\n"
          u"systemctl --user start gallium.service"};
    case 1:
      return {u"Gallium bridge failed. Check the remote service and socket."};
    case 126:
    case 127:
      return {u"Cannot run ~/gallium/gallium_bridge. Check the installation."};
    case 255:
      break;
    default:
      return {u"SSH connection to the Gallium bridge closed."};
  }
  // Never show raw SSH diagnostics: they may include private paths or config.
  if (diagnostics.contains("Host key verification failed") ||
      diagnostics.contains("REMOTE HOST IDENTIFICATION HAS CHANGED") ||
      diagnostics.contains("REVOKED HOST KEY")) {
    return {
        u"SSH host key not trusted or changed. Verify it before connecting."};
  }
  if (diagnostics.contains("Permission denied") ||
      diagnostics.contains("Authentication failed") ||
      diagnostics.contains("authentication failures") ||
      diagnostics.contains("sign_and_send_pubkey")) {
    return {u"SSH authentication failed. Check your account and SSH agent."};
  }
  if (diagnostics.contains("configuration option") ||
      diagnostics.contains("Bad owner or permissions") ||
      diagnostics.contains("Could not resolve hostname") ||
      diagnostics.contains("Bad port") || diagnostics.contains("ssh_config")) {
    return {u"SSH configuration error. Check the destination and SSH config."};
  }
  for (auto reason :
       {"Connection timed out", "Connection refused", "Connection reset",
        "Connection closed by", "Network is unreachable", "No route to host",
        "Broken pipe", "Timeout, server"}) {
    if (diagnostics.contains(reason)) {
      return {u"SSH link unavailable.", true};
    }
  }
  return {u"SSH failed. Check the destination and SSH setup."};
}

}  // namespace gallium
