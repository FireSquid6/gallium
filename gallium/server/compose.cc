// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/compose.h"

#include <climits>
#include <cmath>
#include <set>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "crypto/hash.h"
#include "gallium/client/snapshot.h"
#include "gallium/protocol/session.h"
#include "gallium/server/export.h"
#include "third_party/skia/include/core/SkRegion.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/transform.h"

namespace gallium {
namespace {
using List = base::ListValue;
using Dict = base::DictValue;

bool ValidPlacement(const List& geometry, const ChildFrame& child) {
  return child.width > 0 && child.width <= kMaxViewportDimension &&
         child.height > 0 && child.height <= kMaxViewportDimension &&
         geometry[10].GetIfInt() == child.width &&
         geometry[11].GetIfInt() == child.height &&
         geometry[4].GetDouble() * geometry[7].GetDouble() !=
             geometry[5].GetDouble() * geometry[6].GetDouble();
}

bool MarkMissing(Dict& slot, const ChildFrame& child) {
  if (!child.slots.empty()) {
    return false;
  }
  slot.FindList("ops")->Append(List()
                                   .Append("missing-frame")
                                   .Append(0)
                                   .Append(0)
                                   .Append(child.width)
                                   .Append(child.height));
  VLOG(1) << "gallium partial frame: "
          << (child.frame ? "unsupported" : "pending");
  return true;
}

bool AppendChild(Dict& slot, const Dict& child, bool& unavailable) {
  const auto& bounds = *slot.FindList("geometry");
  auto& ops = *slot.FindList("ops");
  if (bounds[10].GetIfInt() != child.FindInt("width") ||
      bounds[11].GetIfInt() != child.FindInt("height")) {
    return false;
  }
  for (const auto& id : *child.FindList("order")) {
    const auto& layer =
        *child.FindDict("layers")->FindDict(base::NumberToString(id.GetInt()));
    const auto& geometry = *layer.FindList("geometry");
    const auto& paint = *layer.FindList("ops");
    ops.Append(List().Append("save"));
    ops.Append(List()
                   .Append("clip")
                   .Append(geometry[0].Clone())
                   .Append(geometry[1].Clone())
                   .Append(geometry[2].Clone())
                   .Append(geometry[3].Clone())
                   .Append(true));
    auto matrix = List().Append("matrix");
    for (size_t index = 4; index < 10; ++index) {
      matrix.Append(geometry[index].Clone());
    }
    ops.Append(std::move(matrix));
    ops.Append(List()
                   .Append("clip")
                   .Append(0)
                   .Append(0)
                   .Append(geometry[10].Clone())
                   .Append(geometry[11].Clone())
                   .Append(true));
    ops.Append(List().Append("layer").Append(geometry[12].Clone()).Append(3));
    for (const auto& op : paint) {
      // These have already passed standalone replay, but cannot live inside
      // the browser's isolation group. Charge the entire tree before omission.
      const auto& name = op.GetList()[0];
      if (name == "missing-media") {
        unavailable = true;
        ops.Append(List()
                       .Append("missing-frame")
                       .Append(0)
                       .Append(0)
                       .Append(geometry[10].Clone())
                       .Append(geometry[11].Clone()));
      } else if (name == "budget-image" || name == "missing-glyph") {
        unavailable = true;
        auto marker = op.Clone();
        marker.GetList()[0] = base::Value("missing-frame");
        ops.Append(std::move(marker));
      } else {
        ops.Append(op.Clone());
      }
    }
    ops.Append(List().Append("restore"));
    ops.Append(List().Append("restore"));
  }
  return true;
}

struct Composition {
  raw_ref<const std::map<viz::SurfaceId, ChildFrame>> children;
  raw_ref<Dict> assets;
  std::set<viz::SurfaceId> used;
  ImageRefs images = {};
  InputSlots approved = {};
  size_t layers = 0;
  std::set<viz::SurfaceId> unavailable = {};

