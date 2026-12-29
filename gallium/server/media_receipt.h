// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_MEDIA_RECEIPT_H_
#define GALLIUM_SERVER_MEDIA_RECEIPT_H_

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/synchronization/atomic_flag.h"

namespace gallium {
// One original request in a document ledger. Workers only see the veto.
class MediaReceipt {
 public:
  using Pin = std::shared_ptr<const base::AtomicFlag>;

  static bool StandaloneCurrent(const Pin& queued, const Pin& published) {
    return queued && queued == published && !queued->IsSet();
  }

  explicit MediaReceipt(bool audio);
  ~MediaReceipt();
  MediaReceipt(const MediaReceipt&) = delete;
  MediaReceipt& operator=(const MediaReceipt&) = delete;

  void Revoke() {
    revoked_->Set();
    if (notify_) {
      std::move(notify_).Run();
    }
  }
  void Complete(int bytes) {
    if (bytes <= 0 || bytes_) {
      Revoke();
    } else {
      bytes_ = bytes;
    }
  }
  Pin Approve(int player, int layer, base::OnceClosure notify) {
    if (!bytes_ || revoked_->IsSet() || player < 0 || layer < 0 ||
        audio_ != (layer == 0)) {
      return nullptr;
    }
    // Layered PCM is lookup-only. Standalone audio binds on first approval.
    if (player_ < 0 && (audio_ || notify)) {
      player_ = player;
      layer_ = layer;
      notify_ = std::move(notify);
    }
    return player == player_ && layer == layer_ ? revoked_ : nullptr;
  }

 private:
  const bool audio_;
  int bytes_ = 0;
  int player_ = -1;
  int layer_ = 0;
  base::OnceClosure notify_;
  const std::shared_ptr<base::AtomicFlag> revoked_ =
      std::make_shared<base::AtomicFlag>();
};
}  // namespace gallium
#endif  // GALLIUM_SERVER_MEDIA_RECEIPT_H_
