// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_SEGMENT_RECEIPTS_H_
#define GALLIUM_SERVER_SEGMENT_RECEIPTS_H_

#include <atomic>
#include <map>
#include <memory>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"

namespace gallium {
// Per document, UI only. An append is a historical observation, not a grant.
class SegmentReceipts {
 public:
  // The worker may only recheck a UI-issued pin, never extend it.
  class Pin {
   public:
    Pin();
    ~Pin();
    bool Current(base::TimeTicks now) const {
      return now < expires_ && !revoked_;
    }
    base::TimeTicks expires() const { return expires_; }
    void Revoke();

   private:
    friend class SegmentReceipts;
    int player_ = -1;
    int layer_ = 0;
    base::TimeTicks expires_;
    std::atomic<bool> revoked_{false};
    base::OnceClosure revoked_cb_;
  };

  SegmentReceipts();
  ~SegmentReceipts();
  SegmentReceipts(const SegmentReceipts&) = delete;
  SegmentReceipts& operator=(const SegmentReceipts&) = delete;
  bool Start(int request);
  bool InvalidateDuplicate(int request);
  void Complete(int request, int bytes, base::TimeTicks now);
  bool Observe(const base::UnguessableToken& attachment,
               int index,
               int request,
               int bytes,
               base::TimeTicks now);
  std::shared_ptr<Pin> Bind(const base::UnguessableToken& attachment,
                            int player,
                            int layer,
                            base::TimeTicks now,
                            base::OnceClosure revoked = {});

 private:
  struct Entry {
    int bytes = 0;
    base::TimeTicks expires;
    base::UnguessableToken attachment;
    int ordinal = 0;
    std::shared_ptr<Pin> pin;
  };
  std::map<int, Entry> entries_;
};
}  // namespace gallium
#endif  // GALLIUM_SERVER_SEGMENT_RECEIPTS_H_
