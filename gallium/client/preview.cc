// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/preview.h"

#include <algorithm>
#include <climits>
#include <utility>

namespace gallium {
namespace {

constexpr int kOutstanding = 16;

int Advance(int y, int dy, const ScrollBand& band) {
  return std::clamp(y - dy, 0, band.max);
}

int Demand(const ScrollBand& band, int height, int y, int dy) {
  const int margin = std::min(height, 512) / 4;
  if (dy < 0 && band.hi < band.max + height && band.hi - y - height <= margin) {
    return 1;
  }
  return dy > 0 && band.lo && y - band.lo <= margin ? -1 : 0;
}

}  // namespace

Presentation::Presentation() = default;
Presentation::~Presentation() = default;

void Presentation::Clear() {
  ++revision_;
  CancelInput();
  safe_input_ = false;
  page_.reset();
  painted_ = {};
  bitmap_.reset();
  exact_ = false;
  preview_.reset();
  invalid_epoch_ = unpainted_ = queued_ = demand_ = ordinary_debt_ = 0;
  deltas_.clear();
}

bool Presentation::MatchesViewport() const {
  return page_ && (requested_.IsEmpty() ||
                   requested_ == gfx::Size(page_->bitmap.width(),
                                           page_->bitmap.height()));
}

bool Presentation::RequestViewport(gfx::Size size) {
  if (size == requested_) {
    return false;
  }
  requested_ = size;
  // A resize precedes all subsequent content input on the wire, even if
  // the old image is still visible and its last delta is in flight.
  if (!MatchesViewport()) {
    painted_ = {};
    exact_ = safe_input_ = false;
  }
  return true;
}

bool Presentation::Show(const BrowserState& state, const Page& page) {
  if (page.view != state.view || page.claim != state.claim ||
      (page_ && page.commit < page_->commit)) {
    return false;
  }
  const auto& grant = page.scroll;
  const bool continuing =
      page_ && page_->scroll && grant && page_->scroll->epoch == grant->epoch;
  if (!continuing) {
    queued_ = demand_ = unpainted_ = ordinary_debt_ = 0;
    deltas_.clear();
  }
  if (grant) {
    if (!state.claim || grant->claim != state.claim || grant->ack > queued_) {
      return false;
    }
    if (grant->ack >= demand_) {
      demand_ = 0;
    }
    while (deltas_.size() > static_cast<size_t>(queued_ - grant->ack)) {
      deltas_.pop_front();
    }
    // The server retains only 17 painted-baseline candidates per epoch.
    if (++unpainted_ > kOutstanding) {
      deltas_.clear();
      unpainted_ = kOutstanding + 1;
    }
  }
  // Ordinary same-context frames (including animation and image completion)
  // must not starve input between successive Views paints.
  if (!page_ || page_->view != page.view || page_->claim != page.claim ||
      page_->bitmap.dimensions() != page.bitmap.dimensions()) {
    // Coordinates now map into a different viewport. No usable paint yet.
    painted_ = {};
    safe_input_ = false;
  } else if (!continuing && (grant || page_->scroll)) {
    safe_input_ = false;
  }
  ++revision_;
  page_ = page;
  bitmap_ = page.bitmap;
  exact_ = false;
  preview_.reset();
  if (!deltas_.empty()) {
    Rebase();
  }
  return true;
}

bool Presentation::Project(int y, SkBitmap& subset) const {
  const auto& band = page_->scroll->band;
  const int height = page_->bitmap.height();
  if (y < band.lo || y + height > band.hi || page_->strip.isNull()) {
    return false;
  }
  auto viewport =
      SkIRect::MakeXYWH(0, y - band.lo, page_->bitmap.width(), height);
  return page_->strip.extractSubset(&subset, viewport);
}

void Presentation::Rebase() {
  const auto& band = page_->scroll->band;
  int y = band.y;
  for (int dy : deltas_) {
    y = Advance(y, dy, band);
  }
  if (Project(y, bitmap_)) {
    preview_ = y;
  } else {
    StopPreview();
  }
}

void Presentation::StopPreview() {
  // Visual fallback is not a wire reset: outstanding ACKs are still due.
  deltas_.clear();
  if (page_) {
    page_->strip.reset();
  }
  if (preview_) {
    ++revision_;
    preview_.reset();
    bitmap_ = page_->bitmap;
  }
}

void Presentation::InvalidateLease() {
  StopPreview();
  if (page_ && page_->scroll) {
    invalid_epoch_ = page_->scroll->epoch;
  }
}

bool Presentation::Painted(uint64_t revision) {
  if (revision != revision_ || !MatchesViewport() || preview_ || exact_) {
    return false;
  }
  const auto& grant = page_->scroll;
  painted_ = {page_->commit, grant ? grant->epoch : 0,
              grant ? grant->window : 0, page_->claim, page_->view};
  unpainted_ = 0;
  exact_ = true;
  safe_input_ = !grant || queued_ == grant->ack;
  return true;
}

bool Presentation::Allows(std::string_view op,
                          const base::DictValue& fields) const {
  const auto* type = fields.FindString("type");
  if ((op == "mouse" || op == "key") && type && *type == "up") {
    return true;
  }
  return safe_input_ && page_->claim;
}

bool Presentation::Key(const base::DictValue& fields, bool repeat) {
  const auto& code = *fields.FindString("code");
  if (*fields.FindString("type") == "up") {
    return releases_.erase(code) != 0;
  }
  if (!Allows("key", fields) || (repeat && !releases_.contains(code))) {
    return false;
  }
  auto up = fields.Clone();
  up.Set("type", "up");
  up.Set("text", "");
  up.Set("mods", 0);
  releases_.insert_or_assign(code, std::move(up));
  return true;
}

void Presentation::Blur(base::FunctionRef<void(base::DictValue)> release) {
  auto held = std::exchange(releases_, {});
  for (auto& entry : held) {
    release(std::move(entry.second));
  }
}

void Presentation::CancelInput() {
  releases_.clear();
  dragging_ = false;
}

bool Presentation::EndDrag() {
  return std::exchange(dragging_, false);
}

bool Presentation::CancelDrag(base::FunctionRef<void()> reset) {
  if (!EndDrag()) {
    return false;
  }
  reset();
  return true;
}

bool Presentation::Wheel(const BrowserState& state,
                         base::DictValue fields,
                         bool idle,
                         base::FunctionRef<bool(Command)> enqueue) {
  if (!page_ || !painted_.commit || !state.claim ||
      state.claim != page_->claim || state.view != page_->view) {
    return false;
  }
  const int dy = fields.FindInt("dy").value_or(0);
  fields.Set("presented", painted_.commit);
  const auto& grant = page_->scroll;
  SkBitmap subset;
  int y = 0;
  if (grant && idle && !dragging_ && releases_.empty() &&
      (exact_ || preview_) && grant->epoch == painted_.epoch &&
      grant->epoch != invalid_epoch_ && painted_.claim == state.claim &&
      painted_.view == state.view && queued_ < INT_MAX &&
      ordinary_debt_ + unpainted_ + (queued_ - grant->ack) < kOutstanding &&
      static_cast<int>(deltas_.size()) == queued_ - grant->ack &&
      fields.FindInt("dx") == 0 && fields.FindInt("mods") == 0 && dy &&
      dy >= -32768 && dy <= 32768) {
    y = Advance(preview_.value_or(grant->band.y), dy, grant->band);
    Project(y, subset);
  }
  if (subset.isNull()) {
    StopPreview();
    auto ordinary = EncodeCommand(state, "wheel", std::move(fields));
    if (!ordinary || !enqueue({std::move(*ordinary)})) {
      return false;
    }
    // No ACK identifies these publications. Reserve their potential slots
    // through all same-epoch paints, saturating into ordinary-only mode.
    if (grant && ordinary_debt_ < kOutstanding) {
      ++ordinary_debt_;
    }
    return true;
  }

  // Reconciliation may have installed another window without ever showing
  // its authority. The entire wire tuple must still name one real paint.
  WheelStamp stamp{painted_.epoch, queued_ + 1};
  int ahead = demand_ ? 0 : Demand(grant->band, subset.height(), y, dy);
  fields.Set("epoch", stamp.epoch);
  fields.Set("window", painted_.window);
  fields.Set("seq", stamp.seq);
  fields.Set("ahead", ahead);
  auto json = EncodeCommand(state, "wheel", std::move(fields));
  if (!json || !enqueue({std::move(*json), stamp})) {
    return false;
  }
  queued_ = stamp.seq;
  if (ahead) {
    demand_ = queued_;
  }
  deltas_.push_back(dy);
  ++revision_;
  bitmap_ = std::move(subset);
  preview_ = y;
  safe_input_ = false;
  exact_ = false;
  return true;
}

}  // namespace gallium
