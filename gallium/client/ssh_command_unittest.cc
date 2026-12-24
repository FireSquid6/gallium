// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/ssh_command.h"

#include <algorithm>

#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

TEST(SshCommandTest, UsesSystemSshWithFixedCommandAndStrictVerification) {
  for (const char* destination : {"dev-box", "me@box.example", "user@::1"}) {
    const auto args = SshCommand(destination);
    ASSERT_GE(args.size(), 5u);
    EXPECT_EQ(args.front(), "ssh");
    for (const char* option :
         {"-T", "-oBatchMode=yes", "-oStrictHostKeyChecking=yes",
          "-oVerifyHostKeyDNS=no", "-oClearAllForwardings=yes",
          "-oControlPath=none", "-oServerAliveInterval=5",
          "-oServerAliveCountMax=3"}) {
      EXPECT_NE(std::ranges::find(args, option), args.end());
    }
    const auto separator = std::ranges::find(args, "--");
    const std::vector<std::string> expected = {"--", destination,
                                               "~/gallium/gallium_bridge"};
    EXPECT_TRUE(
        std::equal(separator, args.end(), expected.begin(), expected.end()));
  }
}

TEST(SshCommandTest, RejectsOptionsAndShellSyntax) {
  for (const char* input : {"", "-V", "-oProxyCommand=id", "me@-V", "@host",
                            "me@", "a@b@c", "host command", "host\n", "a;id",
                            "$(id)@box", "x`id`", "ssh://host", "host|cat"}) {
    EXPECT_TRUE(SshCommand(input).empty()) << input;
  }
  EXPECT_TRUE(SshCommand(std::string_view("host\0x", 6)).empty());
}

TEST(SshCommandTest, StartInstructionsOnlyForMissingService) {
  constexpr std::u16string_view kStart =
      u"systemctl --user start gallium.service";
  for (int code = 0; code <= 255; ++code) {
    auto failure = ClassifySshExit(code, {});
    EXPECT_EQ(failure.message.contains(kStart), code == 42) << code;
    EXPECT_FALSE(failure.retry) << code;
  }
}

TEST(SshCommandTest, OnlyKnownLinkFailuresRetryOnRedial) {
  for (auto text : {"ssh: connect to host box port 22: Connection refused",
                    "Connection reset by peer", "Network is unreachable",
                    "Connection timed out during banner exchange",
                    "Timeout, server box not responding."}) {
    EXPECT_TRUE(ClassifySshExit(255, text).retry) << text;
    EXPECT_FALSE(ClassifySshExit(42, text).retry);
  }
  auto host = ClassifySshExit(255, "Host key verification failed.");
  auto auth = ClassifySshExit(255, "Permission denied (publickey).");
  auto config = ClassifySshExit(255, "Bad configuration option: private");
  auto unknown = ClassifySshExit(255, "private");
  for (auto failure : {host, auth, config, unknown}) {
    EXPECT_FALSE(failure.retry);
    EXPECT_FALSE(failure.message.contains(u"private"));
  }
  EXPECT_TRUE(host.message.contains(u"host key"));
  EXPECT_TRUE(auth.message.contains(u"authentication"));
  EXPECT_TRUE(config.message.contains(u"configuration"));
  EXPECT_FALSE(
      ClassifySshExit(255, "Permission denied\nConnection closed by peer")
          .retry);
}

}  // namespace
}  // namespace gallium
