# Gallium R5 integration

The real browser granted a bounded root scroll window. With replies withheld,
the native client displayed new rows outside its original viewport. Its final
settled screenshot and an authoritative reset were pixel-identical. This is
fixture evidence, not a claim about arbitrary sites or latency.

## Independent review of pushed R4

Compared `509851c539f...4bf4b900f7e` and traced the connected paths. The
first app candidate is a pending snapshot, **not clean builder HEAD**.
`~/gallium-build/r5.BMeegHHD/R4-source` merges the last hashes by path from
`r2.AaGM6dJ7/build.Qql94TvR`, `r3.T9E3ueeJ/build.KPrF7A1S` and
`r4.EV0WwZhy/build.5gnRJefb` under `~/gallium-build`. All 56 paths matched
both checkouts (`R4-checkout`, `R4-mirror`); no branch product path missing.
The build uses the pinned `f16280dcfa3b87960a46ddd57f019f0f6a66c683` tools,
initially two jobs, `build_toolchain_link_pool` depth 1, protocol 11.
R4 pending patch SHA-256
`b0d98517dd2bf6a8aee837005abe58441e5bfe4cad7864b30f3a134f78538f4c`,
ID `r4-b0d98517dd2bf6-build.5gnRJefb`. The incomplete `t1n2` was deliberately
interrupted (130; `stop.log`) before mirroring the first correction.

* `LocalFrameView::RunPaintLifecyclePhase` records the local-root document
  token even on denied coverage. An eligible proof intersects viewport and
  document culls, not the cc layer bounds. `RootPicture` checks the actual
  tree including noncontributors. `SelectBand` requires the chosen interval
  to be covered. `EncodeWithFallback` searches the expanded interest, restores
  visible interest and starts a fresh encoder on failure. This does not by
  itself prove that Blink produces an eligible topology.
* `Encoder` emits commands and allowed assets, not a page bitmap. `Publish`
  matches process, surface and document. `Compose` charges a nested child
  before rebuilding without an unavailable leaf. `AllowsHit` blocks the
  resulting slot. The worker diffs against its **sent** state and the client
  revalidates the whole reconstructed scene. `RenderStream` alone owns
  mutable raster state. Its two optional 24 MiB strip allocations are a
  backing-store limit, not an RSS or compositor-cache bound.
* `Presentation::Wheel` queues before preview, sends the last actual paint's
  entire tuple even across a replacement and folds deltas from actual pose.
  `Painted` rejects old revisions, previews and mismatched requested sizes.
  `Connection::NextPage` waits for readability, `BrowserStream::Read` takes
  its writer snapshot before the first frame read. This is a userspace
  boundary, not a kernel arrival timestamp. Only the exact racing write can
  delay an ACK; no I/O under the lock. Image and audio credits bypass the
  discardable user queue and are not wheel ACKs.
* `Tab::Forward` admits behind an unresolved release; `Finish` still requires
  live identity and actual idle before injection. A wheel callback precedes
  generated gestures in `MouseWheelEventQueue::ProcessMouseWheelAck`.
  Neither that callback nor a browser-side gesture-end ACK certifies pose.
  The widget queue drain precedes the forced tagged export. An ambiguous
  cancelled drain reserves that weak widget until identity expiry. Ordinary
  rendering can continue; a late callback cannot revive prediction.
* **Publication finding:** R4's 16-wheel budget is not a bound on all
  compatible publications. A changed y with unchanged paint, mover and
  maximum can publish without advancing `ack`. Seventeen such sends can evict
  the presented tuple before the reader sees any. Also, `RetireWheels` can
  keep ordinary work across a paint-only withdrawal, while `Show` forgets
  debt at the epoch boundary. An evicted same-epoch wheel takes the worker's
  reset path, where `CancelInput` clears unrelated queued ordinary input.
  This is a source trace, not a claim of observed browser scheduling.

## Isolation and test harness

The endpoint is UID-based in `RuntimeDirectory()` and `gallium_bridge.py`.
Minibox's existing listener, profile, bridge and service are excluded, not
isolated by HOME. `unshare -Ur true` failed locally. Use the approved reverse
orientation: private deisslaptop server, isolated minibox adm client, matched
pair staged to laptop. Initial strict SSH preflight via the configured Herdr
route found no laptop runtime, bridge or server, 72 GiB free and working user
namespaces. Plain alias authentication failed; no trust settings changed.

