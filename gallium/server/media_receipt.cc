// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/media_receipt.h"

namespace gallium {
MediaReceipt::MediaReceipt(bool audio) : audio_(audio) {}
MediaReceipt::~MediaReceipt() {
  Revoke();
}
}  // namespace gallium
