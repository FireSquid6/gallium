// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/inspector.h"

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/string_util.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace gallium {
namespace {

// Visit only light-DOM elements. Never serialize subtrees, text, attributes
// other than id/class, form values, child documents or page objects.
constexpr char16_t kSnapshot[] =
    uR"JS((() => {
  const rows = [];
  // Named form controls can shadow even built-in traversal properties.
  const getter = (proto, name) => Object.getOwnPropertyDescriptor(proto, name).get;
  const first = getter(Element.prototype, 'firstElementChild');
  const next = getter(Element.prototype, 'nextElementSibling');
  const parent = getter(Node.prototype, 'parentElement');
  const tag = getter(Element.prototype, 'localName');
  const attr = Element.prototype.getAttribute;
  let node = getter(Document.prototype, 'documentElement').call(document), depth = 0;
  while (node && rows.length < 128) {
    const id = (attr.call(node, 'id') || '').slice(0, 48);
    const cls = (attr.call(node, 'class') || '').slice(0, 64).trim();
    rows.push(('  '.repeat(depth) + tag.call(node).slice(0, 32) +
      (id ? '#' + id : '') + (cls ? '.' + cls.replace(/\s+/g, '.') : ''))
      .replace(/[\x00-\x1f\x7f-\x9f\u2028-\u202e\u2066-\u2069]/g, '?'));
    if (depth < 16 && first.call(node)) {
      node = first.call(node);
      ++depth;
    } else {
      while (node && !next.call(node)) {
        node = parent.call(node);
        --depth;
      }
      if (node) node = next.call(node);
    }
  }
  return rows;
})())JS";

}  // namespace

Inspector::Inspector(content::RenderFrameHost& frame,
                     base::RepeatingCallback<bool()> valid,
                     base::OnceClosure close)
    : document_(frame.GetWeakDocumentPtr()),
      valid_(std::move(valid)),
      close_(std::move(close)) {}

Inspector::~Inspector() {
  if (host_) {
    host_->DetachClient(this);
  }
}

bool Inspector::MayAttachToURL(const GURL& url, bool webui) {
  auto* frame = document_.AsRenderFrameHostIfValid();
  return !webui && frame && url.SchemeIsHTTPOrHTTPS() &&
         url == frame->GetLastCommittedURL();
}

bool Inspector::MayAttachToRenderFrameHost(content::RenderFrameHost* frame) {
  return frame && document_.AsRenderFrameHostIfValid() == frame &&
         frame->IsInPrimaryMainFrame() && !frame->GetWebUI() &&
         MayAttachToURL(frame->GetLastCommittedURL(), false);
}

bool Inspector::MayAttachToWorker(Host*) {
  return false;
}
bool Inspector::IsTrusted() {
  return false;
}
bool Inspector::MayReadLocalFiles() {
  return false;
}
bool Inspector::MayWriteLocalFiles() {
  return false;
}
bool Inspector::AllowUnsafeOperations() {
  return false;
}

bool Inspector::Start() {
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!MayAttachToRenderFrameHost(frame)) {
    return false;
  }
  auto host =
      Host::GetOrCreateFor(content::WebContents::FromRenderFrameHost(frame));
  if (!host || host->GetType() != Host::kTypePage ||
      !host->AttachClient(this)) {
    return false;
  }
  host_ = host;
  constexpr std::string_view enable = R"({"id":1,"method":"Runtime.enable"})";
  host->DispatchProtocolMessage(this, base::as_byte_span(enable));
  return true;
}

void Inspector::AgentHostClosed(Host*) {
  host_.reset();
  Fail();
}

void Inspector::Fail() {
  // Detaching synchronously inside a DevTools dispatch can delete its session.
  if (close_) {
    weak_.InvalidateWeakPtrs();
    shutdown_.Start(FROM_HERE, base::TimeDelta(), std::move(close_));
  }
}