`gate_test.py` under the R5 evidence directory passed on **pipes only**:
framed selection, held replies, independent client traffic, paired release
and wheel, single-step, release, byte equality, EOF and reconnect ID redaction.
The proxy never parses and reserializes frames for forwarding. A batched write
can control ordering, but cannot alone prove a particular asynchronous hit
was still pending at browser dispatch. The live test below also checks the
server's queue and input state.

## Two corrections

1. `WheelFence::CanContinue` now requires identical band **and** frame for
   unfenced continuation. A changed unfenced publication retires sequencing
   instead of consuming more entries in the 17-tuple history. A no-op does
   not. Fenced motion still requires compatible identity, generation, mover
   and range; only the matching tag advances ACK. A production-policy test
   retains a release and 18 ordinary motions across repeated grants. The
   ring and 16 outstanding limit did not grow. This test exercises policy,
   not a promise that 18 identical races occurred on the wire.
2. On the first linked pair `scroll/holds.html` changed history on press.
   At commit 454 (epoch 17), `mousedown` reached Row 2, then `replaceState`
   produced an ungranted reset (455). Views sent the release, but the server
   had cleared the button. No click. The ungranted control did click.
   `DidStartNavigation` now uses the same `RetireLease` as paint withdrawal
   for a same-document change without an active fence. This discards stale
   sequenced work, not ordinary commands, hits or holds. Active drains and
   cross-document cancellation are unchanged. `prefetch_test.py` reproduces
   the press, waits for `#press1` and requires the resulting click. The old
   run stalled there (`runtime.IVauzbJs/hold-red.log`, guard exit 124); the
   new one passed, as did the separate Views journey.

## Exact builds

Paths below are relative to `~/gallium-build/r5.BMeegHHD` on minibox-one.
Both were pending snapshots from the task checkout at
`4bf4b900f7e13e31778668b09480b79a8e8de224`, not builds of a docs commit.

* `build.SwmCuzVB`, `r5-3b604ce99d1e47-build.SwmCuzVB`, patch SHA-256
  `3b604ce99d1e476e70ba1e69e8337dd96c87e28a5a4f4c4af09bf5a75a589114`.
  Native `t1n4` passed. Two-job `t1n5` stopped intentionally (130, 13,254
  steps, `slow.stop`); after compiler exit the same inputs resumed at six
  jobs. `t1nk` finished 903 steps in 13m57.80s; retained samples showed at
  least 6.7 GiB available. See `fast/{phase1,apps.*,resource.samples}`.
  Client `05a726276501f6fbc1c84771c19fb23cbe25d4a77794f53fcc25c138d8b3b444`,
  server `66f0930f2bc5f7f7af74dfcac8d382b253e31edd14f281198b7f37603db1ffd8`.
  Only `runtime.IVauzbJs` used these. Its passes do not substitute for the
  following repeat on the corrected pair.
* **Final** `build.j2jZ02Wg`, ID `r5-5a10eda8fc9fd0-build.j2jZ02Wg`,
  `pending.patch` SHA-256
  `5a10eda8fc9fd0c9d75f7134fd610d13bea06a13ace724f253a06b494f28154c`.
  See `pass2.sh`, `provenance`, `SOURCE_SHA256SUMS` (59 combined paths),
  `args.gn`, `pool`, `gn.log`, `SHA256SUMS`, `object.sha256`, `apps.sh`,
  `apps.status` (0), `apps.sha256`. `t1nt` verified GN and compiled actual
  export, tabs, compose and server_main objects. `t1nv` linked both apps in
  29.63s warm. Siso queued both at 8.99s; `link-timings` records **serial**
  server 9465–20991 ms then client 20994–29094 ms. Sampled 7.9 GiB available.
  No swap, mount or system policy changes.
  Client `c2d243afd177fff09faa476065012415867bb1b4f1eee8905ce53cbb1f5ac57e`,
  server `d7d6a47ecc545c0cc416fa373d329a835d01b6eac28b81f511a1c7a262c16e4e`.

