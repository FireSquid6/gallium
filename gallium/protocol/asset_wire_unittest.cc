// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/protocol/asset_wire.h"

#include "base/strings/stringprintf.h"
#include "gallium/protocol/session.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gallium {
namespace {

constexpr char kId[] = "t0123456789abcdef0123456789abcdef";
constexpr char kReceipt[] = "r0123456789abcdef0123456789abcdef";

TEST(AssetWireTest, PendingIsBoundedAndNamesDeliveryNotContent) {
  PendingImage image{1024, 256, kId};
  auto asset = image.Encode();
  ASSERT_TRUE(asset);
  auto parsed = PendingImage::Parse(*asset);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->id, kId);
  EXPECT_EQ(parsed->height, 256);
  asset->Append("path");
  EXPECT_FALSE(PendingImage::Parse(*asset));
  image.height++;
  EXPECT_FALSE(image.Encode());
  image = {1025, 1, kId};
  EXPECT_FALSE(image.Encode());
  image = {1, 1, std::string(64, 'a')};
  EXPECT_FALSE(image.Encode());
}

TEST(AssetWireTest, NeedRejectsDuplicateAndUntrustedFields) {
  const std::string prefix = R"({"op":"need","view":2,"generation":7,"ids":[)";
  const std::string id = std::string("\"") + kId + "\"";
  for (std::string bad :
       {"", "3", "null", "\"https://example.test\"", "\"/etc/file\"",
        "\"t0123456789abcdef0123456789abcdeF\"",
        "\"t0123456789abcdef0123456789abcde\""}) {
    EXPECT_FALSE(ImageNeed::Parse(prefix + bad + "]}"));
  }
  EXPECT_FALSE(ImageNeed::Parse(prefix + id + "," + id + "]}"));
  for (std::string field :
       {"url", "path", "credentials", "headers", "view", "op"}) {
    EXPECT_FALSE(ImageNeed::Parse(prefix + id + "],\"" + field + "\":1}"));
  }
  EXPECT_FALSE(ImageNeed::Parse(prefix + id + R"(],"vi\u0065w":2})"));
  EXPECT_FALSE(ImageNeed::Parse(std::string(kMaxCommandBytes, ' ') + prefix +
                                id + "]}"));
}

TEST(AssetWireTest, RequiresPositiveIntegerLeaseFields) {
  ImageNeed need{2, 7, {kId}};
  auto request = need.Encode();
  ASSERT_TRUE(request);
  for (const char* invalid : {"0", "-1", "7.0", "true", "2147483648"}) {
    auto bad = *request;
    constexpr std::string_view field = "\"generation\":";
    bad.replace(bad.find(field) + field.size(), 1, invalid);
    EXPECT_FALSE(ImageNeed::Parse(bad));
  }
  need.view = 0;
  EXPECT_FALSE(need.Encode());
}

TEST(AssetWireTest, FullBatchesRoundTrip) {
  ImageNeed need{2, 7, {}};
  ImageChunks images{{2, kReceipt}, 7, 8, {}};
  for (unsigned index = 0; index < 128; ++index) {
    need.ids.push_back(base::StringPrintf("t%032x", index));
    images.chunks.Set(need.ids.back(), std::string(512, 'A'));
  }
  auto request = need.Encode();
  ASSERT_TRUE(request);
  auto parsed = ImageNeed::Parse(*request);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->ids, need.ids);
  EXPECT_EQ(parsed->generation, 7);
  auto frame = images.Encode();
  ASSERT_TRUE(frame);
  auto received = ImageChunks::Parse(*frame);
  ASSERT_TRUE(received);
  EXPECT_EQ(received->chunks, images.chunks);
  EXPECT_EQ(received->commit, 8);
  EXPECT_EQ(received->generation, 7);
  EXPECT_EQ(received->credit.receipt, kReceipt);
  request->insert(request->find('[') + 1, std::string("\"") + kId + "\",");
  EXPECT_FALSE(ImageNeed::Parse(*request));
  need.ids.push_back(kId);
  EXPECT_FALSE(need.Encode());
  images.chunks.Set(kId, "AAAA");
  EXPECT_FALSE(images.Encode());
  images.chunks.Remove(kId);
  images.chunks.Set(need.ids.front(), std::string(516, 'A'));
  EXPECT_FALSE(images.Encode());
  frame->insert(frame->find("AAAA"), "AAAA");
  EXPECT_FALSE(ImageChunks::Parse(*frame));
}

TEST(AssetWireTest, StrictChunksAndSeparateReceipt) {
  ImageChunks images{{2, kReceipt}, 7, 7, {}};
  EXPECT_FALSE(images.Encode());
  for (const char* bad : {"", "abc", "====", "AA$A", "AB==", "AAA=AAAA"}) {
    images.chunks.Set(kId, bad);
    EXPECT_FALSE(images.Encode());
  }
  images.chunks.Set(kId, "AA==");
  auto frame = images.Encode();
  ASSERT_TRUE(frame);
  EXPECT_TRUE(ImageChunks::Parse(*frame));
  EXPECT_FALSE(
      ImageChunks::Parse(std::string(kMaxSnapshotBytes, ' ') + *frame));
  frame->insert(frame->find(kId) - 1, std::string("\"") + kId + "\":\"AAAA\",");
  EXPECT_FALSE(ImageChunks::Parse(*frame));
  images.commit = 6;
  EXPECT_FALSE(images.Encode());
  auto ack = images.credit.Encode();
  ASSERT_TRUE(ack);
  auto parsed = ImageAck::Parse(*ack);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->view, 2);
  EXPECT_EQ(parsed->receipt, kReceipt);
  EXPECT_FALSE(ImageAck::Parse(R"({"op":"imageAck","view":2})"));
  EXPECT_FALSE(ImageAck::Parse("{\"generation\":7," + ack->substr(1)));
  ack->replace(ack->find(kReceipt), 33, kId);
  EXPECT_FALSE(ImageAck::Parse(*ack));
}

}  // namespace
}  // namespace gallium
