// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fetch/segment_body.h"

#include <algorithm>
#include <array>

#include "base/no_destructor.h"
#include "base/time/time.h"
#include "cc/trees/layer_tree_export.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/fetch/body_stream_buffer.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/platform/crypto.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"

namespace blink {
namespace {
struct Candidate {
  WeakPersistent<BodyStreamBuffer> stream;
  WeakPersistent<ScriptPromiseResolverBase> reader;
  WeakPersistent<DOMArrayBuffer> buffer;
  base::TimeTicks expires;
  base::UnguessableToken document;
  int request = -1;
  size_t bytes = 0;
  DigestValue digest;
};

// One main-thread table so a wrong-document attempt also spends the handle.
auto& Candidates() {
  DCHECK(IsMainThread());
  static base::NoDestructor<std::array<Candidate, 64>> entries;
  return *entries;
}

Document* Current(ExecutionContext* context) {
  auto* window = DynamicTo<LocalDOMWindow>(context);
  if (!window || !window->GetFrame() ||
      !window->GetFrame()->IsOutermostMainFrame() ||
      !window->document()->IsActive()) {
    return nullptr;
  }
  return window->document();
}
}  // namespace

void TrackSegmentBody(ExecutionContext* context,
                      BodyStreamBuffer* stream,
                      int request,
                      int64_t bytes) {
  if (!IsMainThread() || !cc::GetLayerTreeExport() || !stream || request < 0 ||
      bytes <= 0 || bytes > 4 * 1024 * 1024) {
    return;
  }
  auto* document = Current(context);
  if (!document) {
    return;
  }
  const auto now = base::TimeTicks::Now();
  for (auto& entry : Candidates()) {
    if (now < entry.expires && (entry.stream || entry.reader || entry.buffer)) {
      continue;
    }
    entry = {};
    entry.stream = stream;
    entry.document = document->Token().value();
    entry.request = request;
    entry.bytes = bytes;
    entry.expires = now + base::Minutes(1);
    return;
  }
}

void BeginSegmentRead(BodyStreamBuffer* stream,
                      ScriptPromiseResolverBase* reader) {
  if (!IsMainThread() || !cc::GetLayerTreeExport() || !stream) {
    return;
  }
  for (auto& entry : Candidates()) {
    if (entry.stream != stream) {
      continue;
    }
    entry.stream.Clear();
    entry.reader = reader;  // Exposing the stream to script spends it instead.
    return;
  }
}

void FinishSegmentRead(ScriptPromiseResolverBase* reader,
                       DOMArrayBuffer* buffer) {
  if (!IsMainThread() || !cc::GetLayerTreeExport()) {
    return;
  }
  for (auto& entry : Candidates()) {
    if (entry.reader != reader) {
      continue;
    }
    entry.reader.Clear();
    auto* document = Current(reader->GetExecutionContext());
    if (document && document->Token().value() == entry.document &&
        base::TimeTicks::Now() < entry.expires && !buffer->IsDetached() &&
        !buffer->IsResizableByUserJavaScript() &&
        buffer->ByteLength() == entry.bytes &&
        ComputeDigest(HashAlgorithm::kSha256, buffer->ByteSpan(),
                      entry.digest)) {
      entry.buffer = buffer;
    }
    return;
  }
}

SegmentBody TakeSegmentBody(ExecutionContext* context, DOMArrayBuffer* buffer) {
  if (!IsMainThread() || !cc::GetLayerTreeExport() || !buffer) {
    return {};
  }
  for (auto& entry : Candidates()) {
    if (entry.buffer != buffer) {
      continue;
    }
    entry.buffer.Clear();
    auto* document = Current(context);
    if (!document || document->Token().value() != entry.document ||
        base::TimeTicks::Now() >= entry.expires || buffer->IsDetached() ||
        buffer->IsResizableByUserJavaScript() ||
        buffer->ByteLength() != entry.bytes) {
      return {};
    }
    auto snapshot = base::HeapArray<uint8_t>::CopiedFrom(buffer->ByteSpan());
    DigestValue digest;
    if (!ComputeDigest(HashAlgorithm::kSha256, snapshot.as_span(), digest) ||
        digest != entry.digest) {
      return {};
    }
    return {document->GetFrame()->GetLocalFrameToken().value(), entry.document,
            entry.request, std::move(snapshot)};
  }
  return {};
}
}  // namespace blink