From the pinned builder source with [build setup](GALLIUM_BUILD.md), verified
mirror, fresh ID, `concurrent_links = 1` and `out=out/Gallium`:

```bash
export GOMAXPROCS=6
gn gen "$out" --threads=2 --fail-on-unused-args
gn check "$out" '//gallium/*' --threads=2
autoninja -C "$out" -j 6 gallium_{client,server,protocol}_unittests
for s in client server protocol; do
  "$out/gallium_${s}_unittests" --test-launcher-jobs=2
done
/usr/bin/python3 -B gallium/server/bridge_test.py -v
autoninja -C "$out" -j 6 gallium
```

Both runs passed **85 client, 36 server, 18 protocol, 5 bridge**. The
malformed payload, pre-narrowing, metadata, raster equivalence, exact ACK
read/write races and bounded optional-strip refusal tests are native checks.
They are not evidence that Blink generated a malformed message or that a
particular interleaving was forced over SSH. All 59 builder hashes matched
again after testing; the later documentation-only change to
`gallium/server/README.md` is the one difference within that list in the
checkout. Its original hash still matches the builder and checkout HEAD.

## Reproducing the private run

`stage.sh` verifies both app hashes and build IDs, then stages the binaries,
PAKs, snapshots, runtime libraries, bridge, fixture tree and licensed Tinos
font. Refuse an existing `~/gallium`, `/run/user/$UID/gallium`, process or
occupied fixture port on the **test host**. Check `unshare -Ur true`. Verify
`SHA256SUMS` again there and check `ldd` for unresolved libraries. The test
bridge is `~/gallium/gallium_bridge` mode 0700 on that previously empty host.
Connect only via the existing trusted, noninteractive SSH route; our `route/ssh`
restricts the endpoint, uses the Herdr SSH config and disables host-key updates.

Final default evidence: `runtime.vAHwI8Il` (`t1nw` stage, `t1nx` server,
`t1ny` probes). `runtime.py` binds loopback 38762 (fixtures), 38785
(embedded-frame), 38795 (latency), and starts `delayed-image/server.py`
(38794). `/held.png` waits for an explicit release. Start the server in a new
0700 directory tree with private HOME, TMPDIR, cache and profile and a bound
`NOTIFY_SOCKET`. Wait for `READY=1` and verify server socket owner and mode
0600. `sandbox.log` records nested renderer PIDs, NoNewPrivs 1 and Seccomp 2.
No site-isolation or sandbox opt-out. The local client was launched with the
approved installed sandbox helper configured. The server arguments and client
launch were:

```bash
# Laptop, in the verified private staging directory, under runtime.py:
./gallium_server --user-data-dir="$PWD/profile" --enable-logging=stderr \
  --vmodule=tabs=1,export=1,compose=1 --site-per-process
# Minibox, with e=evidence root, run=runtime directory and absolute out:
id=$(adm create | tee "$run/adm" | jq -r .id)
adm exec "$id" /usr/bin/env "PATH=$e/gate:/usr/bin:/bin" "GALLIUM_GATE=$run" \
  CHROME_DEVEL_SANDBOX=/opt/google/chrome/chrome-sandbox \
  "$out/gallium_client" --ozone-platform=wayland
adm wait-window "$id" --title 'Gallium — Sessions' --timeout 15000
```

For direct probes use `PATH="$e/route:$PATH"`, the exact staged build ID
and `host=firesquid@deisslaptop.trex-city.ts.net`. Release the delayed image
fixture's `/first` and `/heavy` HTTP gates with empty loopback POSTs for the
credit tests, not `/held.png` or the SSH frame gate.

```bash
build=$(<"$run/extra/id")
for p in prefetch lifecycle control reconnect scroll frame_input glyph image; do
  /usr/bin/python3 -Bu "gallium/server/${p}_test.py" "$host" "$build"
done
/usr/bin/python3 -Bu gallium/server/image_test.py "$host" "$build" heavy
```

