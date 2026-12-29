# Static image display grants

Gallium trusts Chromium's native Blink and cc code to attest a real selected
resource, generator version, sampled rectangle and complete ordered root capture.
Page script and wire peers are untrusted. A compromised renderer is **not**
covered. This is a permission to display a bounded rendition, not to read an
opaque response, untaint a canvas, or extract a backing image. The separate
[anonymous retry](IMAGE_RETRY.md) is not needed or enabled by this path.

## Readable static images

The browser observes the original image GET through the same document factory
as opaque images. Require a same-origin `basic` response or a cross-origin
anonymous CORS request with `same-origin` credentials mode and a `cors`
response without credentials. Require fresh network 200, explicit MIME and
length (PNG/JPEG/WebP, 1–4194304 bytes), no redirect, service worker, cache
response, revalidation, range or encoding, and successful completion with
matching encoded and decoded lengths. No-store is allowed for these readable
responses. The browser never reads the body. Data/blob URLs and the separate
opt-in retry generator cannot supply this approval.

`ImagePainter::ObserveReadable` checks the selected HTML, simple CSS background
or SVG bitmap against the document fetcher's exact `ImageResource` content,
not merely the URL. A previously completed resource can be reused only with
its own live receipt in that document. The local marker retains the generator
and frame key, document, request ID, encoded size and source/destination.
`Encoder::Image` checks the active op against this generator's owned metadata
and key, not just its size or stable image ID. Require a stable native frame
key across decode, integer source and destination, normal opaque
paint, and strict sampling for a subrect. Extract the native premultiplied
subset **before** scaling; strict crops clamp without mipmaps, full draws
use the existing replay filter. `PackRendition` emits the draw's output size,
not the backing resolution. Only a single asset is processed; no page raster.

`DisplayDraw` carries a nonnegative request ID, byte count and typed input.
Browser admission joins all three to the current ledger. A duplicate request
or ledger destruction revokes the receipt even for queued chunks. The browser
rechecks revocation before handoff. Browser admission requires a stamp for every
static op, bounded original dimensions/crop, identical output and replay size,
and the current primary document and surface with no child slots, scroll band
or video. The ordered proof below also handles integral clipping and up to 32
intersecting solid rectangles on this path. Subtract opaque coverage, retain
one translucent SrcOver contribution, and reject ambiguous intersections,
including groups, rounded clips and nontranslation transforms. A clipped or
partially covered rendition keeps its draw dimensions with transparent black
padding. Nearest 1:1 replay cannot sample that padding into adjacent pixels.
Fully hidden or unproved draws get no asset. Only after this walk are final
content hashes and source-version/crop chains eligible for publication.
Opaque JPEG/WebP grants retain the stricter requirements below.

## Resource and draw

* `BrowserClient::WillCreateURLLoaderFactory` attaches `image_load.cc` to the
  Network Service's outer document subresource factory. It passes through the
  original loader and body pipe without reading, replacing or fetching bytes.
  The factory's origin, local frame token and page UKM ID (the **next** page ID
  during commit, not the RFH's previous document) scope a UI-only ledger shared
  by clones. The renderer process's network request ID from `ResourceRequestSender`
  is the same ID exposed by `ResourceResponse::RequestId`. It is not a URL,
  inspector ID or capability. Duplicate IDs poison the entry. No entry beyond
  256 candidates per page. The last factory/response releases the ledger.
* For opaque draws only: ordinary cross-origin no-CORS image GET, matching initiator, fresh
  opaque HTTP(S) 200 JPEG or WebP with known positive length up to 512 KiB.
  The ledger checks the completed MIME kind as well as the byte count against
  the native decoder type in the browser-only draw stamp. No redirect,
  range, validation, SW, prefetch, HTTP cache, private/no-store or encoded
  transport. Require terminal network success and equal encoded/decoded lengths
  **before forwarding completion** to Blink. This orders the join without an
  out-of-band notification race. A document-local reuse of the same completed
  resource can match; an unobserved cached version cannot.
* `ImagePainter::StaticDraw` binds a unique empty hint on the fresh HTML image
  op, including selected `srcset`/`picture`. The CSS fast bottom-layer path
  binds only a single fetched no-repeat background, matching owner, box,
  actual bitmap, selected one-tile source and destination. Both check root
  properties, current resource/content, response, orientation and generator.
  The marker is not an authorized retry image. Its bounded cc side table (4096
  entries) owns no pixels or DOM pointers. A cached op retains its marker;
  destruction erases it and paint serialization does not carry it. The encoder
  checks the resulting `DrawImageRectOp`, exact src/dst, frame key and current
  document on every export. Readback restrictions remain set.
* WebP is HTML-only, not a CSS sprite or generic format fallback. Require
  `image/webp` and the current generator's `kWEBP` metadata, complete static
  single frame, no animation, default orientation and no density adjustment.
  The layout box may have a fractional origin but must have integral size.
  Require a single tight, non-rounded rectangular clip directly under the root
  in root transform space: its precise rect contains the whole physical box
  and its paint rect contains the whole snapped draw. Neither proof replaces
  the other. The final replay also has to pass browser visibility checks.

