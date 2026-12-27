// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_EXTENSION_POLICY_H_
#define GALLIUM_SERVER_EXTENSION_POLICY_H_

#include "base/files/file_path.h"
#include "extensions/browser/management_policy.h"

namespace extensions {
class PermissionSet;
}

namespace gallium {

inline constexpr char kDevelopmentMatch[] =
    "http://gallium-extension.localhost/*";

inline constexpr char kExtensionPreferences[] = "GalliumExtensionPreferences";

bool HasOnlyDevelopmentPermissions(
    const extensions::PermissionSet& permissions);

// Blocking preflight. The operator must keep the tree immutable until unload;
// Chromium reopens unpacked files by name after the policy check.
bool VerifyDevelopmentSnapshot(const base::FilePath& path);

// Only pass a preflighted path. A Chromium path ID is not a signature.
class DevelopmentExtensionPolicy final
    : public extensions::ManagementPolicy::Provider {
 public:
  explicit DevelopmentExtensionPolicy(base::FilePath approved_path);
  ~DevelopmentExtensionPolicy() override;

  std::string GetDebugPolicyProviderName() const override;
  bool UserMayLoad(const extensions::Extension* extension,
                   std::u16string* error) const override;

 private:
  const base::FilePath approved_path_;
};

}  // namespace gallium

#endif  // GALLIUM_SERVER_EXTENSION_POLICY_H_