`probes.log` records lifecycle, stale-generation, replacement and two-claim
controls, consecutive resizes, overlapping recovery without name reuse,
cull/restore, direct and nested focus/typing, parent overlays and independent
wheel targets. Distinct glyph outlines passed; repeated outlines exceeded the
budget and were rejected. With image credit withheld a click painted. Transfers
were exactly 1,048,576 and 2,097,152 RGBA bytes; reset restarted and destroy
bypassed credit. These are actual browser/bridge tests, not Views screenshots.

## Real grant and visible prediction

* `prefetch.log` and `server.log`: unchanged 640×480 layout, 4096 document,
  max 3616. Generation 1, actual cull `0,0 640x4096`, moving picture 9,
  initial window `[0,960)`. The real input drain, matching tagged export and
  wire settlement for tags 1–8 produced commits 9–16 at y **0, 120, 360,
  960, 840, 1080, 3616, 3616**. At 960 the band was `[480,1920)`. Both
  equal-pixel boundary ACKs advanced. No grant for the observer. Explicit
  takeover received a fresh baseline and epoch. No enlarged layout, scripted
  scroll, server screenshot or page pixel transport.
* `ui.py` drives the 1280×720 adm workspace. Enter the trusted destination,
  connect, create and select a unique session (`r5-final` here). Wait for
  hello/list and selection, state `control:true` and a presented baseline.
  Ctrl+L to `http://127.0.0.1:38762/scroll/index.html`. `events` is the
  sanitized wire trace; `apps.log` records client raster, presentation and
  preview. `gate/ssh` buffers original reply frames only; send newline-ended
  commands to the current `start` event's private Unix socket and require
  `ok`. Use `hold`, `step` (one reply), `release`, `pair` (hold mouse-up for
  next command), `cut` (disconnect). `ui.py` watches new log records via
  inotify. Wait for actual paint of the desired commit or preview y and take
  `adm screenshot "$id" "$run/name.png"` **before** release. For transitions
  that supersede intermediate commits, wait for a paint at or beyond the
  transition, then check final state. A timeout is never success.
* `journey.log` and inspected `proof.png`: page 1264×606. Click the page,
  `adm scroll "$id" 0 1` eight times, waiting for each ACK and presentation.
  Window 1→2→3; commit 189 was y960, epoch 5, `[448,2078)`. Hold, then
  wheel +1, +1, −1. The actual screenshot sequence `baseline`, `held0`,
  `held1`, `held2` shows Rows 15, 17, 19, 17 near the top. These are outside
  the original viewport. All three outbound wheels used **189/5/3**, seq
  9–11. Preview submissions were y1080, 1200, 1080. Click, X and Ctrl+V
  during prediction generated no additional page commands. Server tags
  17–19 settled commits 190–192. Replies were withheld from the client, not
  necessarily delayed at the server. Release, wait for ACK11 and actual
  presentation of 192, screenshot `settled.png`, Ctrl+Shift+R, wait for
  base-zero 194 (new epoch, y1080), screenshot `fresh.png`.
  `compare -metric AE settled.png fresh.png null:` returned **0** over the
  full workspace. This is not just a paint callback or a preview comparison.
* `controls.log`: hold and pair a real left release with the next wheel.
  `server.log` says `wheel accepted=1 earlier=1 idle=0`, then flush and
  settlement tag 20, commit 195 y1200. On `scroll/holds.html`, press and
  wait through the URL change before releasing. Commit 201 had a grant;
  `click Row 2 clicks 1` followed. After a reset hold A, wait through
  `#press2`, Ctrl+L: a real KeyA up was sent on blur. A left/right chord
  requested a reset (207), not a second completed click. `cross.log` also
  navigated between distinct documents while pressed: new mover 13 replaced
  9; a stray release did not click through. The next press still showed zero
  clicks and its release one.
* `takeover.log`, `lifecycle.png`: while 213 was held, an independent peer
  took claim 2. Request reset, release; observer baseline 217 had no grant.
  Explicit retake gave claim 3. `cut` led to resume as observer (223), not
  restoration of control. Explicit retake gave claim 4.
