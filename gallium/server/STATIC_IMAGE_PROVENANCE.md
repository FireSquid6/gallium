# Static image provenance: Blink observation only

`ImagePainter::PaintReplaced` can take a synchronous `DrawVisitor`. **No
production visitor is installed.** This adds no permission, decoding, delivery,
network request or client-visible state. The original is still denied. The
separate [anonymous retry](IMAGE_RETRY.md) keeps its own URL policy and only
uses a different CORS-authorized response.

## What the visitor gets

`ImagePainter::StaticDraw` borrows the current document, local frame, HTML
image, concrete `ImageResource` and *that recording's* `DrawImageRectOp`. Its
constructor is private; it is neither copyable nor heap allocated. It is valid
only during the call. Do not retain pointers, run script, post work or use
this observation as a capability. A future consumer could compare the current
frame/document tokens, loader identity, image frame key and exact `src`, `dst`
and sampling here. It must decline if it cannot independently bind that exact
draw and version to an authorized presentation. There is no lookup by image,
URL, digest, generator, resource ID or op contents.

The observation is made **after** Blink has selected the frame, adjusted the
source and applied draw flags. `DrawingRecorder` calls its optional stack
observer before appending the fresh record. Earlier in `ImagePainter` the
actual op does not yet exist; later a cached, cloned or replayed list no
longer establishes the owning HTML draw. No attribute is added to paint flags,
`PaintImage`, the retry hint, the display item, serialization or IPC. Caches
and display lists carry only their original restrictions. On a cache hit
there is no event. Each new record is checked from scratch, so a source,
geometry or document change cannot carry an old observation forward.

Scope is deliberately small: connected outermost foreground `<img>` including
its selected `srcset` candidate, primary non-generated layout, current matching
fetcher resource/content and ordinary opaque HTTP(S) image response. Only a
complete single-frame JPEG (both MIME and generator metadata), at most 512 KiB
encoded, 512 per axis, four bytes per pixel, no gainmap or orientation change.
The generator-owned metadata identity and frame key must match Blink's live
bitmap. A readback denial or opaque response alone proves nothing. No GPU,
record, retry substitution, canvas, fallback, animated image or child frame
qualifies. Only one whole-source integer 1:1 draw with strict sampling, simple
flags and root content properties (or its own exact rectangular overflow clip)
inside the local layout viewport and cull rect is considered. This does not
prove alpha, final output scale, viewport intersection after composition or
absence of occlusion.

## Still missing — fail closed

* The browser does not attest that this exact response instance, partition,
  document and decoded version belong together. Renderer assertions, including
  this callback, do not establish that binding.
* The browser/compositor does not attest that this precise draw survives layer
  selection, clipping, effects, scroll, occlusion and surface replacement in
  the active view. Recording is earlier than presentation. A future grant
  would need independent current evidence, explicit policy, bounded rendition
  and revocation through the last write. No such grant exists here.
* CSS needs a separate producer at the background fill-layer paint site, not
  URL matching against an `<img>`. Bind the resolved `StyleFetchedImage` /
  image-set candidate, owning box and specific layer to its fresh single op;
  reject repetition, tiling, shaders, masks, generated content, multiple layers
  and ambiguous clipping. Scaled and partial draws are separate work.

Run `out/Gallium/blink_unittests --gtest_filter='ImagePainterSimTest.*'` for
mocked native paint and `gallium/server/image_retry_test.py` in both modes on a
disposable sandboxed server for the separate retry and page taint checks.
