// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_IMAGE_GRANTS_H_
#define GALLIUM_SERVER_IMAGE_GRANTS_H_

#include "base/functional/function_ref.h"
#include "gallium/server/compose.h"

namespace gallium {

// UI publication, not permission to send. Only the owning Attachment holds
// the current pointer. Claim zero denotes ordinary observer display.
struct ImagePublication {
  using Ptr = std::shared_ptr<const ImagePublication>;
  std::shared_ptr<const Frame> frame;
  int view, claim, commit;
  std::map<std::string, std::shared_ptr<const ImageSources>> sources = {};

  static Ptr Publish(std::shared_ptr<const Frame> frame,
                     int view,
                     int claim,
                     int commit,
                     Ptr prior);
};

// One socket worker. A candidate is installed only by a successful handoff.
struct ImageGrants {
  using Current = base::FunctionRef<bool(const ImagePublication::Ptr&)>;
  using Write = base::FunctionRef<bool(std::string_view)>;
  enum class Result { kSent, kCancelled, kFailed };

  ImagePublication::Ptr sent;
  int generation = 0;
  std::map<std::string, size_t> offsets;

  bool CanContinue(const ImagePublication& next) const;
  Result Introduce(ImagePublication::Ptr next,
                   bool baseline,
                   std::string_view json,
                   Current current,
                   Write write);
  Result SendImages(Current current, Write write);
};

}  // namespace gallium
#endif  // GALLIUM_SERVER_IMAGE_GRANTS_H_