* `pressure.log`, `edges.png`: at top, clamped y0 still ACKed. A 720 px
  miss went ordinary, grant absent at 437; ordinary progress and regrant,
  rolling windows to max 3490. At bottom hold 33 wheels: **16 sequenced,
  17 ordinary**. Release through ACK16; the next −3 wheel was still ordinary
  at commit 467, withdrew permission at 468 and reset 470 gave y3130.
  `resize.log`: hold 475, `adm resize "$id" 1080 700`, wait for request
  1064×586, step the old 1264×606 reply. Wheel/click/B produced no input
  while mismatched. Release passed an old reset and transient unsupported
  477. Only after matching 478 did a wheel use epoch 26; 479 confirmed y240.
* `variants.log`, `denials.png`: navigate `scroll/index.html?NAME`, wait for
  the row title and paint, reset and wheel. No initial grant on `fixed`,
  `sticky`, `nested`, `cancel`, `end`, `passive`, `linked`, `snap`, `lazy`,
  `bar`, `frame`, `layer`, `image`. Actual pinned rows, inner motion and
  `Cancelled 1` distinguished ordinary targeting. `/held.png` was released
  after the image test. With `change` and `visual`, clicking Row 0 changed
  geometry/listeners or added a visual viewport listener; grants disappeared
  at 306 and 312. First-pair-only `?effect` kept visible rows until its
  offscreen blur entered view, then returned unsupported (446), not an
  ordinary paint. Recovered on navigation. The first attempt expecting that
  paint timed out and is not counted as a pass.

## Rendering matrix

Final default Views checks used the same page origin and session as above
unless noted. Match the loaded title, wire op or explicit error, then verify
presentation and inspect the screenshots. `render.log`, `chart.log`,
`luma2.log`, `events`, `apps.log` and `server.log` distinguish actual commands
from visual similarity. The following contact sheets are from client screenshots.

* **A — native non-generator only; live controls are different.** The
  [R1 plan](GALLIUM_RENDERING_SCROLL_PLAN.md) specifies synthetic metadata;
  [R2](GALLIUM_RENDERING_R2.md) explicitly labels this synthetic. Final `server.log` in the **build**
  directory includes `ExportTest.RedactsOnlySafeStaticNonGeneratorDraws`:
  real encoder and replay of a bounded 32×32 static draw without generator
  metadata; empty assets, red/gray/blue order, unsafe source, crop, alpha and
  mask refusals. Client `SnapshotTest.ProtectedImageWarningFollowsRetainedPaint`
  and `ProtectedCropAllowsOpacityButNeverAnEnclosingMask` passed. In the real
  browser `m8/protected.html` gave `protected-image` plus the warning between
  two intact signals (329, **generator=1**, 96×96). `m8/redaction.html` draws
  a local cross-origin signal to a 32×32 2D canvas. The default browser gave
  **`missing-media`**, not `protected-image` (323); removal cleared the warning
  (325). Both are visible in `masks.png`. No protected fetch, bypass or
  synthetic browser hook. **Live non-generator redaction was not demonstrated.**
* **B** `m8/compositor-mask.html` and `?picture` (333, 337) showed the
  rounded left edge, square right edge, clipped picture text, two distinct
  pink/lavender overlap groups and cyan sibling. Both exported `clipPath`,
  `matrix` and `layer`. `?nested` was unsupported (338); the next page
  recovered. See `masks.png`.
* **C** `radial/index.html` (346) showed the hard disk, soft ellipse and
  repeated rings. On `m8/luma.html?radial`, wait for `Radial path`, move
  inside the page and scroll +5. `radialPath` and `luma` at 423, blue overlay,
  ordered luma bars and clipped triangle. `?blur` failed explicitly (428);
  `?linear` recovered with `linearPath` at 432 (`shaders.png`). An initial
  driver mistakenly waited for an offscreen shader before scrolling. Another
  waited for a transient commit superseded by a reset. Neither timeout counts
  as success; `luma2.log` records the actual post-wheel presentations.
* **D** `sweep/index.html`: `sweep` on wire, orange clip edge, red/blue
  sectors and Sales overlay. Refresh changed the control, not the chart;
  `refresh.png` vs `refreshreset.png` AE 0. Use solid changed the sectors to
  green; reload then Remove left the orange backing. Each of `?transparent`,
  `?blend`, `?opacity`, `?backdrop`, `?budget` explicitly failed and then
  recovered on a plain navigation. See `charts.png`. Exact shader parameters
  and pixel equality to direct Skia with dithering on/off are native oracles,
  not inferred from an attractive screenshot.
