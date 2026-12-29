# Session and snapshot handoff

Depend on `//gallium/protocol` and include `gallium/protocol/session.h`.
Run blocking calls off the UI and browser threads. After selection, one reader
and one writer may run concurrently on a duplex stream.
`SessionStream` owns transport policy: handle short writes, interruption,
cancellation and process diagnostics there. Return zero from `Read` on EOF or
failure; `Write` must send all bytes before returning true. Keep the stream
alive longer than its endpoint. No directory lock is held during I/O.

* Picker: construct `gallium::SessionClient client(stream, gallium::SessionBuildId())`.
  Call `Handshake()` first. `List()` returns names in creation order or an error.
  `Create(name)` only creates; call `Select(name)` explicitly, including after
  creation. Keep the connection alive after selection. Do not retry a create
  automatically if the reply was lost; list again on a new connection.
  Retain `reconnect_id()` in memory after selection. To reconnect, handshake
  a fresh connection and call `Resume(id)` instead of selecting by name.
  On `kNotFound`, stop retrying: the session, server or reconnect record
  is gone. Never automatically create or select a replacement.
* Server: share one `gallium::SessionDirectory` across connections. Construct a
  fresh `gallium::SessionServer server(stream, gallium::SessionBuildId())` for
  each. Loop on `server.ServeOne(directory) == gallium::SessionStatus::kOk`
  until `!server.selected().empty()`.
  `server.selected()` is empty until successful selection and belongs to this
  connection only. `selected_id()` captures a nonzero session ID under the
  directory lock. Use `Contains(id)` and `Destroy(id)` rather than the name:
  recreating a name allocates a new ID. Closing a connection keeps the session.
  After selection, use `reconnect_id()` and `generation()` with `Current`
  before dispatch, `Remember` on view changes and `Release` when streaming
  ends. `ServeOne` handles release if the selection reply fails. Resume
  immediately supersedes the previous generation, even before disconnect.
  If `resumed()`, restore `resume_view()` as an observer with a fresh render
  baseline; show the tab list if that view is gone. No claims or input persist.
* Close on `kProtocolError`, `kIncompatible` or `kDisconnected`. The first is
  malformed/unexpected traffic, the second requires a matching build, and the
  third requires the adapter's child exit status/diagnostics to distinguish
  SSH failure from an absent bridge or stopped service. Do not infer a stopped
  service from EOF. Other client errors are recoverable without a new connection.

## Wire limits

One outstanding request, one reply. Each frame starts with a two-byte unsigned
big-endian body length (1–32768), checked before allocation. Fields are UTF-8,
separated by a single tab, with no trailing delimiter or line ending. Names are
unique by bytes, 1–128 bytes, no ASCII controls, DEL or surrounding ASCII
whitespace. At most 128 names; the complete list fits in one frame.

| Request (tab-separated fields) | Reply |
| --- | --- |
| `hello`, `gallium/15`, build ID | `ready`, `gallium/15`, same ID; or `incompatible` then close |
| `list` | `names` followed by zero or more name fields |
| `create`, name | `created`, `exists` or `full` |
| `select`, name | `selected`, reconnect ID; or `missing` or `full` |
| `resume`, reconnect ID | `selected`, same reconnect ID; or `missing` |

Reconnect IDs are opaque, 32 lowercase hex characters. The server retains
up to 256 attachment records in memory. Released records expire after ten
minutes and are evicted oldest first under pressure. If all records are live,
new selections return `full`. Destroying a session invalidates all its IDs;
restarting the server invalidates every ID.

The hello envelope stays stable across version bumps. No session operation is
accepted before a match. Compatibility is not authentication; that belongs to
OpenSSH.

After `selected`, each `SendSnapshot(json)` emits a normal `snapshot` tag
frame followed by a four-byte unsigned big-endian length (1–2097152) and that
many bytes of JSON. `ReadSnapshot()` bounds the length before allocating and
sends no framing acknowledgment. Client `SendCommand(json)` → server `ReadCommand()`
uses just a four-byte unsigned big-endian length (1–131072) and that many bytes
of JSON. Framing is independent of JSON validation. Close on framing failure.