## Disclosure boundary

`Encoder::Display` requires the active tree, device scale 1, isolated root
pictures, no slots/video/effects on the candidate, a completed static CPU
image up to 512 per axis and simple opaque flags. JPEG integer 1:1 samples
have LOD zero; a crop or exact 2:1 reduction requires strict source constraint.
WebP requires the entire source, both axes strictly between 1:1 and 2:1
reduction, aspect preserved to half a pixel on the shorter axis, and exactly
strict linear sampling with linear mipmaps. No other scale, anisotropy or cubic.
`SkCanvas::clean_sampling_for_constraint` removes mipmaps for strict sampling;
`SkPixmap::scalePixels` uses the resulting linear filter, clamped to the
source with the same rect-to-rect map in output-local coordinates. Integer
translations preserve pixel centers. There are no adjacent sprite pixels,
partial output pixels or additional client-side reductions. This proves the
Gallium rendition of the native op, not equivalence to a GPU mip cache.
Decode scratch is charged before
decode (2 MiB cumulative per capture, 32 candidates). Check full alpha, extract
the subset, then use `PackRendition` to encode only the tightly packed displayed
RGBA. The existing static draw and transport budgets still apply. A candidate
window containing a rendition must be re-encoded as viewport-only paint.

`PaintStamp.draws` is browser-only, indexed into the full ordered paint. After
normal process, surface and document admission, `Frame::AdmitDraws` requires the
active primary frame, matching browser load and byte count, bounded crop, output
size and exact full-asset replay op. `Visible` intersects the viewport, layer
clip/bounds and saved rectangular clips under integer translations. It refuses
partial coverage and any later potentially overlapping draw, even transparent.
Only validated paint is walked. Earlier path, shape and shadow draws do not
change state. An earlier path clip or group invalidates the candidate's clip
until a matching restore. A candidate cannot be inside a group or path clip.
Each layer begins with a fresh viewport scissor intersected with its device
clip and translated local bounds, just as in `Layer::Paint`. Later intersect
or difference path clips are ignored (never used to prove disjointness).
Once an integral device clip is disjoint, nested transforms and clips cannot
expand it; restore reinstates the saved proof. Otherwise require integer
translations and separate the entire later path control hull, including text
origin and positive-weight conics, from the footprint inflated by two pixels
for rounding and AA. Butt/miter strokes of width one or three with limit
four add four times the full width. A later missing-glyph placeholder is a
solid fractional rect in `snapshot.cc`; separate it with the same two-pixel
margin. A linear gradient oval requires an already disjoint device scissor,
not a bound inferred from the gradient or its local matrix.

The only admitted later shadow uses normal sigma **exactly one** under
translation. CPU `SkCanvas::drawPath` on the replay bitmap uses the path
control bounds outset by half a pixel and rounded out (`SkDraw.cpp`).
`SkBlurMaskFilterImpl::filterMask` calls `SkBlurMask::BoxBlur`; at unit sigma
`SkMaskBlurFilter::blur` takes `small_blur`, whose destination expands by
at most four pixels per side. `BlurRect` uses `ceil(6*sigma)/2` = three;
nine-patch stretching keeps the outer mask bounds. Add four pixels to the
existing rounding/AA margin. This is a finite raster allocation bound, not
a Gaussian tail estimate. Recheck it if Skia or the CPU replay path changes.

A later SrcOver saveLayer starts transparent. Its draws must independently
pass the same disjointness checks. DstIn can clear even outside its source,
so it is allowed only **inside** such a later group: it can remove group
pixels but cannot add any or reach the underlying destination. Restoring the
outer SrcOver therefore leaves the selected pixels unchanged. Group state
cannot cross a layer boundary. Other later shadows, filters, unknown state or
unproved overlap denies the grant. Denial restores `protected-image` and removes
unreferenced bodies before composition. Unsupported proofs fail closed.

The browser pins request, content version and crop in addition to host,
document and surface. Protocol 14 sees only ordinary pending hashes and
attachment-local tokens. Existing publication, live-source, role, reset,
navigation and write fences apply; a stale token cannot fetch an old image.
No display grant is a guarantee against copying pixels already handed off.

Run `ImagePainterSimTest.*` in `blink_unittests`, the Gallium server suites,
and `python3 -B gallium/server/static_image_test.py BRIDGE BUILD_ID` (Pillow)
with an isolated server and bridge on the same host. The live probe checks
selected pixels against independently decoded JPEGs, a hidden sprite half,
2x picture selection, canvas SecurityErrors, demand/reset/replacement and
cross-document cache, no-store, redirect and occlusion denial. It also checks
an opaque WebP thumbnail, wrong MIME, clipping, distortion and animation.
