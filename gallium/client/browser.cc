// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/browser.h"

#include <algorithm>
#include <set>
#include <utility>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "gallium/protocol/session.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace gallium {
namespace {

constexpr size_t kTitleLimit = 4096;
constexpr size_t kMaxTabs = 32;

bool ValidText(const std::string* text, size_t limit) {
  return text && text->size() <= limit && !text->contains('\0') &&
         base::IsStringUTF8(*text);
}

std::optional<BrowserState> ParseState(const base::DictValue& root, int view) {
  const auto* url = root.FindString("url");
  const auto* title = root.FindString("title");
  const auto* tabs = root.FindList("tabs");
  auto back = root.FindBool("back");
  auto forward = root.FindBool("forward");
  auto loading = root.FindBool("loading");
  auto control = root.FindBool("control");
  int claim = root.FindInt("claim").value_or(-1);
  if (!ValidText(url, kUrlLimit) || !ValidText(title, kTitleLimit) || !back ||
      !forward || !loading || !control || claim < 0 ||
      *control != (claim > 0) || !tabs || tabs->size() > kMaxTabs) {
    return std::nullopt;
  }
  BrowserState state{view,     *url,  *title, *back, *forward,
                     *loading, claim, {},     {},    {}};
  if (root.contains("windowManagement")) {
    auto* prompt = root.FindDict("windowManagement");
    if (!prompt || prompt->size() != 2 || !*control) {
      return std::nullopt;
    }
    auto* origin = prompt->FindString("origin");
    auto* token = prompt->FindString("token");
    GURL page(*url);
    if (!page.SchemeIsHTTPOrHTTPS() || !origin ||
        url::Origin::Create(page).Serialize() != *origin || *origin == "null" ||
        !token || token->size() != 32 ||
        !base::ContainsOnlyChars(*token, "0123456789ABCDEF")) {
      return std::nullopt;
    }
    state.permission_origin = *origin;
    state.permission_token = *token;
  }
  if (!view && (!url->empty() || !title->empty() || *back || *forward ||
                *loading || *control)) {
    return std::nullopt;
  }
  std::set<int> ids;
  for (const auto& value : *tabs) {
    const auto* tab = value.GetIfDict();
    int id = tab ? tab->FindInt("view").value_or(0) : 0;
    if (id <= 0 || !ids.insert(id).second ||
        !ValidText(tab->FindString("title"), kTitleLimit) ||
        !tab->FindBool("claimed").has_value()) {
      return std::nullopt;
    }
    state.tabs.push_back({id, *tab->FindString("title")});
  }
  if (view && !ids.contains(view)) {
    return std::nullopt;
  }
  return state;
}

}  // namespace

void ReconnectTimer::Schedule(base::OnceClosure retry) {
  timer_.Start(FROM_HERE, delay_, std::move(retry));
  delay_ = std::min(delay_ * 2, base::Seconds(30));
}

void ReconnectTimer::Reset() {
  timer_.Stop();
  delay_ = base::Seconds(1);
}

BrowserStream::BrowserStream() = default;
BrowserStream::~BrowserStream() = default;

