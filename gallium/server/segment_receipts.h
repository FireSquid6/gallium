// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_SEGMENT_RECEIPTS_H_
#define GALLIUM_SERVER_SEGMENT_RECEIPTS_H_

#include <map>

#include "base/time/time.h"
#include "base/unguessable_token.h"

namespace gallium {
// Per document, UI only. An append is a historical observation, not a grant.
class SegmentReceipts {
 public:
  SegmentReceipts();
  ~SegmentReceipts();
  bool Start(int request);
  bool InvalidateDuplicate(int request);
  void Complete(int request, int bytes, base::TimeTicks now);
  bool Observe(const base::UnguessableToken& attachment,
               int index,
               int request,
               int bytes,
               base::TimeTicks now);

 private:
  struct Entry {
    int bytes = 0;
    base::TimeTicks expires;
    base::UnguessableToken attachment;
  };
  std::map<int, Entry> entries_;
};
}  // namespace gallium
#endif  // GALLIUM_SERVER_SEGMENT_RECEIPTS_H_