On a readable socket the server handles one command, then up to seven more
complete commands already queued in a single 4 KiB nonblocking peek, in wire
order and under the same deadline. It then gives pending paint and eligible
image delivery their turn even under continuous input. This avoids paying for
one large paint between every queued key or pointer event. It does not preempt
a snapshot already being written or bound latency through SSH buffers.

## Browser messages

Payloads carry `view`, a positive integer identifying the selected tab, or
zero for the tab list. List state has the current `tabs` (possibly empty),
empty URL and title, and all flags false. The terminal `{"kind":"sessionDestroyed"}` has no view
and precedes EOF; return to the picker instead of reporting connection loss.
Server `kind: "state"` precedes rendering on selection and contains `url`
(≤16 KiB), `title` (≤4 KiB), `back`, `forward`, `loading`, `control` (booleans),
`claim` (positive integer for the controller, zero for observers and empty
sessions), and `tabs` (up to 32 distinct `{view,title,claimed}` entries
including the selection when nonzero). `claimed` is true while any attachment controls
that tab; a release does not promote existing observers.
A changed view clears displayed content and the render baseline. Only server
state determines control. A `kind: "clipboard"` response echoes the positive
`intent` from an explicit copy/cut and returns `text` (plain UTF-8 ≤64 KiB).
The client ignores stale intents, including after blur, tab or control change.

Commands use `op` plus the following fields, in addition to `view`. Except
for `newTab`, `destroySession`, `selectTab`, `reset`, `need`, `imageAck`, `audioAck` and `takeover`, every
command also carries the current `claim`. Check ownership, view and claim at
dispatch. Drop stale commands even if the same attachment regains control.

* `newTab` (open and select `about:blank` for the sender), `destroySession`
  (explicitly confirmed by the client) work for any attachment, even with
  `view: 0`. `closeTab` requires control of the current tab.
* `takeover` transfers control of the selected view without approval.
* `resize` (`width`, `height`): controller content area in DIPs, each an
  integer in 1–2048. Send on each new claim and content size change.
* `navigate` (`url`), `back`, `forward`, `reload`, `selectTab` (`target`),
  `reset` (request a fresh baseline).
* `copy`/`cut` (`intent`), `paste` (`text`). Same byte limits as above.
* `mouse` (`type` down/move/up, `button` 0/1/2/3 for none/left/middle/right,
  `clicks`, `x`, `y`, `mods`), `wheel` (`x`, `y`, `dx`, `dy`, `mods`).
  Coordinates are integer viewport pixels, wheel positive left/up.
  Protocol 11 optionally adds `epoch,window,seq` to controller wheels only.
  All three are positive integers. `presented` names the actually painted
  authority commit, **not** a local preview. `epoch,window` must match its
  sent grant. `seq` starts at one per epoch, increases by one without wrap,
  at most 16 outstanding. Only unmodified `dx=0`, `0<abs(dy)<=32768`
  while idle qualify. Optional `ahead` is zero or the sign of `-dy`; demand
  is implicit in the wheel, never an arbitrary range or resource request.
  Do not retry. A dropped stale lease grants no input or new privilege.

  A render for the controller only may contain
  `scroll:{epoch,claim,window,y,max,lo,hi,movers:[ID],ack}`. Exact keys,
  integer fields, positive browser epoch/window/claim, one live mover.
  The mover is the final picture clipped to the unchanged viewport `W×H`,
  unit opacity, document bounds `W×(max+H)`, translation `(0,-y)`, over
  uniform opaque backdrops. Complete document-pixel interval `[lo,hi)`
  covers `[y,y+H)`, within `[0,max+H)` and at most `H+2*min(H,512)` high.
  `ack` is zero initially, then the highest contiguous sequenced wheel
  represented by a tagged post-drain export, even without pixel changes.
  Never infer it from commit, source frame or image credit. Geometry-only
  motion may reuse the same window. No record means immediate withdrawal,
  **not** delta inheritance; reset or changed identity needs a fresh epoch.
  Assets and operations still use the existing delta rules and limits,
  including on suffix reuse. Retained decoded operation storage is capped
  at 32 MiB. Connection-level sent-sequence checks belong with the sender.
