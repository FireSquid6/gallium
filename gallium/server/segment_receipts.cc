// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/segment_receipts.h"

namespace gallium {
SegmentReceipts::SegmentReceipts() = default;
SegmentReceipts::~SegmentReceipts() = default;

bool SegmentReceipts::Start(int request) {
  return entries_.size() < 64 && entries_.try_emplace(request).second;
}

bool SegmentReceipts::InvalidateDuplicate(int request) {
  auto found = entries_.find(request);
  if (found == entries_.end()) {
    return false;
  }
  found->second.bytes = -1;
  return true;
}

void SegmentReceipts::Complete(int request, int bytes, base::TimeTicks now) {
  auto& entry = entries_.at(request);
  if (!entry.bytes) {
    entry.bytes = bytes;
    entry.expires = now + base::Minutes(1);
  }
}

bool SegmentReceipts::Observe(const base::UnguessableToken& attachment,
                              int index,
                              int request,
                              int bytes,
                              base::TimeTicks now) {
  auto found = entries_.find(request);
  if (attachment.is_empty() || index < 1 || index > 3 || bytes <= 0 ||
      found == entries_.end() || found->second.bytes != bytes ||
      now >= found->second.expires || !found->second.attachment.is_empty()) {
    return false;
  }
  int previous = 0;
  for (const auto& [id, entry] : entries_) {
    if (entry.attachment != attachment) {
      continue;
    }
    if (entry.bytes <= 0 || now >= entry.expires) {
      return false;
    }
    ++previous;
  }
  if (previous + 1 != index) {
    return false;
  }
  found->second.attachment = attachment;
  return true;
}
}  // namespace gallium