  bool Fill(Dict& state,
            const viz::SurfaceId& parent,
            const base::flat_map<int, viz::SurfaceId>& slots,
            ImageChain chain) {
    const size_t depth = chain.size() - 1;
    if (slots.size() > 128 || (depth == kMaxFrameHops && !slots.empty()) ||
        (layers += state.FindList("order")->size()) > 129) {
      return false;
    }
    for (const auto& [id, surface] : slots) {
      auto* slot = state.FindDict("layers")->FindDict(base::NumberToString(id));
      auto found = children->find(surface);
      if (!slot || !slot->FindList("ops")->empty() || !surface.is_valid() ||
          found == children->end() || found->second.parent != parent ||
          !ValidPlacement(*slot->FindList("geometry"), found->second) ||
          !used.insert(surface).second) {
        VLOG(1) << "gallium missing or invalid direct frame edge";
        return false;
      }
      const auto& child = found->second;
      bool ready = child.frame && !child.frame->explicitly_unsupported &&
                   !unavailable.contains(surface);
      approved.emplace(
          surface,
          InputSlot{parent, slot->FindList("geometry")->Clone(), ready});
      if (!ready) {
        if (!MarkMissing(*slot, child)) {
          return false;
        }
        continue;
      }
      if (!ValidCapture(child.frame->state, 0) ||
          (child.frame->origin.surface.is_valid() &&
           child.frame->origin.surface != surface)) {
        return false;
      }
      auto nested = child.frame->state.Clone();
      bool omit = false;
      auto embedded = chain;
      embedded.push_back(child.frame->origin);
      for (const auto& [hash, sources] : child.frame->images) {
        images[hash].push_back(embedded);
      }
      if (!Fill(nested, surface, child.slots, std::move(embedded)) ||
          !AppendChild(*slot, nested, omit)) {
        return false;
      }
      if (omit) {
        unavailable.insert(surface);
      }
      for (auto [key, asset] : *nested.FindDict("assets")) {
        if (const auto* existing = assets->Find(key)) {
          if (*existing != asset) {
            return false;
          }
        } else {
          assets->Set(key, asset.Clone());
        }
      }
    }
    return true;
  }
};
}  // namespace

bool ValidViewport(const Dict& value) {
  int width = value.FindInt("width").value_or(0);
  int height = value.FindInt("height").value_or(0);
  return width > 0 && width <= kMaxViewportDimension && height > 0 &&
         height <= kMaxViewportDimension;
}

bool AllowsHit(const InputSlots& slots,
               const viz::SurfaceId& parent,
               const viz::SurfaceId& target,
               gfx::PointF point,
               gfx::PointF local) {
  bool allowed = parent == target && point == local;
  for (const auto& [surface, slot] : slots) {
    if (slot.parent != parent || (slot.ready && surface != target)) {
      continue;
    }
    const auto& bounds = slot.geometry;
    gfx::RectF clip(bounds[0].GetDouble(), bounds[1].GetDouble(),
                    bounds[2].GetDouble(), bounds[3].GetDouble());
    if (!clip.Contains(point)) {
      continue;
    }
    auto transform = gfx::Transform::Affine(
        bounds[4].GetDouble(), bounds[5].GetDouble(), bounds[6].GetDouble(),
        bounds[7].GetDouble(), bounds[8].GetDouble(), bounds[9].GetDouble());
    auto mapped = transform.InverseMapPoint(point);
    gfx::RectF viewport(0, 0, bounds[10].GetDouble(), bounds[11].GetDouble());
    if (!mapped) {
      return false;
    }
    if (!viewport.Contains(*mapped)) {
      continue;
    }
    if (!slot.ready) {
      return false;
    }
    allowed = bounds[12].GetDouble() > 0 && viewport.Contains(local) &&
              std::abs(mapped->x() - local.x()) < 1 &&
              std::abs(mapped->y() - local.y()) < 1;
  }
  return allowed;
}

bool SentGrant::Matches(const Dict& command) const {
  return command.FindInt("view") == view &&
         command.FindInt("presented") == commit &&
         command.FindInt("claim") == claim &&
         command.FindInt("epoch") == epoch &&
         command.FindInt("window") == window;
}

void RememberGrant(std::deque<SentGrant>& sent,
                   int view,
                   int commit,
                   std::optional<ScrollGrant> grant) {
  if (!grant || (!sent.empty() && sent.back().epoch != grant->epoch)) {
    sent.clear();
  }
  if (grant) {
    if (sent.size() == 17) {
      sent.pop_front();
    }
    sent.push_back({view, commit, grant->claim, grant->epoch, grant->window});
  }
}

Admission Admit(const Dict& command,
                int epoch,
                int generation,
                int newest,
                size_t queued) {
  // A worker can have read this command before draining a newer grant.
  if (command.contains("epoch") &&
      (!epoch || epoch != command.FindInt("epoch"))) {
    return Admission::kDrop;
  }
  const int presented = command.FindInt("presented").value_or(0);
  if (!generation || presented < generation || presented > newest ||
      queued >= 64) {
    return Admission::kCancel;
  }
  return Admission::kRoute;
}

bool RetireWheels(std::deque<Dict>& commands) {
  const bool active = !commands.empty() && commands.front().contains("seq");
  std::erase_if(commands,
                [](const auto& command) { return command.contains("seq"); });
  return active;
}

bool WheelFence::Accept(const ScrollGrant& grant,
                        const Dict& command,
                        bool idle,
                        size_t earlier) {
  // An earlier mouse-up can still be awaiting its hit test. Start rechecks
  // actual holds at the head of the ordered queue before injection.
  if (!idle && !earlier) {
    return false;
  }
  const int dy = command.FindInt("dy").value_or(0);
  const int ahead = command.FindInt("ahead").value_or(0);
  if (command.size() != 12u + command.contains("ahead") ||
      (command.contains("ahead") && !command.FindInt("ahead")) ||
      !command.FindString("op") || *command.FindString("op") != "wheel" ||
      command.FindInt("mods") != 0 || command.FindInt("dx") != 0 || !dy ||
      dy < -32768 || dy > 32768 || (ahead && ahead != (dy < 0 ? 1 : -1)) ||
      command.FindInt("claim") != grant.claim ||
      command.FindInt("epoch") != grant.epoch || accepted == INT_MAX ||
      command.FindInt("seq") != accepted + 1 || accepted - ack >= 16) {
    return false;
  }
  ++accepted;
  return true;
}

bool WheelFence::Start(uint64_t token, int seq, bool idle) {
  if (!idle || phase != Phase::kIdle || !token || ack >= accepted ||
      seq != ack + 1) {
    return false;
  }
  tag = token;
  phase = Phase::kWheel;
  return true;
}

bool WheelFence::Advance(Phase expected) {
  if (phase != expected || expected == Phase::kIdle ||
      expected == Phase::kExport) {
    return false;
  }
  phase = static_cast<Phase>(static_cast<int>(phase) + 1);
  return true;
}

bool WheelFence::WheelAck(bool consumed) {
  if (!Advance(Phase::kWheel)) {
    return false;
  }
  if (consumed) {
    phase = Phase::kFlush;
  }
  return true;
}

bool WheelFence::Flushed(uint64_t token) {
  return tag == token && Advance(Phase::kFlush);
}

bool WheelFence::Settle(uint64_t token) {
  if (phase != Phase::kExport || tag != token) {
    return false;
  }
  ++ack;
  phase = Phase::kIdle;
  tag = 0;
  return true;
}

bool WheelFence::CanContinue(const ScrollBand& previous,
                             const ScrollBand& next,
                             bool frame_changed) const {
  // Untagged publications can evict the painted baseline without any ACK.
  return previous.max == next.max && previous.mover == next.mover &&
         (tag || (!frame_changed && previous == next));
}

WheelFence::Result WheelFence::Publication(uint64_t token,
                                           bool compatible,
                                           bool consumed) {
  if (!tag) {
    return compatible ? Result::kPublish : Result::kRevoke;
  }
  if (!Settle(token)) {
    return Result::kHold;
  }
  return compatible && !consumed ? Result::kAck : Result::kRevoke;
}

bool Issue(int& counter) {
  if (counter < 0 || counter == INT_MAX) {
    return false;
  }
  ++counter;
  return true;
}

bool MatchesStamp(const viz::SurfaceId& current,
                  const base::UnguessableToken& document,
                  const viz::SurfaceId& received,
                  const base::UnguessableToken& captured) {
  return current.is_valid() && current == received && !document.is_empty() &&
         document == captured;
}

bool SameWindow(const Frame& previous,
                ScrollBand old_band,
                const Frame& next,
                ScrollBand band) {
  old_band.y = band.y;
  if (old_band != band ||
      *previous.state.Find("order") != *next.state.Find("order") ||
      *previous.state.Find("assets") != *next.state.Find("assets")) {
    return false;
  }
  const auto& layers = *previous.state.FindDict("layers");
  for (auto [key, value] : *next.state.FindDict("layers")) {
    if (*value.GetDict().Find("ops") != *layers.FindDict(key)->Find("ops")) {
      return false;
    }
  }
  return true;
}

bool ValidCapture(const Dict& state, size_t bytes) {
  return ValidatePaint(state, bytes, /*composed=*/false);
}

void Frame::PinImages(ImageOrigin source_frame) {
  origin = source_frame;
  images.clear();
  if (state.contains("error")) {
    return;
  }
  // Full validated paint, before any composition, suffix reuse or hash merge.
  for (const auto& layer : *state.FindList("order")) {
    const auto* entry = state.FindDict("layers")->FindDict(
        base::NumberToString(layer.GetInt()));
    for (const auto& item : *entry->FindList("ops")) {
      const auto& op = item.GetList();
      if (op[0] != "image") {
        continue;
      }
      const auto& id = op[5].GetString();
      if ((*state.FindDict("assets")->FindList(id))[0] == "static") {
        images.try_emplace(id, ImageSources{{origin}});
      }
    }
  }
}

namespace {
struct DisplayState {
  gfx::Vector2d offset;
  gfx::Rect clip;
  bool later_group = false;
};

bool Integral(const List& values, size_t first, size_t end) {
  for (size_t i = first; i < end; ++i) {
    const double value = values[i].GetDouble();
    if (std::abs(value) > 65536 || value != std::trunc(value)) {
      return false;
    }
  }
  return true;
}

gfx::Rect Bounds(const List& values, size_t i) {
  return gfx::Rect(values[i].GetDouble(), values[i + 1].GetDouble(),
                   values[i + 2].GetDouble(), values[i + 3].GetDouble());
}

// ValidCapture accepts only non-inverse paths with positive conic weights.
// Every control point must lie on the same side of the inflated footprint.
bool DisjointPath(const Dict& state,
                  const List& op,
                  gfx::Vector2d offset,
                  gfx::Rect footprint) {
  const bool text = op[0] == "path";
  const auto& path =
      *state.FindDict("assets")->FindList(op[text ? 4 : 1].GetString());
  double x = offset.x(), y = offset.y();
  footprint.Outset(2);  // Float rounding and antialiasing.
  if (text) {
    x += op[1].GetDouble();
    y += op[2].GetDouble();
  } else if (op[0] == "shadow") {
    if (op[3].GetDouble() != 1) {
      return false;
    }
    // Translation-only CPU mask: small_blur radius <= 4, BlurRect pad 3.
    footprint.Outset(4);
  } else if (op[3] != 0) {
    const double width = op[4].GetDouble();
    if (op[3] != 1 || (width != 1 && width != 3) || op[5] != 0 || op[6] != 0 ||
        op[7].GetDouble() != 4) {
      return false;
    }
    footprint.Outset(4 * static_cast<int>(width));  // Full width times miter.
  }
  bool left = true, right = true, above = true, below = true;
  for (const auto& item : path[1].GetList()) {
    const auto& verb = item.GetList();
    for (size_t i = 1; i + 1 < verb.size(); i += 2) {
      const double px = x + verb[i].GetDouble();
      const double py = y + verb[i + 1].GetDouble();
      left &= px < footprint.x();
      right &= px > footprint.right();
      above &= py < footprint.y();
      below &= py > footprint.bottom();
    }
  }
  return left || right || above || below;
}

// Readable static and inline draws may subtract exact rectangular coverage.
// ValidCapture checked the shader and stops. Only admit the horizontal unit
// ramp mapped to the fill rect; clamp and opaque stops preserve alpha
// everywhere.
bool OpaqueLinearRect(const List& op) {
  const auto& matrix = op.back().GetList();
  if (op[5].GetDouble() != 0 || op[6].GetDouble() != 0 ||
      op[7].GetDouble() != 1 || op[8].GetDouble() != 0 || op[9] != 0 ||
      op[12].GetDouble() != 1 || matrix[0].GetDouble() != op[3].GetDouble() ||
      matrix[1].GetDouble() != 0 || matrix[2].GetDouble() != 0 ||
      matrix[3].GetDouble() != op[4].GetDouble() ||
      matrix[4].GetDouble() != op[1].GetDouble() ||
      matrix[5].GetDouble() != op[2].GetDouble()) {
    return false;
  }
  for (const auto& stop : op[11].GetList()) {
    if (stop.GetList().back().GetDouble() != 1) {
      return false;
    }
  }
  return true;
}

// Opaque-resource and video grants still require full, unobstructed replay.
struct Coverage {
  gfx::Point origin;
  SkRegion visible;
  int rectangles = 0;
  bool translucent = false;
  bool inline_draw = false;
  bool bitmap_glyph = false;
};

bool Visible(const Dict& state, uint32_t index, Coverage* coverage = nullptr) {
  const gfx::Rect viewport(*state.FindInt("width"), *state.FindInt("height"));
  gfx::Rect footprint;
  uint32_t ordinal = 0;
  for (const auto& id : *state.FindList("order")) {
    const auto& layer =
        *state.FindDict("layers")->FindDict(base::NumberToString(id.GetInt()));
    const auto& geometry = *layer.FindList("geometry");
    if (!Integral(geometry, 0, 13) || geometry[4].GetDouble() != 1 ||
        geometry[5].GetDouble() || geometry[6].GetDouble() ||
        geometry[7].GetDouble() != 1 || geometry[12].GetDouble() != 1) {
      return false;
    }
    DisplayState current{
        gfx::Vector2d(geometry[8].GetDouble(), geometry[9].GetDouble()),
        viewport};
    current.clip.Intersect(Bounds(geometry, 0));
    current.clip.Intersect(gfx::Rect(current.offset.x(), current.offset.y(),
                                     geometry[10].GetDouble(),
                                     geometry[11].GetDouble()));
    std::vector<DisplayState> saved;
    for (const auto& item : *layer.FindList("ops")) {
      const auto& op = item.GetList();
      const bool selected = ordinal++ == index;
      const bool later = !footprint.IsEmpty();
      const bool outside = later && !current.clip.Intersects(footprint);
      if (op[0] == "save") {
        saved.push_back(current);
      } else if (later && op[0] == "layer" &&
                 (op[2] == 3 || (op[2] == 6 && current.later_group))) {
        // A later SrcOver group starts transparent. Nested DstIn can only
        // remove its pixels. Still require disjoint draws inside both.
        saved.push_back(current);
        current.later_group = true;
      } else if (op[0] == "restore" && !saved.empty()) {
        current = saved.back();
        saved.pop_back();
      } else if (later && op[0] == "clipPath") {
        if (coverage && !outside) {
          return false;
        }
        continue;  // Difference and intersection can only narrow later draws.
      } else if (outside &&
                 (op[0] == "clip" || op[0] == "matrix" || op[0] == "shape" ||
                  op[0] == "path" || op[0] == "linear" ||
                  op[0] == "linearOval" || op[0] == "rect")) {
        continue;  // The hard device clip persists until restore.
      } else if (!later && (op[0] == "clipPath" || op[0] == "layer")) {
        // No candidate inside this state; only a restore can recover it.
        if (op[0] == "layer") {
          saved.push_back(current);
        }
        current.clip = gfx::Rect();
      } else if (op[0] == "path" || op[0] == "shape" || op[0] == "shadow") {
        // Even AA text cannot escape the hard device clip. A later SrcOver
        // path cannot reveal canvas pixels removed by an opaque rect.
        if (later && coverage && coverage->inline_draw && op[0] == "path" &&
            !current.later_group &&
            !coverage->visible.intersects(gfx::RectToSkIRect(current.clip))) {
          continue;
        }
        if (!footprint.IsEmpty() &&
            !DisjointPath(state, op, current.offset, footprint)) {
          return false;
        }
      } else if (later && op[0] == "missing-glyph") {
        // Replay draws a solid fractional rect. Include rounding and AA.
        const double x = current.offset.x() + op[1].GetDouble();
        const double y = current.offset.y() + op[2].GetDouble();
        if (x <= footprint.right() + 2 && y <= footprint.bottom() + 2 &&
            x + op[3].GetDouble() >= footprint.x() - 2 &&
            y + op[4].GetDouble() >= footprint.y() - 2) {
          return false;
        }
      } else if (op[0] == "matrix" && Integral(op, 1, 7) &&
                 op[1].GetDouble() == 1 && !op[2].GetDouble() &&
                 !op[3].GetDouble() && op[4].GetDouble() == 1) {
        current.offset += gfx::Vector2d(op[5].GetDouble(), op[6].GetDouble());
        if (std::abs(current.offset.x()) > 65536 ||
            std::abs(current.offset.y()) > 65536) {
          return false;
        }
      } else if ((op[0] == "clip" || op[0] == "rect" || op[0] == "image" ||
                  op[0] == "protected-image" || op[0] == "budget-image" ||
                  (later && coverage && !coverage->inline_draw &&
                   op[0] == "linear" && OpaqueLinearRect(op))) &&
                 Integral(op, 1, 5)) {
        auto bounds = Bounds(op, 1) + current.offset;
        if (op[0] == "clip") {
          current.clip.Intersect(bounds);
        } else if (selected) {
          if (coverage) {
            if (coverage->bitmap_glyph && !current.offset.IsZero()) {
              return false;
            }
            coverage->origin = bounds.origin();
            bounds.Intersect(current.clip);
            if (bounds.IsEmpty()) {
              return false;
            }
            coverage->visible.setRect(gfx::RectToSkIRect(bounds));
          } else if (!current.clip.Contains(bounds)) {
            return false;
          }
          footprint = bounds;
        } else if (footprint.Intersects(bounds)) {
          if (!coverage) {
            return false;
          }
          bounds.Intersect(current.clip);
          if (!footprint.Intersects(bounds)) {
            continue;
          }
          if ((op[0] != "rect" && op[0] != "linear") || current.later_group ||
              ++coverage->rectangles > 32) {
            return false;
          }
          unsigned color = 0xff000000;
          if (op[0] == "rect" &&
              !base::HexStringToUInt(op[5].GetString(), &color)) {
            return false;
          }
          if ((color >> 24) == 255) {
            if (!coverage->visible.op(gfx::RectToSkIRect(bounds),
                                      SkRegion::kDifference_Op)) {
              return false;
            }
          } else if (color >> 24) {
            // Multiple translucent passes can round accumulated alpha to one.
            if (coverage->translucent) {
              return false;
            }
            coverage->translucent = true;
          }
        }
      } else {
        return false;
      }
    }
  }
  return !footprint.IsEmpty();
}

// The renderer already sampled the native crop at exact display resolution.
// Leave transparent black outside the proof; 1:1 nearest cannot bleed padding.
std::string MaskedAsset(Dict& assets, const List& asset, Coverage& coverage) {
  auto pixels = base::Base64Decode(asset[3].GetString());
  if (!pixels) {
    return {};
  }
  const int width = asset[1].GetInt(), height = asset[2].GetInt();
  coverage.visible.translate(-coverage.origin.x(), -coverage.origin.y());
  std::vector<uint8_t> output(pixels->size());
  for (SkRegion::Iterator it(coverage.visible); !it.done(); it.next()) {
    const auto rect = it.rect();
    if (!SkIRect::MakeWH(width, height).contains(rect)) {
      return {};
    }
    for (int y = rect.top(); y < rect.bottom(); ++y) {
      const size_t offset = (y * width + rect.left()) * 4;
      const size_t bytes = rect.width() * 4;
      base::span(output)
          .subspan(offset, bytes)
          .copy_from(base::span(*pixels).subspan(offset, bytes));
    }
  }
  if (coverage.inline_draw) {
    // Unpremultiplied WebGL can store arbitrary RGB behind zero alpha.
    for (size_t pixel = 0; pixel < output.size(); pixel += 4) {
      if (!output[pixel + 3]) {
        output[pixel] = output[pixel + 1] = output[pixel + 2] = 0;
      }
    }
  }
  auto body = List()
                  .Append(asset[0].GetString())
                  .Append(width)
                  .Append(height)
                  .Append(base::Base64Encode(output));
  auto json = base::WriteJson(body);
  if (!json) {
    return {};
  }
  auto id = base::HexEncodeLower(crypto::hash::Sha256(*json));
  if (!assets.contains(id)) {
    assets.Set(id, std::move(body));
  }
  return id;
}
}  // namespace

bool Frame::InlineRevoked() const {
  return std::ranges::any_of(gifs, [](const GifGrant& gif) {
    return !gif.origin.revoked || gif.origin.revoked->IsSet();
  });
}

bool Frame::AdmitDraws(const std::vector<mojom::DisplayDrawPtr>& draws,
                       ImageApproval approved,
                       bool standalone) {
  if (state.contains("error")) {
    return draws.empty() && images.empty();
  }
  if (draws.size() > 32) {
    return false;
  }
  auto* assets = state.FindDict("assets");
  size_t next = 0;
  uint32_t ordinal = 0;
  std::set<std::string> removed, retained;
  for (const auto& id : *state.FindList("order")) {
    auto& layer =
        *state.FindDict("layers")->FindDict(base::NumberToString(id.GetInt()));
    for (auto& item : *layer.FindList("ops")) {
      auto& op = item.GetList();
      const auto index = ordinal++;
      if (op[0] != "image") {
        continue;
      }
      const auto hash = op[5].GetString();
      const auto& asset = *assets->FindList(hash);
      if (asset[0] != "static" && op.size() == 6) {
        // Only ParseCapture's selected final video draw can omit a stamp.
        if (!video.layer || id.GetInt() != video.layer + 1 ||
            &item != &layer.FindList("ops")->back()) {
          return false;
        }
        retained.insert(hash);
        continue;
      }
      if (next == draws.size() || draws[next]->index != index) {
        return false;
      }
      const auto& draw = *draws[next++];
      const bool webp = draw.input == mojom::ImageInput::kOpaqueWebp;
      const bool gif = draw.input == mojom::ImageInput::kBasicGif;
      if (gif != !!draw.gif ||
          (gif &&
           (draw.request < 0 || draw.bytes <= 0 || draw.gif->count < 2 ||
            draw.gif->count > 4096 || draw.gif->index >= draw.gif->count ||
            draw.gif->dst_x != op[1].GetDouble() ||
            draw.gif->dst_y != op[2].GetDouble()))) {
        return false;
      }
      const bool readable = !gif && !webp &&
                            draw.input != mojom::ImageInput::kOpaqueJpeg &&
                            draw.input != mojom::ImageInput::kInline;
      const bool glyph = draw.request == mojom::kBitmapGlyphDraw;
      if (glyph != !!draw.glyph) {
        return false;
      }
      if (glyph) {
        auto dst = BitmapGlyphDestination(*draw.glyph, draw.width, draw.height);
        if (!dst || draw.version != mojom::kBitmapGlyphVersion || draw.x ||
            draw.y || op[1].GetDouble() != dst->roundOut().x() ||
            op[2].GetDouble() != dst->roundOut().y() ||
            draw.w != dst->roundOut().width() ||
            draw.h != dst->roundOut().height()) {
          return false;
        }
      }
      const bool inline_draw =
          gif || glyph || draw.request == mojom::kCanvasDraw;
      if (inline_draw) {
        if (asset[0] != "image" ||
            (!gif &&
             (draw.bytes || draw.input != mojom::ImageInput::kInline)) ||
            draw.w != asset[1].GetInt() || draw.h != asset[2].GetInt() ||
            (draw.request == mojom::kCanvasDraw &&
             (draw.version || draw.width != draw.w || draw.height != draw.h))) {
          return false;
        }
      } else if (asset[0] != "static" || draw.request < 0 || draw.bytes <= 0 ||
                 draw.input == mojom::ImageInput::kInline) {
        return false;
      }
      const int limit = readable || inline_draw ? 1024 : 512;
      if (op.size() != 14 || draw.version < 0 || draw.width > limit ||
          draw.height > limit || draw.x < 0 || draw.y < 0 || draw.w <= 0 ||
          draw.h <= 0 || draw.width < draw.w || draw.height < draw.h ||
          draw.x > draw.width - draw.w || draw.y > draw.height - draw.h ||
          !(readable ||
            (webp ? (draw.w == draw.width && draw.h == draw.height &&
                     WebpThumbnail(
                         gfx::Size(draw.w, draw.h),
                         gfx::Size(asset[1].GetInt(), asset[2].GetInt())))
                  : ((asset[1].GetInt() == draw.w &&
                      asset[2].GetInt() == draw.h) ||
                     (2 * asset[1].GetInt() == draw.w &&
                      2 * asset[2].GetInt() == draw.h)))) ||
          op[3].GetDouble() != asset[1].GetInt() ||
          op[4].GetDouble() != asset[2].GetInt() || op[6].GetDouble() ||
          op[7].GetDouble() || op[8].GetDouble() != asset[1].GetInt() ||
          op[9].GetDouble() != asset[2].GetInt() || op[10].GetDouble() != 1 ||
          op[11] != 0 || !op[12].GetBool() || op[13].GetBool()) {
        return false;
      }
      Coverage coverage;
      if (inline_draw) {
        coverage.inline_draw = true;
        coverage.bitmap_glyph = glyph;
        removed.insert(hash);
        auto receipt = gif && standalone ? approved(draw) : nullptr;
        if (standalone && (!gif || (receipt && !receipt->IsSet())) &&
            Visible(state, index, &coverage)) {
          if (gif) {
            auto grant = origin;
            grant.request = draw.request;
            grant.version = draw.version;
            grant.crop = gfx::Rect(draw.x, draw.y, draw.w, draw.h);
            grant.revoked = std::move(receipt);
            VLOG(1) << "gallium GIF request=" << draw.request
                    << " version=" << draw.version << " slot=" << index
                    << " frame=" << draw.gif->index << "/" << draw.gif->count
                    << " crop=" << grant.crop.ToString();
            gifs.push_back({std::move(grant), index, draw.gif->index});
          }
          auto result = MaskedAsset(*assets, asset, coverage);
          if (result.empty()) {
            return false;
          }
          retained.insert(result);
          op[5] = base::Value(std::move(result));
          has_inline_draw = true;
        } else {
          op[0] = base::Value("protected-image");
          op.resize(5);
        }
      } else if (auto receipt = standalone ? approved(draw) : nullptr;
                 receipt && !receipt->IsSet() &&
                 Visible(state, index, readable ? &coverage : nullptr)) {
        auto grant = origin;
        grant.revoked = std::move(receipt);
        grant.request = draw.request;
        grant.version = draw.version;
        grant.crop = gfx::Rect(draw.x, draw.y, draw.w, draw.h);
        const auto result =
            readable ? MaskedAsset(*assets, asset, coverage) : hash;
        if (result.empty()) {
          return false;
        }
        if (result != hash) {
          removed.insert(hash);
          op[5] = base::Value(result);
          images.try_emplace(result, ImageSources{{origin}});
        }
        images.at(result).push_back({grant});
        retained.insert(result);
      } else {
        removed.insert(hash);
        op[0] = base::Value("protected-image");
        op.resize(5);
      }
    }
  }
  for (const auto& hash : removed) {
    if (!retained.contains(hash)) {
      assets->Remove(hash);
      images.erase(hash);
    }
  }
  return next == draws.size() && ValidCapture(state, 0);
}

MediaPlayers::MediaPlayers() = default;
MediaPlayers::~MediaPlayers() = default;

void MediaPlayers::Metadata(int player, bool video, bool audio) {
  if (!video && !audio) {
    players_.erase(player);
  } else if (players_.size() >= 16 && !players_.contains(player)) {
    overflow_ = true;
  } else {
    auto& current = players_[player];
    if (current.video != video) {
      current.playing = false;
    }
    current.video = video;
    current.audio = audio;
  }
}

void MediaPlayers::Playing(int player, bool playing, bool video) {
  auto found = players_.find(player);
  if (found != players_.end()) {
    found->second.playing = playing && found->second.video == video;
  }
}

bool MediaPlayers::Standalone(int player, int request, bool stop) {
  if (overflow_ || player < 0 || request < 0 || players_.size() != 1 ||
      players_.begin()->first != player) {
    return false;
  }
  auto& current = players_.begin()->second;
  if (current.video || !current.audio || current.bound.layer ||
      (!stop && !current.playing)) {
    return false;
  }
  if (!stop && current.audio_request < 0) {
    current.audio_request = request;
  }
  return current.audio_request == request;
}

bool MediaPlayers::Allows(Video video, bool pcm, bool bind) {
  if (overflow_ || players_.size() != 1 || !players_.begin()->second.video ||
      video.layer <= 0 || video.player < 0 ||
      (video.request < 0 && video.request != mojom::kSegmentVideo) ||
      players_.begin()->first != video.player) {
    return false;
  }
  auto& player = players_.begin()->second;
  if (player.audio_request >= 0) {
    return false;
  }
  // PCM cannot establish or move the layer binding.
  if (!player.bound.layer && !pcm && bind) {
    player.bound = video;
  }
  return player.bound == video && (!pcm || (player.audio && player.playing));
}

std::shared_ptr<Frame> WithoutVideo(const Frame& frame) {
  auto state = frame.state.Clone();
  auto* layers = state.FindDict("layers");
  auto* ops = layers->FindDict(base::NumberToString(frame.video.layer + 1))
                  ->FindList("ops");
  // ParseCapture validated a single image in this root layer. A raw fallback
  // can share its content hash with an independently drawn canvas.
  auto& draw = ops->back().GetList();
  const std::string id = draw[5].GetString();
  draw[0] = base::Value("rect");
  draw[5] = base::Value("FFCCCCCC");
  draw.Append(false);
  bool shared = false;
  for (auto [key, layer] : *layers) {
    for (const auto& item : *layer.GetDict().FindList("ops")) {
      const auto& op = item.GetList();
      shared |= op[0] == "image" && op[5] == id;
    }
  }
  if (!shared) {
    state.FindDict("assets")->Remove(id);
  }
  return std::make_shared<Frame>(frame.source, std::move(state), false,
                                 frame.origin, frame.images);
}

std::shared_ptr<Frame> ParseCapture(int source,
                                    std::string_view json,
                                    size_t slots,
                                    Video video) {
  if (source < 0 || json.empty() || json.size() > kCaptureLimit ||
      slots > 128) {
    return nullptr;
  }
  if (!slots && json == R"({"error":"unsupported"})") {
    // A later paint failure can invalidate a previously selected player.
    return std::make_shared<Frame>(source, Dict().Set("error", "unsupported"),
                                   true);
  }
  auto state = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 12);
  if (!state || !ValidCapture(*state, json.size()) || video.layer < 0 ||
      video.layer == INT_MAX ||
      (video.layer && video.request < 0 &&
       video.request != mojom::kSegmentVideo) ||
      (!video.layer && video.request != -1) ||
      (video.layer ? video.player < 0 : video.player != -1)) {
    return nullptr;
  }
  int draws = 0;
  uint32_t ordinal = 0;
  bool visible = true;
  for (const auto& id : *state->FindList("order")) {
    const bool selected = video.layer && id.GetInt() == video.layer + 1;
    const auto& ops = *state->FindDict("layers")
                           ->FindDict(base::NumberToString(id.GetInt()))
                           ->FindList("ops");
    for (const auto& item : ops) {
      ++ordinal;
      const auto& op = item.GetList();
      if (op[0] != "image") {
        continue;
      }
      const auto& asset =
          *state->FindDict("assets")->FindList(op[5].GetString());
      const auto& kind = asset[0];
      if (selected) {
        if (&item != &ops.back() || op.size() != 6 ||
            (kind != "image" && kind != "video-zlib")) {
          return nullptr;
        }
        visible = !slots && op[3].GetDouble() == asset[1].GetInt() &&
                  op[4].GetDouble() == asset[2].GetInt() &&
                  Visible(*state, ordinal - 1);
        ++draws;
      } else if (kind == "video-zlib") {
        return nullptr;
      }
    }
  }
  if (draws != (video.layer != 0)) {
    return nullptr;
  }
  auto frame = std::make_shared<Frame>(source, std::move(*state));
  frame->video = video;
  return visible ? frame : WithoutVideo(*frame);
}