* `key` (`type` down/up, `vk` Windows key code, DOM `code` and `key`,
  printable `text` or CR on press, `mods`). Modifiers are Blink WebInputEvent
  bits, including held mouse buttons.

### Window management permission

Only the controlling attachment's `state` can contain `windowManagement`:
`{"origin":"https://example.org","token":"…"}`. The origin is the browser's
serialized primary document origin; the token is a fresh 128-bit intent (32
uppercase hex digits). Absence removes the prompt. There is one pending
request per tab. The only response is `op: "permission"` with current `view`,
`claim`, `token` and `action` (`allow`, `deny`, `dismiss`). The browser
rechecks ownership, document and deadline before accepting a decision. No
client-supplied origin, permission type or persistent grant is accepted.

### Read-only inspection

Protocol 13 adds an optional positive `ticket` to controller state for an
eligible current view. A command consists of exactly `op: "inspect"`, `view`,
`claim`, `ticket`, and `action` (`open`, `refresh`, or `close`). The ticket is
a correlation tag, not a credential. The server checks the live attachment,
reconnect generation, controller, claim, selected tab, primary document and
stamped root capture. Open and refresh share a 200 ms minimum interval, with
one delayed request and one DOM read outstanding at most. Close, navigation,
root invalidation, reset, tab change, renderer loss, disconnect and takeover
invalidate the inspection. Both worker and client check queued replies against
the current ticket. An old ticket never reopens a new document.

The reply is exactly `kind: "inspection"`, `view`, `claim`, `ticket`, `dom`
and `console` (256 KiB total). Both lists contain plain UTF-8 strings. DOM is
preorder, at most 128 elements through depth 16, 768 bytes per row. Console is
at most 64 recent lines of 512 bytes each. No extra stream, arbitrary method,
object ID, script, selector or remote node handle is accepted. Selection and
filtering are local. Replies use a single replaceable mailbox slot.

### Small-file exchange

A `kind: "file"` snapshot or `op: "file"` command always includes the
controller's `view`, `claim`, positive request `id` and an `action`. IDs
increase across prompts; they are not capabilities. Only one request per
selected controller is outstanding. Neither direction accepts paths.

* Server `open` (size zero) or `save` (size 1–65536) includes `origin` from
  the primary document and `size`. The client checks the current origin and
  a recent local input before showing its native chooser.
* Client `upload` carries display `name` (1–128 ASCII letters, digits, spaces,
  `_`, `-`, `.`; no leading dot), `size` (0–65536) and `data`. Client `save`
  carries no path or payload. Only then may the server stage the response
  and return `data` with matching `size` and `data`. Either end can `cancel`.
* Each payload is one canonical padded base64 string for exactly `size` bytes,
  at most 87,384 characters. No chunk streams, credits, resume or replay.
  Normal command/snapshot limits apply. Cancellation invalidates outstanding
  work on navigation, control loss, tab switch, disconnect or a two-minute
  request timeout. The client requires its own outstanding save selection
  before publishing anything locally.

## Render stream

`commit` is a strictly increasing positive integer per attachment; gaps are
allowed. `base` names the previous sent commit or is zero for a complete reset.
Selection starts a new stream. On baseline mismatch or manual reset, discard
state, request a fresh snapshot and ignore queued deltas until a reset.
`{"view":V,"commit":N,"error":"unsupported"}` clears the page and baseline; the next
renderable update must reset. `"error":"waiting"` (protocol 12) does the same
for a gap the browser expects: a committed document or resized surface that
has not painted yet. Refused, over-budget or invalid paint, uncertain input
and renderer loss stay `unsupported`. Only the browser issues `waiting`; the
same value in a renderer capture is invalid. The server forces a reset after
either error even if it was coalesced away. Invalid updates close the
connection.

* Every supported update includes `width` and `height` (integers in 1–2048)
  from the captured viewport. Use these for raster and input coordinates,
  not the most recent resize request. Unsupported updates may omit both.
* `order` lists up to 129 unique positive layer IDs back-to-front. Include it
  on reset or when changed. Omitted IDs retire immediately.
