// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/segment_receipts.h"
#include "media/base/segment_input.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {
TEST(SegmentIngress, ExactSnapshotOrPermanentPoison) {
  media::SegmentInput input{base::UnguessableToken::Create(),
                            base::UnguessableToken::Create(), 7,
                            base::HeapArray<uint8_t>::WithSize(2)};
  auto bytes = input.snapshot.as_span();
  media::SegmentHistory valid;
  for (int index = 1; index <= 3; ++index) {
    ++input.request;
    ASSERT_TRUE(valid.Record(&input, bytes));
    EXPECT_EQ(index, valid.count());
  }
  ++input.request;
  EXPECT_FALSE(valid.Record(&input, bytes));
  media::SegmentHistory replay;
  ASSERT_TRUE(replay.Record(&input, bytes));
  EXPECT_FALSE(replay.Record(&input, bytes));
  ++input.request;
  EXPECT_FALSE(replay.Record(&input, bytes));
  media::SegmentHistory missing;
  EXPECT_FALSE(missing.Record(nullptr, bytes));
  EXPECT_FALSE(missing.Record(&input, bytes));
  media::SegmentHistory copy;
  auto other = base::HeapArray<uint8_t>::CopiedFrom(bytes);
  EXPECT_FALSE(copy.Record(&input, other.as_span()));
  EXPECT_FALSE(copy.Record(&input, bytes));
  media::SegmentHistory partial;
  EXPECT_FALSE(partial.Record(&input, bytes.first(1u)));
  media::SegmentHistory stale;
  ASSERT_TRUE(stale.Record(&input, bytes));
  ++input.request;
  input.document = base::UnguessableToken::Create();
  EXPECT_FALSE(stale.Record(&input, bytes));
}

TEST(SegmentIngress, AtomicDocumentPinAndWorkerRevocation) {
  const auto first = base::UnguessableToken::Create();
  const auto second = base::UnguessableToken::Create();
  const auto now = base::TimeTicks();
  std::shared_ptr<const SegmentReceipts::Pin> held;
  {
    SegmentReceipts receipts;
    for (int ordinal = 1; ordinal <= 3; ++ordinal) {
      // Request IDs are not append ordinals.
      const int request = 10 - ordinal;
      ASSERT_TRUE(receipts.Start(request));
      receipts.Complete(request, 12, now + base::Seconds(ordinal));
      ASSERT_TRUE(receipts.Observe(first, ordinal, request, 12,
                                   now + base::Seconds(4)));
      ASSERT_TRUE(receipts.Start(ordinal));
      receipts.Complete(ordinal, 12, now);
      ASSERT_TRUE(receipts.Observe(second, ordinal, ordinal, 12, now));
      if (ordinal < 3) {
        EXPECT_FALSE(receipts.Bind(first, 0, 1, now + base::Seconds(4)));
      }
    }
    auto at = now + base::Seconds(4);
    auto pin = receipts.Bind(first, 1, 2, at);
    ASSERT_TRUE(pin);
    EXPECT_EQ(pin, receipts.Bind(first, 1, 2, at));
    EXPECT_FALSE(receipts.Bind(first, 1, 3, at));
    EXPECT_FALSE(receipts.Bind(first, 2, 2, at));
    EXPECT_FALSE(receipts.Bind(second, 1, 3, at));
    EXPECT_FALSE(receipts.Bind(second, 2, 2, at));
    EXPECT_EQ(pin->expires(), now + base::Seconds(61));
    EXPECT_TRUE(pin->Current(now + base::Seconds(60)));
    EXPECT_FALSE(pin->Current(now + base::Seconds(61)));
    ASSERT_TRUE(receipts.InvalidateDuplicate(8));
    EXPECT_FALSE(pin->Current(at));
    EXPECT_FALSE(receipts.Bind(first, 1, 2, at));
    held = receipts.Bind(second, 2, 3, at);
    ASSERT_TRUE(held);
    EXPECT_TRUE(held->Current(at));
  }
  EXPECT_FALSE(held->Current(now + base::Seconds(4)));
}

TEST(SegmentIngress, RevokedBatchCannotBeBoundByLateSnapshot) {
  SegmentReceipts receipts;
  const auto token = base::UnguessableToken::Create();
  const auto now = base::TimeTicks();
  for (int ordinal = 1; ordinal <= 3; ++ordinal) {
    ASSERT_TRUE(receipts.Start(ordinal));
    receipts.Complete(ordinal, 12, now);
    ASSERT_TRUE(receipts.Observe(token, ordinal, ordinal, 12, now));
  }
  auto pin = receipts.Bind(token, 0, 1, now);
  ASSERT_TRUE(pin);
  pin->Revoke();
  EXPECT_FALSE(receipts.Bind(token, 0, 1, now));
}

TEST(SegmentIngress, DistinctTerminalReceiptsOnly) {
  const auto token = base::UnguessableToken::Create();
  const auto now = base::TimeTicks();
  SegmentReceipts receipts;
  for (int request = 1; request <= 3; ++request) {
    ASSERT_TRUE(receipts.Start(request));
    EXPECT_FALSE(receipts.Observe(token, request, request, 12, now));
    receipts.Complete(request, 12, now);
    EXPECT_FALSE(receipts.Observe(token, request, request, 11, now));
    EXPECT_FALSE(receipts.Observe(token, request + 1, request, 12, now));
    ASSERT_TRUE(receipts.Observe(token, request, request, 12, now));
    EXPECT_FALSE(receipts.Observe(base::UnguessableToken::Create(), 1, request,
                                  12, now));
  }
  SegmentReceipts stale;
  ASSERT_TRUE(stale.Start(1));
  stale.Complete(1, 12, now);
  ASSERT_TRUE(stale.Observe(token, 1, 1, 12, now));
  const auto later = now + base::Minutes(1);
  ASSERT_TRUE(stale.Start(2));
  stale.Complete(2, 12, later);
  EXPECT_FALSE(stale.Observe(token, 2, 2, 12, later));
  ASSERT_TRUE(stale.InvalidateDuplicate(2));
  stale.Complete(2, 12, later);
  EXPECT_FALSE(
      stale.Observe(base::UnguessableToken::Create(), 1, 2, 12, later));
}
}  // namespace
}  // namespace gallium
