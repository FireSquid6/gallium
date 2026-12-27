// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/extension_policy.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <utility>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/crx_file/id_util.h"
#include "crypto/hash.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "extensions/common/permissions/permission_set.h"
#include "extensions/common/permissions/permissions_data.h"

namespace gallium {
namespace {

bool PrivateProfile(const base::FilePath& profile) {
  struct stat info;
  if (lstat(profile.value().c_str(), &info) || !S_ISDIR(info.st_mode) ||
      info.st_uid != getuid() || (info.st_mode & 0077)) {
    return false;
  }
  const auto prefs = profile.Append(kExtensionPreferences);
  if (lstat(prefs.value().c_str(), &info)) {
    return errno == ENOENT;
  }
  // JsonPrefStore may move corrupt files aside. Do not let the next launch
  // mistake an unreadable disable decision for a new profile.
  std::string bytes;
  return S_ISREG(info.st_mode) && info.st_uid == getuid() &&
         info.st_nlink == 1 && !(info.st_mode & 0077) &&
         base::ReadFileToStringWithMaxSize(prefs, &bytes, 1024 * 1024) &&
         base::JSONReader::ReadDict(bytes, base::JSON_PARSE_RFC).has_value();
}

bool MatchesPinnedFile(const base::FilePath& path, std::string_view digest) {
  struct stat info;
  std::string bytes;
  return lstat(path.value().c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
         info.st_uid == getuid() && info.st_nlink == 1 &&
         (info.st_mode & 07777) == 0400 &&
         base::ReadFileToStringWithMaxSize(path, &bytes, 4096) &&
         base::HexEncodeLower(crypto::hash::Sha256(bytes)) == digest;
}

bool HasScopedDevelopmentManifest(const extensions::Extension& extension) {
  if (extension.location() != extensions::mojom::ManifestLocation::kUnpacked ||
      extension.manifest_version() != 3 ||
      (extension.creation_flags() & extensions::Extension::ALLOW_FILE_ACCESS) ||
      !extension.install_warnings().empty()) {
    return false;
  }

  // Use the original keys, not the subset Chromium recognizes on this build.
  const auto& manifest = *extension.manifest()->value();
  const auto* scripts = manifest.FindList("content_scripts");
  if (manifest.size() != 4 || !manifest.FindString("name") ||
      !manifest.FindString("version") || !scripts || scripts->size() != 1) {
    return false;
  }
  const auto* script = scripts->front().GetIfDict();
  if (!script ||
      *script !=
          base::DictValue()
              .Set("matches", base::ListValue().Append(kDevelopmentMatch))
              .Set("js", base::ListValue().Append("marker.js"))
              .Set("run_at", "document_end")) {
    return false;
  }

  return HasOnlyDevelopmentPermissions(
      extension.permissions_data()->active_permissions());
}

}  // namespace

bool HasOnlyDevelopmentPermissions(
    const extensions::PermissionSet& permissions) {
  const auto& hosts = permissions.scriptable_hosts();
  return permissions.apis().empty() &&
         permissions.manifest_permissions().empty() &&
         permissions.explicit_hosts().is_empty() && hosts.size() == 1 &&
         hosts.begin()->GetAsString() == kDevelopmentMatch;
}

bool VerifyDevelopmentSnapshot(const base::FilePath& path) {
  struct stat info;
  if (!path.IsAbsolute() || base::MakeAbsoluteFilePath(path) != path ||
      !PrivateProfile(path.DirName()) || lstat(path.value().c_str(), &info) ||
      !S_ISDIR(info.st_mode) || info.st_uid != getuid() ||
      (info.st_mode & 07777) != 0500) {
    return false;
  }
  using Files = base::FileEnumerator;
  Files entries(
      path, false, Files::FILES | Files::DIRECTORIES | Files::SHOW_SYM_LINKS,
      {}, Files::FolderSearchPolicy::ALL, Files::ErrorPolicy::STOP_ENUMERATION);
  return !entries.Next().empty() && !entries.Next().empty() &&
         entries.Next().empty() && entries.GetError() == base::File::FILE_OK &&
         MatchesPinnedFile(path.Append("manifest.json"),
                           "edf3495c174b044a08abb79cc2de33db439f6d6b1b01dca382a"
                           "5ee46acfeff0e") &&
         MatchesPinnedFile(path.Append("marker.js"),
                           "e9aa6d2cffa66e41f71913082f64e269a13c95261eefa5da536"
                           "f5e5e5f2a92c7");
}

DevelopmentExtensionPolicy::DevelopmentExtensionPolicy(
    base::FilePath approved_path)
    : approved_path_(std::move(approved_path)) {}

DevelopmentExtensionPolicy::~DevelopmentExtensionPolicy() = default;

std::string DevelopmentExtensionPolicy::GetDebugPolicyProviderName() const {
  return "Gallium scoped development extension";
}

bool DevelopmentExtensionPolicy::UserMayLoad(
    const extensions::Extension* extension,
    std::u16string* error) const {
  if (extension && approved_path_.IsAbsolute() &&
      extension->path() == approved_path_ &&
      extension->id() == crx_file::id_util::GenerateIdForPath(approved_path_) &&
      HasScopedDevelopmentManifest(*extension)) {
    return true;
  }
  if (error) {
    *error = u"Not the approved Gallium development extension or scope.";
  }
  return false;
}

}  // namespace gallium