* `layers` contains changes keyed by `id`. A new layer needs both `geometry`
  and `ops`; otherwise omitted fields persist. Geometry is `[clipX,clipY,w,h,
  a,b,c,d,e,f,width,height,opacity]`: screen clip, affine transform (including
  scroll), local bounds clip, then group alpha in [0,1]. `ops` replaces the
  paint list. Only alongside `ops` on an existing layer, `suffix:N` appends
  the last N commands of that same layer at `base` to the supplied prefix.
  N must be a positive integer no larger than the old list. The reconstructed
  list must balance save/restore and counts in full against all replay limits.
* `assets` maps lowercase SHA-256 hex IDs of compact `base::WriteJson` values
  to `["image",width,height,base64RGBA]` (unpremultiplied), `["path",verbs]`
  (winding) or `["path",verbs,true]` (even-odd). Verbs are M/L/Q/C/Z plus
  `["K",cx,cy,x,y,weight]` for conics (0 < weight ≤ 128). Send only newly
  referenced assets; keep them while referenced by any live layer. Draw with
  `["image",x,y,w,h,ID]` or `["path",x,y,ARGBhex,ID]` (origin-relative verbs).
  Ordinary generator images append `left,top,right,bottom,alpha,sampling,strict,aa`
  after ID. Source edges are finite, nonempty and contained in the asset;
  alpha is 0–1. Sampling is nearest (0), linear (1), or linear with nearest
  (2) or linear (3) mip levels. Strict crops prevent sampling outside the
  subset and disable mipmaps. `strict` and `aa` are booleans. The short form
  draws the whole image at full opacity with linear filtering. Every draw
  charges the full asset size, including repeated or cropped draws.
  On reset, supply every referenced asset. No page pixel payload exists.
* An authorized player image may use `["video-zlib",w,h,base64]`. Decode
  exactly one independent zlib stream with no trailing bytes into exactly
  `4*w*h` unpremultiplied RGBA bytes (at most 1 MiB, 1024 per axis). The
  compressed bytes must be smaller. Charge the full image size as above.
* The controller's optional `video:L` names the unique live player surface
  (positive cc ID, wire layer `L+1`). Absence retires it. Observers receive
  a gray draw instead of the player image, not just an omitted `video` field.
  Controller changes reset the baseline. A separate
  `{"kind":"audio","view":V,"claim":C,"layer":L,"ticks":T,"pcm":B}`
  uses strictly increasing server monotonic microseconds, not host wall time
  or a seekable file offset. `B` is Base64 interleaved signed 16-bit little-
  endian stereo at 48 kHz, at most 4800 frames. Empty means stop. Return
  `{"op":"audioAck","view":V}` per packet, including discarded packets.
  Four outstanding packets plus one reserved stop slot, independent of
  image credit. Under pressure drop PCM rather than enqueue more. Speaker
  output requires the current claim and a matching successfully rasterized
  layer for video. For standalone audio the controller's render instead has
  `audioPlayer:P` (nonnegative player ID, mutually exclusive with `video`),
  and the packet replaces `layer:L` with `player:P`. This grants no pixels.
  Clear output on reset, unsupported output, layer/player change, loss of control
  or disconnect. Chromium remains the playback clock; late PCM is not replayed
  to catch up after a stall. The client primes at 50 ms, buffers at most
  150 ms, discards relative delays over 150 ms and idles out after 150 ms.
* Eligible static generator images outside masks/filters use `["pending",w,h,T]`
  (ID hashes the **complete** `["static",w,h,base64RGBA]`). Charge dimensions
  immediately. Validate the long draw as usual and paint light gray at the
  same position, clip, alpha and order until verified. Animated images,
  embedded glyphs and authorized media stay inline. A selected readable animation
  frame replaces its predecessor as part of ordinary ordered paint, independent
  of static-image credit. Unsent captures may coalesce; deltas reference the
  last successful baseline, not the skipped frames. Only still-referenced hashes
  survive replay. The client reads and rasterizes one update at a time off the
  UI thread, independently of the command writer. Before a generator exists,
  Blink paints a gray box for a loading `<img>` with reserved space.
