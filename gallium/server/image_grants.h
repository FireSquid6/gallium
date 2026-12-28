// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_IMAGE_GRANTS_H_
#define GALLIUM_SERVER_IMAGE_GRANTS_H_

#include <deque>

#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "gallium/protocol/asset_wire.h"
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

  enum class Wire { kPush13, kDemand };
  static constexpr auto kTimeout = base::Seconds(30);
  explicit ImageGrants(Wire wire);
  ~ImageGrants();
  ImageGrants& operator=(ImageGrants&&);

  // Built alongside one Update. Discard on fallback or failed handoff.
  using Offers = std::map<std::string, std::string>;
  std::optional<base::ListValue> Pending(Offers& offers,
                                         std::string_view hash,
                                         int width,
                                         int height) const;
  void Reset();
  bool Need(std::string_view json, const ImagePublication::Ptr& live);
  bool Ack(std::string_view json, base::TimeTicks now);
  bool Ready() const { return !credit && !ready.empty(); }
  bool Expired(base::TimeTicks now) const { return now >= deadline; }

  Wire wire;
  ImagePublication::Ptr sent;
  int generation = 0;
  Offers tokens;
  std::map<std::string, std::string> hashes;
  // Completed requests keep their end offset to suppress duplicate demand.
  std::map<std::string, size_t> offsets;
  std::deque<std::string> ready;
  std::optional<ImageAck> credit;
  base::TimeTicks deadline = base::TimeTicks::Max();

  bool CanContinue(const ImagePublication& next) const;
  Result Introduce(ImagePublication::Ptr next,
                   bool baseline,
                   std::string_view json,
                   Current current,
                   Write write,
                   Offers offers = {});
  Result SendImages(Current current,
                    Write write,
                    base::TimeTicks now = base::TimeTicks::Now());
};

}  // namespace gallium
#endif  // GALLIUM_SERVER_IMAGE_GRANTS_H_