void Inspector::DispatchProtocolMessage(Host* host,
                                        base::span<const uint8_t> bytes) {
  if (!close_ || host != host_.get()) {
    return;
  }
  auto now = base::TimeTicks::Now();
  if (now - interval_ >= base::Seconds(1)) {
    interval_ = now;
    events_ = 0;
  }
  if (++events_ > 256 || bytes.size() > 32768 ||
      bytes.size() > remaining_bytes_) {
    Fail();
    return;
  }
  remaining_bytes_ -= bytes.size();
  auto message = base::JSONReader::ReadDict(base::as_string_view(bytes),
                                            base::JSON_PARSE_RFC, 16);
  if (!message || message->contains("sessionId")) {
    return;
  }
  // Runtime reports existing contexts and replays old logs *before* the ack.
  if (message->FindInt("id") == 1) {
    if (enabled_ || !message->FindDict("result")) {
      Fail();
      return;
    }
    enabled_ = true;
    ReadDOM();
    return;
  }
  auto* method = message->FindString("method");
  auto* params = message->FindDict("params");
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!method || !params || !frame) {
    return;
  }
  if (*method == "Runtime.executionContextCreated" && !enabled_) {
    auto* id = params->FindStringByDottedPath("context.auxData.frameId");
    if (id && *id == frame->GetDevToolsFrameToken().ToString() &&
        params->FindBoolByDottedPath("context.auxData.isDefault") == true) {
      context_ = params->FindIntByDottedPath("context.id").value_or(0);
    }
    return;
  }
  if (*method == "Runtime.executionContextsCleared" ||
      (*method == "Runtime.executionContextDestroyed" &&
       params->FindInt("executionContextId") == context_)) {
    context_ = 0;
  }
  if (!enabled_ || context_ <= 0 || *method != "Runtime.consoleAPICalled" ||
      params->FindInt("executionContextId") != context_ || !valid_.Run()) {
    return;
  }
  auto* type = params->FindString("type");
  auto* args = params->FindList("args");
  if (!type ||
      (*type != "log" && *type != "info" && *type != "warning" &&
       *type != "error" && *type != "debug") ||
      !args) {
    return;
  }
  std::string line = *type + ":";
  for (const auto& arg : *args) {
    auto* value = arg.is_dict() ? arg.GetDict().FindString("value") : nullptr;
    if (!value || line.size() >= 512) {
      continue;
    }
    line += " " + value->substr(0, 512);
  }
  if (line.size() == type->size() + 1) {
    return;
  }
  std::string bounded;
  base::TruncateUTF8ToByteSize(line, 512, &bounded);
  std::replace_if(
      bounded.begin(), bounded.end(),
      [](unsigned char c) { return c < 32 || c == 127; }, ' ');
  if (lines_.size() == 64) {
    lines_.pop_front();
  }
  lines_.push_back(std::move(bounded));
}

void Inspector::Snapshot(
    base::OnceCallback<void(base::ListValue, base::ListValue)> reply) {
  if (close_ && !reply_) {
    reply_ = std::move(reply);
    ReadDOM();
  }
}

void Inspector::ReadDOM() {
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (reply_ && enabled_ && frame && valid_.Run()) {
    frame->ExecuteJavaScriptInIsolatedWorld(
        kSnapshot, base::BindOnce(&Inspector::Received, weak_.GetWeakPtr()),
        kInspectorWorld);
  }
}

void Inspector::Received(base::Value value) {
  auto* rows = value.GetIfList();
  if (!rows || rows->size() > 128 || !valid_.Run()) {
    Fail();
    return;
  }
  for (const auto& row : *rows) {
    if (!row.is_string() || row.GetString().size() > 768 ||
        row.GetString().find_first_of("\r\n\0", 0, 3) != std::string::npos) {
      Fail();
      return;
    }
  }
  base::ListValue lines;
  for (const auto& line : lines_) {
    lines.Append(line);
  }
  std::move(reply_).Run(std::move(*rows), std::move(lines));
}

}  // namespace gallium
