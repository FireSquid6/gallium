// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_LOCAL_FILE_H_
#define GALLIUM_CLIENT_LOCAL_FILE_H_

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/values.h"

namespace gallium {
std::optional<base::DictValue> ReadUpload(const base::FilePath& selected);
bool SaveDownload(const base::FilePath& selected, const std::string& bytes);
}  // namespace gallium
#endif  // GALLIUM_CLIENT_LOCAL_FILE_H_