Update BrowserStream::Apply(std::string_view json) {
  constexpr auto invalid = base::unexpected(PageError::kInvalid);
  if (json.size() > kMaxSnapshotBytes) {
    return invalid;
  }
  auto root = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 8);
  if (!root) {
    return invalid;
  }
  const auto* kind = root->FindString("kind");
  if (kind && *kind == "sessionDestroyed" && root->size() == 1) {
    view_ = 0;
    render_.reset();
    return SessionDestroyed{};
  }
  int view = root->FindInt("view").value_or(-1);
  if (view < 0 || (!view && (!kind || *kind != "state"))) {
    return invalid;
  }
  if (!root->contains("kind")) {
    if (view_ != view) {
      return invalid;
    }
    if (const auto* grant = root->FindDict("scroll")) {
      const int epoch = grant->FindInt("epoch").value_or(0);
      if (!claim_ || grant->FindInt("claim") != claim_ ||
          epoch <= retired_epoch_) {
        return invalid;
      }
      highest_epoch_ = std::max(highest_epoch_, epoch);
    } else {
      retired_epoch_ = highest_epoch_;
    }
    root->Remove("view");
    return render_->ApplyParsed(std::move(*root), json.size());
  }
  if (kind && *kind == "audio") {
    const auto* pcm = root->FindString("pcm");
    const auto ticks = root->FindDouble("ticks").value_or(0);
    const int layer = root->FindInt("layer").value_or(0);
    std::string decoded;
    if (root->size() != 6 || view != view_ || !claim_ ||
        root->FindInt("claim") != claim_ || layer <= 0 ||
        ticks <= audio_ticks_ || ticks > 9007199254740991.0 ||
        ticks != static_cast<int64_t>(ticks) || !pcm || pcm->size() > 25600 ||
        !base::Base64Decode(*pcm, &decoded) || decoded.size() % 4) {
      return invalid;
    }
    audio_ticks_ = static_cast<int64_t>(ticks);
    return AudioPacket{layer, audio_ticks_, std::move(decoded)};
  }
  if (kind && *kind == "images") {
    auto* chunks = root->FindDict("chunks");
    if (view != view_ || !render_ || !chunks || root->size() != 4) {
      return invalid;
    }
    auto page = render_->Images(root->FindInt("commit").value_or(0), *chunks);
    if (page && !page->has_value()) {
      return invalid;
    }
    return ImageProgress{std::move(page)};
  }
  if (kind && *kind == "file") {
    int id = root->FindInt("id").value_or(0);
    auto* action = root->FindString("action");
    int size = root->FindInt("size").value_or(-1);
    if (view != view_ || !claim_ || root->FindInt("claim") != claim_ ||
        id <= 0 || !action) {
      return invalid;
    }
    if (*action == "cancel" && root->size() == 5) {
      if (id == last_file_id_) {
        download_size_ = 0;
      }
      return FileMessage{id, *action, 0, {}, {}};
    }
    if (root->size() != 7 || size < 0 || size > kMaxFileBytes) {
      return invalid;
    }
    if (*action == "data") {
      auto bytes = DecodeFile(size, root->FindString("data"));
      if (!bytes || !size || size != download_size_ || id != last_file_id_) {
        return invalid;
      }
      download_size_ = 0;
      return FileMessage{id, *action, size, {}, std::move(*bytes)};
    }
    auto* origin = root->FindString("origin");
    if (id <= last_file_id_ || !ValidText(origin, 512) ||
        *action != (size ? "save" : "open")) {
      return invalid;
    }
    last_file_id_ = id;
    download_size_ = size;
    return FileMessage{id, *action, size, *origin, {}};
  }
  if (kind && *kind == "clipboard") {
    const auto* text = root->FindString("text");
    int intent = root->FindInt("intent").value_or(0);
    if (intent <= 0 || !ValidText(text, kClipboardLimit)) {
      return invalid;
    }
    return ClipboardText{view, intent, *text};
  }
  if (!kind || *kind != "state") {
    return invalid;
  }
  auto state = ParseState(*root, view);
  if (!state) {
    return invalid;
  }
  if (view != view_ || claim_ != state->claim) {
    retired_epoch_ = highest_epoch_;
    download_size_ = 0;
  }
  claim_ = state->claim;
  if (view != view_) {
    view_ = view;
    render_ = view ? std::make_unique<RenderStream>() : nullptr;
  }
  return std::move(*state);
}

void BrowserStream::Reset(int view) {
  if (view && view == view_) {
    retired_epoch_ = highest_epoch_;
    render_->Reset();
  }
}

std::optional<std::string> EncodeCommand(const BrowserState& state,
                                         std::string_view op,
                                         base::DictValue fields) {
  if (op == "selectTab" && fields.FindInt("target").value_or(0) <= 0) {
    return std::nullopt;
  }
  const bool session_op =
      op == "newTab" || op == "destroySession" || op == "selectTab";
  const bool requires_claim = !session_op && op != "reset" &&
                              op != "takeover" && op != "imageAck" &&
                              op != "audioAck";
  if (state.view < 0 || (!state.view && !session_op) ||
      (requires_claim && state.claim <= 0) || fields.contains("claim")) {
    return std::nullopt;
  }
  if ((op == "navigate" && !ValidText(fields.FindString("url"), kUrlLimit)) ||
      (op == "paste" &&
       !ValidText(fields.FindString("text"), kClipboardLimit))) {
    return std::nullopt;
  }
  if (op == "resize") {
    for (auto dimension : {"width", "height"}) {
      int value = fields.FindInt(dimension).value_or(0);
      if (value <= 0 || value > kMaxViewportDimension) {
        return std::nullopt;
      }
    }
  }
  if (requires_claim) {
    fields.Set("claim", state.claim);
  }
  fields.Set("op", op);
  fields.Set("view", state.view);
  auto json = base::WriteJson(fields);
  if (!json || json->size() > kMaxCommandBytes) {
    return std::nullopt;
  }
  return json;
}

gfx::Size FitPage(gfx::Size viewport, gfx::Size available) {
  if (viewport.IsEmpty() || available.IsEmpty()) {
    return {};
  }
  float scale =
      std::min(static_cast<float>(available.width()) / viewport.width(),
               static_cast<float>(available.height()) / viewport.height());
  auto size = gfx::ScaleToRoundedSize(viewport, scale);
  size.SetToMax(gfx::Size(1, 1));
  return size;
}

std::optional<gfx::Point> ViewportPoint(gfx::Size viewport,
                                        const gfx::Rect& image,
                                        gfx::Point point,
                                        bool captured) {
  if (viewport.IsEmpty() || image.IsEmpty() ||
      (!captured && !image.Contains(point))) {
    return std::nullopt;
  }
  int x = std::clamp(point.x(), image.x(), image.right() - 1) - image.x();
  int y = std::clamp(point.y(), image.y(), image.bottom() - 1) - image.y();
  return gfx::Point(x * viewport.width() / image.width(),
                    y * viewport.height() / image.height());
}

}  // namespace gallium
