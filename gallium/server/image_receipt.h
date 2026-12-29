// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_IMAGE_RECEIPT_H_
#define GALLIUM_SERVER_IMAGE_RECEIPT_H_

#include <memory>

#include "base/synchronization/atomic_flag.h"
#include "gallium/server/export.mojom.h"

namespace gallium {
// Owned by the document factory on UI. Only the revocation flag crosses to IO.
class ImageReceipt {
 public:
  explicit ImageReceipt(int request);
  ~ImageReceipt();
  ImageReceipt(const ImageReceipt&) = delete;
  ImageReceipt& operator=(const ImageReceipt&) = delete;

  void Revoke() { revoked_->Set(); }
  void Complete(int bytes, mojom::ImageInput input) {
    if (bytes_ || bytes <= 0 || input == mojom::ImageInput::kInline) {
      Revoke();
      return;
    }
    bytes_ = bytes;
    input_ = input;
  }

  std::shared_ptr<const base::AtomicFlag> Approve(
      const mojom::DisplayDraw& draw) const {
    if (revoked_->IsSet() || !bytes_ || draw.request != request_ ||
        draw.bytes != bytes_ || draw.input != input_) {
      return nullptr;
    }
    return revoked_;
  }

 private:
  const int request_;
  int bytes_ = 0;
  mojom::ImageInput input_ = mojom::ImageInput::kInline;
  const std::shared_ptr<base::AtomicFlag> revoked_ =
      std::make_shared<base::AtomicFlag>();
};
}  // namespace gallium
#endif  // GALLIUM_SERVER_IMAGE_RECEIPT_H_