* [Static delivery](#static-delivery) is demand-only. Replay the **latest**
  layers when an asset completes. Keep partial and verified data only across
  deltas retaining its reference. Reset, unsupported, selection, claim change
  and disconnect retire it with the baseline. Service input and queued paint
  before another chunk.
* `["rect",x,y,w,h,ARGBhex,aa]` and `["clip",x,y,w,h,aa]` fill and intersect
  respectively, with a mandatory boolean antialias flag.
  `["shape",ID,ARGBhex,style,width,cap,join,miter,blend,aa]` draws a path with
  SkPaint fill/stroke (0/1), cap/join (0–2), width and miter in [0,128].
  `["clipPath",ID,difference,antialias]` uses booleans. `["layer",alpha,blend]`
  saves an isolated group until restore. Blend is SrcOver (3) or DstIn (6);
  only isolated groups also support Multiply (24). `["invert"]` starts an
  isolated SrcOver group with unit opacity and RGB inversion on restore;
  alpha is unchanged. `["luma"]` is valid only inside a DstIn group.
  It saves an isolated unit-opacity SrcOver group and converts
  premultiplied RGB to black with luminance as alpha on restore, using
  SkLumaColorFilter. Neither filter accepts parameters or placeholders.
  `["shadow",ID,ARGBhex,sigma]` draws a filled path with normal blur (0–48).
* `["linear",x,y,w,h,x0,y0,x1,y1,tile,premul,stops,alpha,aa,dither,matrix]`
  fills a rectangle with a linear gradient, SkTileMode 0–3, boolean
  premultiplication and 2–32 sRGB `[offset,r,g,b,a]` stops ordered within
  [0,1] or all `[r,g,b,a]` for implicit spacing. Each component is a float
  in [0,1]. `aa` and `dither` are mandatory booleans.
  `["radial",x,y,w,h,cx,cy,radius,tile,premul,stops,alpha,aa,dither,matrix]`
  uses the same stops for an sRGB circle in shader-local space. Radius is
  1/256–262144; center and translation magnitudes are at most 262144.
  The local affine matrix uses the `matrix` order, with linear coefficients
  and their inverse bounded by 128. `linearOval` and `radialOval` use identical
  fields to fill an inscribed ellipse. Paint alpha (0–1), boolean antialiasing
  and the six-number local affine are mandatory. Endpoints and circles are
  in shader space. Unreduced two-circle gradients remain unsupported.
  `["linearPath",ID,x0,y0,x1,y1,tile,premul,stops,alpha,aa,dither,matrix]` and
  `["radialPath",ID,cx,cy,radius,tile,premul,stops,alpha,aa,dither,matrix]`
  fill a path asset with the corresponding shader-space gradient.
  The same matrix, stop, path verb and asset limits apply. Only plain
  SrcOver oval and path fills outside mask or filtered groups qualify.
* `["protected-image",x,y,w,h]` and `["budget-image",x,y,w,h]` mark static
  images blocked by readback policy or the per-replay byte cap. No bytes are
  transferred for these draws. `["missing-glyph",x,y,w,h]` marks
  nonempty ink bounds without an outline, at the shaped glyph position.
  Only plain, full-alpha SrcOver draws qualify. Protected images may also
  have a contained source crop or enclosing SrcOver opacity groups, never
  a mask. Other placeholders require no enclosing paint group. The client
  draws gray boxes and reports partial rendering while retained.
* `["sweep",x,y,w,h,cx,cy,start,end,tile,premul,stops,1,aa,dither,matrix]` fills an
  opaque SrcOver rectangle with a Skia sweep. Angles are clockwise degrees
  from +X, within ±262144 and exactly one positive turn apart. Preserve the
  shader-local affine (including CSS rotation), SkTileMode 0–2 and boolean
  premultiplication. Use the same float stops as above, all with alpha 1.
  Only unfiltered, unmasked root pictures outside embedded frames,
  opacity groups and paint layers qualify. No gray sweep fallback.
* `["missing-media"]` must be the only op of a root layer. It fills that
  layer's current clipped bounds with light gray and reports partial rendering.
  Only a producer-identified Canvas2D, WebGL or player video layer lacking
  a current eligible snapshot may emit it. No asset, previous pixels, masks,
  filters, nested draws or child-frame use. Aggregate budget overflow still
  rejects the snapshot.
* `["missing-frame",0,0,w,h]` is a browser-generated gray rectangle covering
  one authenticated child slot while its capture is pending, explicitly
  unsupported or valid only outside a nested group (`missing-media`,
  `budget-image` or `missing-glyph` in an otherwise valid leaf). It inherits clips, transforms and SrcOver opacity, never a
  mask or filter. It carries no frame identity or previous paint. The client
  reports partial rendering while the command is retained; a normal ops
  replacement or layer removal clears it.
* Per replay: 8192 ops, 4096 incoming assets, save depth 64, 32768 unique path verbs, 131072
  expanded verbs, 2 MiB deferred static RGBA plus 1 MiB inline RGBA. Each
  sent source (the server shrinks larger static images) is at most 1 MiB and 1024 per axis. Charge the full source on every
  draw, including crops and cache hits, even after deferred completion. Up to eight nested groups and 32 Mi pixels of
  cumulative device clips for groups and shadows. Coordinates within ±262144.

## Static delivery

Protocol 14 uses `asset_wire.h` for both observers and controllers. After a
successful paint, request only referenced misses. Inherit requests across
ordinary deltas, never restart on duplicate demand, and discard unreferenced
entries. No durable cache, hash lookup command or automatic push.

* `assets[H] = ["pending",w,h,T]` retains the content hash H for verification.
  T is `t` followed by 32 lowercase hex digits (fresh random 128 bits per
  grant). Dimensions are positive integers ≤1024, at most 1 MiB RGBA.
* `{"op":"need","view":V,"generation":G,"ids":[T,...]}` requests 1–128
  distinct IDs. G is the successful base-zero commit, retained across deltas.
* `{"kind":"images","view":V,"generation":G,"commit":N,"receipt":R,"chunks":{T:part,...}}`
  carries 1–128 distinct IDs with nonempty canonical base64 parts (complete
  quartets, ≤64 KiB combined). N ≥ G is the current sent commit. R is `r`
  plus 32 lowercase hex digits, independently random for each message.
* `{"op":"imageAck","view":V,"receipt":R}` returns one credit only.

Use positive signed 32-bit counters and exact fields. Parse original JSON
(not a reserialized dictionary) to reject duplicate keys. Cap whole commands
at 8 KiB and whole image messages at 72 KiB including metadata. The enclosing
render still needs its own size, duplicate introduction and draw-budget checks.

Parsing does not authorize delivery. Ignore well-formed stale view/generation
requests and unknown IDs; resolve each survivor only against this attachment's
successfully sent, still authorized live references. Never accept a URL or
source selector. The client must check current view, generation, exact applied
commit, pending token, cumulative encoded length, final padding, decoded RGBA
length and H before use. Discard obsolete data but echo its credit. Match
view and receipt once against the sole outstanding slot on this connection,
even when draining after reset; close on mismatched or unsolicited ACK.

## Build and check

`gallium_build_id` is a shared GN string argument. Empty defaults to `m8-`
plus Chromium's `LAST_CHANGE`, which cannot distinguish uncommitted overlays.
For releases set an explicit unique ID per staged pair (use 1–128 ASCII letters,
digits, dots, hyphens or underscores). In `gn args out/Gallium`, set
`gallium_build_id = "release-001"`, rebuild both binaries and stage the server.
For the negative test change the argument to `"release-002"`, rebuild only the
picker and connect to that still-running server. Expect `kIncompatible` before
listing. Restore the matching ID and rebuild before normal use.

After syncing this directory to the milestone 0 build checkout and making the
unit test target reachable from the root test graph, run in the configured
build environment from `src`:

```sh
gn gen out/Gallium --fail-on-unused-args
autoninja -C out/Gallium -j 8 gallium_protocol_unittests
out/Gallium/gallium_protocol_unittests
```

The tests pump real endpoints in memory with fragmented reads and scripted bad
peers. They need no display, network, SSH child or running service.
