// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FETCH_SEGMENT_BODY_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FETCH_SEGMENT_BODY_H_

#include "base/containers/heap_array.h"
#include "base/unguessable_token.h"
#include "third_party/blink/renderer/core/core_export.h"

namespace blink {
class BodyStreamBuffer;
class DOMArrayBuffer;
class ExecutionContext;
class ScriptPromiseResolverBase;

// Candidate only. The browser independently checks the terminal receipt.
struct SegmentBody {
  base::UnguessableToken frame;
  base::UnguessableToken document;
  int request = -1;
  base::HeapArray<uint8_t> snapshot;
};
void TrackSegmentBody(ExecutionContext*, BodyStreamBuffer*, int, int64_t);
void BeginSegmentRead(BodyStreamBuffer*, ScriptPromiseResolverBase*);
void FinishSegmentRead(ScriptPromiseResolverBase*, DOMArrayBuffer*);
CORE_EXPORT SegmentBody TakeSegmentBody(ExecutionContext*, DOMArrayBuffer*);
}  // namespace blink
#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FETCH_SEGMENT_BODY_H_