* **E** `http://127.0.0.1:38785/partial.html`, children at localhost:
  update left, block left, click its gray slot, update right, restore left,
  reset. `children.png` shows left 1/right 0, gray/0, gray/1, then 1/1 with
  the parent overlay above both. `restore.png` vs `restored.png` AE 0.
  The click alone cannot prove non-delivery; unavailable-slot refusal is also
  checked at the native composition/input seam. `frame_input_test.py` tested
  actual direct/nested routing, overlays, replacement and wheel independence.
* **F** `m8/affine.html` (342) emitted `linear`. In `affine.png` the rotated
  nonuniform hard stop separates RGB (255,127,127) at (45,125) and
  (127,127,255) at (260,125). The black rect edge at (18,238) was (127,127,127)
  with AA, versus white at (18,298) for crisp edges; both interiors black.
  Native cases exercise flag types, transformed stops, invalid matrices and
  expanded cost bounds, not a claim that the DOM can generate invalid IPC.

### Additional natural canvas attempts

The default software compositor uses a shared-image pool even with
`willReadFrequently`; see `CanvasRenderingContext2D::CreateBacking` and
`HTMLCanvasPainter::PaintReplaced`. The foreign layer is not the static
non-generator `DrawImageRect` in test A. `desynchronized` explicitly creates
a layer as well; it was not used to claim a bitmap path.

After stopping the default phase, two extra probes used **the same verified
pair** and fresh profiles, explicitly adding `--enable-gpu`. No other graphics
switch, security override, server screenshot or pixel fallback was used.

1. `runtime.IQStzjZX`: no X display, EGL initialization failed; commits 7/8
   still `missing-media`.
2. `runtime.a1IkLCyF`: private Xvfb with `-displayfd`, `-nolisten tcp`,
   `-auth` and a private 0600 authorization file. First launch stopped on an
   early READY before socket creation (`early.log`); `ready.py` limited the
   notification environment to Gallium and verified X readiness with
   `xdpyinfo`. No EGL init error, but `gpu-flags` shows `--enable-gpu` in
   the GPU process and `--disable-gpu` in both headless renderers. Commits
   8/9 remained `missing-media`. Renderers in both extra runs had nested
   PID namespaces, NoNewPrivs 1 and Seccomp 2; the Xvfb-phase GPU process
   itself reported NoNewPrivs 1 and Seccomp 0. No stronger claim about that
   process. `crop.png` in each run shows the generic unavailable warning.

## Cleanup and limits

Each phase saved the client logs/screenshots before destroying its own adm
workspace, stopped its harness via the private FIFO, and collected exit logs.
No two servers shared the endpoint. Checked stopped PIDs/listeners, directory
and socket identity and hashes before removing only the private runtime.
`runtime.IVauzbJs/cleanup.log` records directory `66307:17238838`, socket
17319. Final directory `66307:17238844` was reused **only for verified staged
files**, not profiles; sockets 17428, 17430 and 17437 were retired in order.
`runtime.a1IkLCyF/cleanup.log` records final removal including X authorization,
profiles, bridge and staging. All test adm directories are gone. Evidence and
builder outputs remain local. `live.sha256` verifies 249 evidence files;
`exact-comparisons` records the three full-screen AE comparisons. No live
minibox endpoint, profile, service or human desktop was used.

The [R2 unsupported ledger](GALLIUM_RENDERING_R2.md#still-unsupported) still
applies: no general filters, nested effects, perspective, arbitrary shaders,
unauthorized textures, generic video or unrestricted embedded trees. Preview
is optional; uncertain targeting, unsupported edges, memory pressure or a
missing band can leave ordinary authoritative scrolling only. The R4 native
preview-only AA exception remains limited to its two measured triangle poses
(1–2 pixels, max R3/G2/B3/A0), not a general tolerance. No tolerance was
applied to the settled comparisons. The checks do not measure scanout timing,
prove every possible async ordering or establish compatibility with arbitrary
websites.
