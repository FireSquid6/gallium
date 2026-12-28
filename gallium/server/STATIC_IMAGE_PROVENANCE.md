# Static JPEG display grants

Gallium trusts Chromium's native Blink and cc code to attest a real selected
resource, generator version, sampled rectangle and complete ordered root capture.
Page script and wire peers are untrusted. A compromised renderer is **not**
covered. This is a permission to display a bounded rendition, not to read an
opaque response, untaint a canvas, or extract a backing image. The separate
[anonymous retry](IMAGE_RETRY.md) is not needed or enabled by this path.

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
* Only ordinary cross-origin no-CORS image GET, matching initiator, fresh
  opaque HTTP(S) 200 JPEG with known positive length up to 512 KiB. No redirect,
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

## Disclosure boundary

`Encoder::Display` requires the active tree, device scale 1, isolated root
pictures, no slots/video/effects, a completed static CPU JPEG up to 512 per
axis and simple opaque flags. Integer 1:1 samples have LOD zero; a crop or
exact 2:1 reduction requires strict source constraint. As in SkCanvas's
`clean_sampling_for_constraint`, strict sampling uses the filter without
mipmaps. No other scale, anisotropy or cubic. Decode scratch is charged before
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
**Any** unknown command, including text paths anywhere in any layer, declines
all such grants in that capture. Denial restores `protected-image` and removes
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
cross-document cache, no-store, redirect and occlusion denial.