std::shared_ptr<Frame> Unsupported() {
  return std::make_shared<Frame>(0, Dict().Set("error", "unsupported"));
}

std::shared_ptr<const Frame> Waiting() {
  return std::make_shared<Frame>(0, Dict().Set("error", "waiting"));
}

std::shared_ptr<const Frame> Compose(
    const viz::SurfaceId& root_surface,
    const Frame& root,
    const base::flat_map<int, viz::SurfaceId>& slots,
    const std::map<viz::SurfaceId, ChildFrame>& children,
    InputSlots* approved) {
  if (approved) {
    approved->clear();
  }
  if (!root_surface.is_valid() || !ValidCapture(root.state, 0) ||
      (root.origin.surface.is_valid() && root.origin.surface != root_surface)) {
    return Unsupported();
  }
  std::set<viz::SurfaceId> omit;
  for (;;) {
    auto state = root.state.Clone();
    Composition composition{
        raw_ref(children), raw_ref(*state.FindDict("assets")), {root_surface}};
    composition.unavailable = omit;
    composition.images = root.images;
    if (!composition.Fill(state, root_surface, slots, {root.origin})) {
      return Unsupported();
    }
    auto json = base::WriteJson(state);
    if (!json || !ValidatePaint(state, json->size(), /*composed=*/true)) {
      VLOG(1) << "gallium unsupported frame composition or aggregate budget";
      return Unsupported();
    }
    if (omit.empty() && !composition.unavailable.empty()) {
      // Rebuild once without the unavailable children or any of their assets.
      omit = std::move(composition.unavailable);
      continue;
    }
    if (approved) {
      *approved = std::move(composition.approved);
    }
    return std::make_shared<Frame>(root.source, std::move(state), false,
                                   root.origin, std::move(composition.images),
                                   root.video);
  }
}
}  // namespace gallium
