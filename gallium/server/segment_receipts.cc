// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/segment_receipts.h"

#include <algorithm>
#include <array>

namespace gallium {
SegmentReceipts::Pin::Pin() = default;
SegmentReceipts::Pin::~Pin() = default;
SegmentReceipts::SegmentReceipts() = default;
SegmentReceipts::~SegmentReceipts() {
  for (auto& [request, entry] : entries_) {
    if (entry.pin) {
      entry.pin->Revoke();
    }
  }
}

bool SegmentReceipts::Start(int request) {
  return request >= 0 && entries_.size() < 64 &&
         entries_.try_emplace(request).second;
}

bool SegmentReceipts::InvalidateDuplicate(int request) {
  auto found = entries_.find(request);
  if (found == entries_.end()) {
    return false;
  }
  found->second.bytes = -1;
  if (found->second.pin) {
    found->second.pin->Revoke();
  }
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
  found->second.ordinal = index;
  return true;
}

std::shared_ptr<SegmentReceipts::Pin> SegmentReceipts::Bind(
    const base::UnguessableToken& attachment,
    int player,
    int layer,
    base::TimeTicks now,
    base::OnceClosure revoked) {
  if (attachment.is_empty() || player < 0 || layer <= 0) {
    return nullptr;
  }
  std::array<Entry*, 3> batch{};
  auto expires = base::TimeTicks::Max();
  for (auto& [request, entry] : entries_) {
    if (entry.attachment != attachment) {
      // Neither end of a retired binding is reusable in this document.
      if (entry.pin &&
          (entry.pin->player_ == player || entry.pin->layer_ == layer)) {
        return nullptr;
      }
      continue;
    }
    if (entry.bytes <= 0 || now >= entry.expires) {
      return nullptr;
    }
    batch.at(entry.ordinal - 1) = &entry;
    expires = std::min(expires, entry.expires);
  }
  if (std::ranges::contains(batch, nullptr)) {
    return nullptr;
  }
  if (auto pin = batch.front()->pin) {
    return pin->player_ == player && pin->layer_ == layer && pin->Current(now)
               ? pin
               : nullptr;
  }
  auto pin = std::make_shared<Pin>();
  pin->player_ = player;
  pin->layer_ = layer;
  pin->expires_ = expires;
  pin->revoked_cb_ = std::move(revoked);
  for (auto* entry : batch) {
    entry->pin = pin;
  }
  return pin;
}

void SegmentReceipts::Pin::Revoke() {
  revoked_ = true;
  if (revoked_cb_) {
    std::move(revoked_cb_).Run();
  }
}
}  // namespace gallium
