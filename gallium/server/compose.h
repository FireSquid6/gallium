// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_SERVER_COMPOSE_H_
#define GALLIUM_SERVER_COMPOSE_H_

#include <deque>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/synchronization/atomic_flag.h"
#include "base/values.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "gallium/protocol/scroll.h"
#include "gallium/server/export.mojom.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"

namespace gallium {
// Browser-only identities. A chain ends at the capture that drew the body.
struct ImageOrigin {
  viz::SurfaceId surface;
  base::UnguessableToken host, document;
  int request = -1;
  int64_t version = -1;
  gfx::Rect crop = {};
  std::shared_ptr<const base::AtomicFlag> revoked = {};
  bool operator==(const ImageOrigin&) const = default;
};
using ImageApproval = base::FunctionRef<std::shared_ptr<const base::AtomicFlag>(
    const mojom::DisplayDraw&)>;
using ImageChain = std::vector<ImageOrigin>;
using ImageSources = std::vector<ImageChain>;
using ImageRefs = std::map<std::string, ImageSources>;

struct Video {
  int layer = 0;
  int player = -1;
  int request = -1;  // -1 for the existing same-origin path.
  bool operator==(const Video&) const = default;
};

// Browser-observed lifecycle, not proof of decoded bytes or network origin.
struct MediaPlayers {
  MediaPlayers();
  ~MediaPlayers();
  void Metadata(int player, bool video, bool audio);
  void Playing(int player, bool playing, bool video = true);
  bool Allows(Video video, bool pcm, bool bind = true);
  bool Standalone(int player, int request, bool stop);

 private:
  struct Player {
    bool video = false;
    bool audio = false;
    bool playing = false;
    Video bound;
    int audio_request = -1;
  };
  std::map<int, Player> players_;
  bool overflow_ = false;
};

struct GifGrant {
  ImageOrigin origin;
  uint32_t slot;
  uint32_t index;
  bool operator==(const GifGrant&) const = default;
};

struct Frame {
  int source;
  base::DictValue state;
  // Only the encoder's exact unsupported response, never a validation failure.
  bool explicitly_unsupported = false;
  ImageOrigin origin = {};
  ImageRefs images = {};
  Video video = {};
  bool has_inline_draw = false;
  std::vector<GifGrant> gifs = {};
  bool InlineRevoked() const;
  void PinImages(ImageOrigin source_frame);
  bool AdmitDraws(const std::vector<mojom::DisplayDrawPtr>& draws,
                  ImageApproval approved,
                  bool standalone = true);
};

// Wire baselines, not captures. A continuation can still refer to the
// previous painted commit when the worker sends a replacement window.
struct SentGrant {
  int view, commit, claim, epoch, window;
  bool Matches(const base::DictValue& command) const;
};
void RememberGrant(std::deque<SentGrant>& sent,
                   int view,
                   int commit,
                   std::optional<ScrollGrant> grant);

enum class Admission { kDrop, kCancel, kRoute };
Admission Admit(const base::DictValue& command,
                int epoch,
                int generation,
                int newest,
                size_t queued);
// Returns true only if the active hit/dispatch belonged to the retired lease.
bool RetireWheels(std::deque<base::DictValue>& commands);

// A wheel ACK precedes gesture generation. Only the matching handled update
// followed by end can request the one-shot post-input compositor commit.
struct WheelFence {
  enum class Phase { kIdle, kWheel, kUpdate, kEnd, kFlush, kExport };
  Phase phase = Phase::kIdle;
  uint64_t tag = 0;
  int accepted = 0;
  int ack = 0;
  bool Accept(const ScrollGrant& grant,
              const base::DictValue& command,
              bool idle,
              size_t earlier);
  bool Start(uint64_t token, int seq, bool idle);
  bool Advance(Phase expected);
  bool WheelAck(bool consumed);
  bool Flushed(uint64_t token);
  bool Settle(uint64_t token);
  bool CanContinue(const ScrollBand& previous,
                   const ScrollBand& next,
                   bool frame_changed) const;
  enum class Result { kHold, kPublish, kAck, kRevoke };
  Result Publication(uint64_t token, bool compatible, bool consumed);
};

// Reserve the input pipe from dispatch through tagged export. Cancellation
// leaves the weak reservation in place: even a late successful flush cannot
// certify a cached capture from a new document on that same widget.
template <typename Widget>
class InputDrains {
 public:
  bool Allows(Widget* widget, uint64_t tag) {
    std::erase_if(pending_, [](const auto& entry) { return !entry.second; });
    for (const auto& [pending, owner] : pending_) {
      if (owner.get() == widget) {
        return pending == tag;
      }
    }
    return !tag && pending_.size() < 16;
  }

  bool Begin(Widget* widget, uint64_t tag) {
    return tag && Allows(widget, 0) &&
           pending_.emplace(tag, widget->GetWeakPtr()).second;
  }

  WheelFence::Result Publish(WheelFence& fence,
                             uint64_t token,
                             bool compatible,
                             bool consumed) {
    const uint64_t active = fence.tag;
    auto result = fence.Publication(token, compatible, consumed);
    if (active && !fence.tag) {
      pending_.erase(active);
    }
    return result;
  }

 private:
  std::map<uint64_t, base::WeakPtr<Widget>> pending_;
};

bool Issue(int& counter);

// Captures must match both generations; a LocalSurfaceId alone can survive
// same-process document replacement. No raw identity reaches the client.
bool MatchesStamp(const viz::SurfaceId& current,
                  const base::UnguessableToken& document,
                  const viz::SurfaceId& received,
                  const base::UnguessableToken& captured);

bool SameWindow(const Frame& previous,
                ScrollBand old_band,
                const Frame& next,
                ScrollBand band);

inline constexpr int kMaxFrameHops = 2;

// Browser-owned edges, never serialized into Frame::state.
struct ChildFrame {
  viz::SurfaceId parent;
  raw_ptr<const Frame> frame;
  base::flat_map<int, viz::SurfaceId> slots;
  int width = 0;
  int height = 0;
};

struct InputSlot {
  viz::SurfaceId parent;
  base::ListValue geometry;
  bool ready;
  bool operator==(const InputSlot&) const = default;
};
using InputSlots = std::map<viz::SurfaceId, InputSlot>;

// Blink decides stacking and pointer-events; the approved slot bounds its
// answer.
bool AllowsHit(const InputSlots& slots,
               const viz::SurfaceId& parent,
               const viz::SurfaceId& target,
               gfx::PointF point,
               gfx::PointF local);

bool ValidViewport(const base::DictValue& value);
bool ValidCapture(const base::DictValue& state, size_t bytes);
std::shared_ptr<Frame> ParseCapture(int source,
                                    std::string_view json,
                                    size_t slots,
                                    Video video);
std::shared_ptr<Frame> WithoutVideo(const Frame& frame);
std::shared_ptr<Frame> Unsupported();
std::shared_ptr<const Frame> Waiting();
std::shared_ptr<const Frame> Compose(
    const viz::SurfaceId& root_surface,
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, ChildFrame>& children,
    InputSlots* approved = nullptr);
}  // namespace gallium

#endif  // GALLIUM_SERVER_COMPOSE_H_
