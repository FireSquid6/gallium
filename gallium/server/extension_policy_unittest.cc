// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/extension_policy.h"

#include "base/base_paths.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/test/test_future.h"
#include "chrome/common/extensions/chrome_extensions_client.h"
#include "extensions/common/extension.h"
#include "extensions/common/extensions_client.h"
#include "extensions/common/file_util.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_handlers/content_scripts_handler.h"
#include "extensions/common/permissions/permissions_data.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"
#include "url/url_util.h"

namespace gallium {
namespace {

using Access = extensions::PermissionsData::PageAccess;

scoped_refptr<extensions::Extension> Load(const base::FilePath& path,
                                          int flags = 0) {
  std::u16string error;
  return extensions::file_util::LoadExtension(
      path, extensions::mojom::ManifestLocation::kUnpacked,
      extensions::Extension::REQUIRE_MODERN_MANIFEST_VERSION | flags, &error);
}

class ExtensionPolicy : public testing::Test {
 protected:
  void SetUp() override {
    url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);
    const auto gen = base::PathService::CheckedGet(base::DIR_EXE).Append("gen");
    ui::ResourceBundle::InitSharedInstanceWithPakPath(
        gen.Append("extensions/strings/extensions_strings_en-US.pak"));
    auto& resources = ui::ResourceBundle::GetSharedInstance();
    resources.AddDataPackFromPath(
        gen.Append("extensions/extensions_resources.pak"),
        ui::kScaleFactorNone);
    resources.AddDataPackFromPath(gen.Append("chrome/common_resources.pak"),
                                  ui::kScaleFactorNone);
    extensions::ExtensionsClient::Set(&client_);
  }

  void TearDown() override {
    extensions::ExtensionsClient::Set(nullptr);
    ui::ResourceBundle::CleanupSharedInstance();
  }

 private:
  url::ScopedSchemeRegistryForTests schemes_;
  extensions::ChromeExtensionsClient client_;
};

TEST(DevelopmentSnapshot, RejectsWritableRedirectedOrChangedFiles) {
  const auto fixture =
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
          .Append("gallium/fixtures/extension");
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  const auto path = temp.GetPath().Append("snapshot");
  ASSERT_TRUE(base::CreateDirectory(path));
  for (const char* name : {"manifest.json", "marker.js"}) {
    ASSERT_TRUE(base::CopyFile(fixture.Append(name), path.Append(name)));
    ASSERT_TRUE(base::SetPosixFilePermissions(path.Append(name), 0400));
  }
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0500));
  EXPECT_TRUE(VerifyDevelopmentSnapshot(path));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path.Append("..").Append("snapshot")));
  const auto prefs = temp.GetPath().Append(kExtensionPreferences);
  ASSERT_TRUE(base::CreateSymbolicLink(path.Append("marker.js"), prefs));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::DeleteFile(prefs));
  ASSERT_TRUE(base::WriteFile(prefs, "{"));
  ASSERT_TRUE(base::SetPosixFilePermissions(prefs, 0600));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::WriteFile(prefs, "{}"));
  EXPECT_TRUE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::SetPosixFilePermissions(temp.GetPath(), 0755));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::SetPosixFilePermissions(temp.GetPath(), 0700));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0700));
  ASSERT_TRUE(base::WriteFile(path.Append("extra"), ""));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0500));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0700));
  ASSERT_TRUE(base::DeleteFile(path.Append("extra")));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0500));
  ASSERT_TRUE(VerifyDevelopmentSnapshot(path));
  auto alias = temp.GetPath().Append("alias");
  EXPECT_TRUE(base::CreateSymbolicLink(path, alias));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(alias));
  const auto script = path.Append("marker.js");
  EXPECT_TRUE(base::SetPosixFilePermissions(script, 0600));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  EXPECT_TRUE(base::WriteFile(script, "changed"));
  EXPECT_TRUE(base::SetPosixFilePermissions(script, 0400));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0700));
  ASSERT_TRUE(base::DeleteFile(script));
  ASSERT_TRUE(base::CreateSymbolicLink(fixture.Append("marker.js"), script));
  ASSERT_TRUE(base::SetPosixFilePermissions(path, 0500));
  EXPECT_FALSE(VerifyDevelopmentSnapshot(path));
  EXPECT_TRUE(base::SetPosixFilePermissions(path, 0700));
}

TEST_F(ExtensionPolicy, ScopedUnpackedManifest) {
  const auto fixture =
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
          .Append("gallium/fixtures/extension");
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  const auto& path = temp.GetPath();
  ASSERT_TRUE(
      base::CopyFile(fixture.Append("marker.js"), path.Append("marker.js")));
  ASSERT_TRUE(base::CopyFile(fixture.Append("manifest.json"),
                             path.Append("manifest.json")));

  DevelopmentExtensionPolicy provider(path);
  extensions::ManagementPolicy policy;
  policy.RegisterProvider(&provider);
  auto extension = Load(path);
  ASSERT_TRUE(extension);

  base::test::TestFuture<extensions::ManagementPolicy::Decision> decision;
  policy.UserMayInstall(extension, decision.GetCallback());
  ASSERT_TRUE(decision.Take().allowed);
  EXPECT_TRUE(policy.UserMayLoad(extension.get()));
  EXPECT_FALSE(policy.MustRemainEnabled(extension.get(), nullptr));

  DevelopmentExtensionPolicy unapproved(base::FilePath{});
  EXPECT_FALSE(unapproved.UserMayLoad(extension.get(), nullptr));
  auto other_path = Load(fixture);
  ASSERT_TRUE(other_path);
  EXPECT_FALSE(policy.UserMayLoad(other_path.get()));
  auto file_access = Load(path, extensions::Extension::ALLOW_FILE_ACCESS);
  ASSERT_TRUE(file_access);
  EXPECT_FALSE(policy.UserMayLoad(file_access.get()));

  const auto& scripts =
      extensions::ContentScriptsInfo::GetContentScripts(extension.get());
  ASSERT_EQ(1u, scripts.size());
  EXPECT_EQ(extensions::mojom::ExecutionWorld::kIsolated,
            scripts.front()->execution_world());
  EXPECT_FALSE(scripts.front()->match_all_frames());

  const auto* permissions = extension->permissions_data();
  const GURL allowed("http://gallium-extension.localhost:8000/page");
  EXPECT_EQ(Access::kAllowed,
            permissions->GetContentScriptAccess(allowed, -1, nullptr));
  EXPECT_EQ(Access::kDenied, permissions->GetPageAccess(allowed, -1, nullptr));
  for (const char* url : {"http://localhost:8000/page", "http://127.0.0.1/",
                          "https://gallium-extension.localhost/",
                          "http://sub.gallium-extension.localhost/",
                          "file:///tmp/page", "chrome://settings/"}) {
    EXPECT_EQ(Access::kDenied,
              permissions->GetContentScriptAccess(GURL(url), -1, nullptr))
        << url;
  }

  for (const char* key : {"permissions", "host_permissions", "unknown",
                          "matches", "world", "all_frames"}) {
    SCOPED_TRACE(key);
    auto manifest = extension->manifest()->value()->Clone();
    auto& script = manifest.FindList("content_scripts")->front().GetDict();
    const std::string_view field(key);
    if (field == "matches") {
      script.Set(key, base::ListValue().Append("<all_urls>"));
    } else if (field == "world") {
      script.Set(key, "MAIN");
    } else if (field == "all_frames") {
      script.Set(key, true);
    } else {
      manifest.Set(key, base::ListValue().Append(
                            field == "permissions" ? "tabs" : "<all_urls>"));
    }

    ASSERT_TRUE(base::WriteFile(path.Append("manifest.json"),
                                *base::WriteJson(manifest)));
    auto changed = Load(path);
    ASSERT_TRUE(changed);
    ASSERT_EQ(extension->id(), changed->id());

    policy.UserMayInstall(changed, decision.GetCallback());
    EXPECT_FALSE(decision.Take().allowed);
    extensions::disable_reason::DisableReason reason{};
    EXPECT_TRUE(policy.MustRemainDisabled(changed.get(), &reason));
    EXPECT_EQ(extensions::disable_reason::DISABLE_BLOCKED_BY_POLICY, reason);
  }
}

}  // namespace
}  // namespace gallium
