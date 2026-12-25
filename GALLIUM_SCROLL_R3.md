# R3 — authoritative paint windows (no client prediction)

## Contract and boundaries

The matched pair speaks `gallium/11`. See `gallium/protocol/README.md` for
the exact optional `scroll` record and extension to `wheel`. The browser,
not the renderer or the client, issues epoch, window and contiguous ACK.
Normal unsequenced input and viewport replay remain available. The client
validates and carries the optional record only. No local presentation, page
raster on the server, document scroll writes or viewport inflation.

* **Proof:** `LocalFrameView::RunPaintLifecyclePhase` after normal paint and
  compositor push, including the fast path. `ExportContentsCull` intersects
  actual layout viewport contents with HTML border/contents culls in the same
  transform space. Only the synthetic absolute viewport and the normal HTML
  stacking context can have layers; the rest is static block flow/text. Deny
  fragmented HTML, locks, non-visible content-visibility, handlers (including
  passive wheel and scrollend), animations, positioned descendants, effects,
  nested scrollers, scrollbars and subframes. `EventHandlerRegistry` propagates
  even listener-only scrollend changes to cc on export hosts. VisualViewport
  bypasses that registry: its listener add/remove overrides schedule a frame
  for scroll and scrollend on export hosts. Both block `ExportContentsCull`;
  a changed proof requests a commit even without repaint. CommitState and
  LayerTreeImpl carry the capture-time document token, cull, generation and
  one-shot request through sync-tree paint and activation. No bounds-based
  inference of painted content.
* **Producer:** `RootPicture` walks even noncontributing drawable layers,
  checks cc viewport/scroll and hit regions, sticky/anchor/animation constraints
  and transform ancestry. v1 only grants one full-document moving picture over
  uniform opaque background(s), integer vertical motion with no zoom or inner
  movement. `SelectBand` uses the worker's prior interval first (even when a
  new symmetric band wouldn't fit), retaining until a miss or ≤ B/4 remains
  in the travel direction. B = min(H,512), clip to document and proven cull.
  One interval per
  current surface, at most 32 entries per renderer, no retained duplicate
  display lists. Demand is implicit in each sequenced wheel. `ahead`, if sent,
  is only a direction consistency check, not an independent request. The
  actual cc pose determines travel and refill. One forced lifecycle commit per
  settled input, no speculative repaint loop. A band outside actual coverage
  is refused, not fabricated. Later ordinary paints can qualify again.
* **Cost and fallback:** bounded `SearchOpsByRect`, balanced ordinary record
  encoding, `ValidatePaint` on a no-draw canvas, then stricter `ScrollPaint`
  on both sides of Mojo. Only rect/path/save/restore/clip/matrix in the moving
  plane. No images, missing markers, groups, slots or independent overlays.
  Reserve 512 bytes for the envelope and fixed-size single-mover record; the
  socket worker checks actual length and retries a full baseline on overflow.
  Offscreen failure restores visible interest and uses a new Encoder on the
  same immutable capture. Reconstructed commands are charged up to 32 MiB
  decoded storage across deltas; paths, clip work, inline/static draws and
  assets keep the existing separate caps. No second cache or image credits.
* **Authority:** `Publish`, `Tab::Live`, `Refresh`, `Update`, `Render` and
  `Stream` check active primary identity, captured document, exact current
  surface, scale, size, paint high-water, attachment, ownership, claim and
  bounded sent baseline. No grants through composition or to observers.
  Selection suppresses rendering until state is queued and first reset is
  ready. Old commands crossing a lease change are discarded, not retried;
  recovery for an evicted same-epoch baseline is rechecked on the UI thread.
  New epoch for reset or replacement, window changes for verified paint or
  interval change, no inheritance across omission. Ordinal exhaustion fails
  closed. The client separately retains epoch high-water across base zero and
  retirement; R4's sender must reject ACKs beyond what it actually sent.
* **Fence:** after ordinary `FrameSinkIdAt`/`AllowsHit`, send one precise
  began + zero-ended pair. Serialize through the tab's existing queue. Match
  wheel and generated update by widget and timestamp; the gesture-end ACK
  can be browser-side, **not** settlement. Post after dispatch unwinds, use
  the widget input pipe's `WaitForInputProcessed`, compositor queue flush and
  main event-queue closure. Export hosts carry the reply through that closure
  rather than releasing on hide/teardown or awaiting nonexistent Viz output.
  Browser then requests a forced cc commit for the document and surface via
  the renderer's registered control pipe. Only a matching tagged, eligible
  capture advances the ACK, even for unchanged source/pose/pixels. Coalescing
  carries a fence only on the same surface/document/paint generation. A
  consumed wheel drains and revokes. Unknown outcome, timeout or lost tag
  fails closed to unsupported for all viewers rather than replaying an old
  pose as new. Prediction is quarantined for that document after uncertain
  dispatch; normal new authoritative paint/input can recover. No user input
  chooses a widget, URL, layer, paint range or renderer resource.
* **Same-widget navigation:** `Finish` reserves a weak widget identity before
  dispatch. `DidStartNavigation` → `CancelInput` → `Revoke` clears the active
  fence, not that reservation. `Receive` → `Refresh` → `Update` can publish
  new ordinary paint but `InputDrains::Allows(widget, 0)` denies a grant.
  Late `Flushed` and `DropFlush` cannot clear it or refresh from cached paint.
  Only a matching active tagged publication releases a live reservation.
  On ambiguity the same widget stays ordinary-only across documents until
  its weak identity expires. A distinct widget need not wait for the old
  callback; the 16-entry cap denies new permission if exhausted. Visibility
  is rechecked at publication, not just at flush.

## Build and native evidence (minibox-one)

Independent home builder `~/gallium-build/workspace/src`, underlying commit
`a3c8b1de8101f8b4d32d431e3cdde8b268ee8409`, pinned depot_tools gitlink,
GN, clang/sysroot and existing `out/Gallium`. **Pending mirror, not clean
HEAD.** Verified `r2.AaGM6dJ7/build.Qql94TvR` source hashes and args,
then compared each newly touched path to task HEAD
`8831e0ea1ad61fcec1c656bfea1a11a9fcacf370` or required absence. Each
retry rechecked predecessor hashes and file inclusion before copying changed
paths and checked the complete candidate manifest afterward. No checklist or
unrelated files included. R3 evidence root `~/gallium-build/r3.T9E3ueeJ/`.
`pass6.sh` records final commands. Each `build.*/` holds `pending.patch`, `files`,
`checkout`, `SOURCE_SHA256SUMS`, `provenance`, args, logs and status. The
pending patch covers product, tests, fixture and in-tree contract docs; this
evidence report is written separately.

* `t1kx` intentional SIGINT to the verified owned R2 process group at 914
  actions (130); `before`, `owned`, `stop.log` show preserved args/objects and
  no remaining old compiler. No parallel builds. `GOMAXPROCS=2`, `-j 2`,
  187–188 GiB disk free, full pre-existing swap; no policy changes. Pinned
  `build/toolchain/concurrent_links.gni` declares `concurrent_links`; final
  args explicitly limit the generated link pool to one.
* Failed attempts: `t1m0` strict GN dependencies (public protocol/geometry,
  direct Blink mojom); `t1m1`/`t1m2` preflight collation (replaced with exact
  per-path membership and isolated LC_ALL=C comparison); `t1m3` runner
  changed before shell resumed after link (127, immutable copies thereafter);
  `t1m4` raw auto pointer literal (explicit string_view); `t1m5` Rect GTest
  printer unresolved (compare with `EXPECT_TRUE`). None counted as passes.
* `t1m6` build.GCl4er7N passed 59/30/18/5 and six production objects;
  `t1m7` build.KChQBNg3 passed 60/31/18/5 and seven. `gn gen --threads=2
  --fail-on-unused-args`, `gn check out/Gallium '//gallium/*' --threads=2`,
  `autoninja -C out/Gallium -j 2 gallium_{client,server,protocol}_unittests`,
  each binary `--test-launcher-jobs=2`, `python3 -B gallium/server/bridge_test.py -v`,
  then explicit server_main, tabs, input, local_frame_view, event_handler_registry,
  widget_input_handler_impl and widget_input_handler_manager object targets.
  `SHA256SUMS` and `object.sha256` are relative to build src and out respectively.
* Pre-follow-up focused run `t1m8` exit **0**, `build.3UlFYMNo`, ID
  `r3-d3e7e6e109af80-build.3UlFYMNo`, pending patch SHA-256
  `d3e7e6e109af80b99d41bf1f8f7721ca6cb5281be37f991441460078ea321942`.
  `pool` verifies `build_toolchain_link_pool` depth 1. GN generation and
  headers passed; **60 client, 32 server, 18 protocol and 5 bridge passed**,
  then all seven production objects verified, including up-to-date outputs.
  SHA-256s for those native suites:
  `f4780b176b5099d2f6df8d25b1ac558f42f043077c9b92cf3d463f89bd393502` client,
  `755a0b57b0d3acffd2debf60154225a232fa907a3d78ece0bcac729e294b6261` server,
  `b6828a921834ef30345944c5a0db247a2eac83769e8c70b9b67d406f65796644` protocol.
  Full apps are separate, not included in that success status.
* Follow-up: stopped the owned `t1mb` app build (SIGINT, 130, 328 actions,
  `apps-stop.log`, no old compilers). `t1mc` passed suites but `tabs.o`
  rejected a shadowing parameter, renamed `reserved`. `t1md` passed
  60/34/18/5 and eight objects, superseded for same-widget drain safety.
* **Final focused run** `t1mf` exit **0**, `build.KPrF7A1S`, ID
  `r3-ee0029514b915c-build.KPrF7A1S`, 44 paths verified on both trees,
  pending patch SHA-256
  `ee0029514b915c4486cbf4bb5bc1dd87cffa000778f57237194268f953167043`.
  GN generation/check and depth-one link pool verified. **60 client, 34
  server, 18 protocol, 5 bridge passed**, all seven prior object targets
  plus `dom_visual_viewport.o` verified with `object.sha256`. Suite hashes:
  `dbb8e3eebf705b6680dc091a7fb2f9eece8a538d4addc5c73c7a5fa261dc353a` client,
  `006c0955a38959899883165ed5c9370d119905e6b7dbf1db90b84713869039a5` server,
  `e5dde80aab39b2a9676fd831c5cd8d667bd319fbf35eded3d08653f6c0eb694f` protocol.
* `LateFlushCannotAuthorizeNewDocumentOnSameWidget` drives production
  `InputDrains` and `WheelFence` on weak fake widgets across cancellation,
  late reply, stale tag, replacement settlement and identity expiry. Other
  regressions exercise production `Admit` stale-before-cancel ordering,
  `RetireWheels` preservation of ordinary hits, consumed wheel phase, view
  round-trip epoch retirement, decreasing live ACK and partial coverage.
  By inspection: stamp before animated-driver failures, reserve view IDs
  before creation, terminal paint generation yields stamped denial. No
  native test instantiates `Tab` or exercises actual browser dispatch/IPC.
* Native seams: actual cc property/scroll nodes and transform ancestry,
  default HTML/viewport layer roles and intersected culls, partial-coverage
  prior, threshold, edge, reversal and overflow, real indexed display lists,
  every pixel at 840/1080 vs fresh visible-only encoding, unsupported and
  8193-op offscreen failures, fake phase barriers through publication,
  stale stamps/queue tokens, retirement and observer rejection, malformed
  ranges/movers, retained suffix storage. These are **not** a live Blink
  lifecycle, real widget dispatch, or an end-to-end grant observation.
* `gallium/release/test.sh` passed (including deploy mocks). Provision mock
  correctly rejected an ambient group-writable test parent; retry under
  `(umask 077; gallium/provision_test.sh)` passed. `git diff --check` scoped
  to touched sources, Python AST checks and codehygiene 0.5.0 on Gallium
  changes. Reviewed test names, literal/chained fixture builders, compact
  boundary checks, and the flagged empty initializer (not an error handler).
  Kept the explicit boundary cases. No tools installed or updated.

## Mandatory isolated R5 recipe (not executed here)

1. Rebuild final matched `gallium` with the verified pinned configuration,
   fresh matching ID and single link slot. Re-run final suites, record binary
   hashes, and follow the R2 A–F integration cases too. Use only a verified
   free private deisslaptop test account/runtime as **server** and isolated
   minibox adm as **client**. Recheck strict noninteractive SSH (`-oBatchMode=yes
   -oStrictHostKeyChecking=yes -oForwardAgent=no`), no installed `~/gallium`,
   listener, process, existing destination or socket. Abort on conflict.
   Never use minibox's live server socket. Stage only owned private new runtime
   artifacts and bridge under the expected unused `~/gallium`, verify hashes,
   libraries and sandbox. Use a new private `--user-data-dir`, no inherited
   display, no sandbox bypass. Preserve and inspect owned logs. Require actual
   socket readiness and matching hello, not a sleep. No deploy/service install.
2. On that test server, after checking loopback port 38762 is free, serve the
   fixture directory with `python3 -m http.server 38762 --bind 127.0.0.1
   --directory /absolute/path/to/gallium/fixtures`. Confirm the exact local
   `/scroll/index.html` response. From minibox, `python3 -B
   gallium/server/prefetch_test.py deisslaptop "$BUILD_ID"`. This probe
   requires 640×480 unchanged layout and height 4096, initial grant, a newer
   epoch and commit after reset, a top
   edge ACK, interior reuse, refill, y=960 [480,1920), reversal, bottom edge,
   observer isolation and takeover. Inspect `gallium scroll`, `wire` and
   no-damage logs. A missing positive grant is a **failure**, not a skip.
3. Repeat with `?bar`, `?fixed`, `?sticky`, `?nested`, `?cancel`, `?end`,
   `?passive`, `?linked`, `?lazy`, `?frame`, `?effect`, `?layer`, `?image`
   (hold `/held.png` behind a fixture barrier), `?visual` and `?change`
   (activate row zero to invalidate a grant). Hold a flush over navigation:
   require ordinary-only recovery on the same widget even after late reply,
   and independent grant on a healthy replacement. Hide before tagged capture
   and require no ACK. Require ordinary rendering/input, no unsafe grants; check cancel
   title, no displaced header and nested-only motion. Re-run the existing
   warm suffix, frame, control, reconnect, image and glyph probes with their
   documented loopback fixtures. No external media.
4. For R4 comparison launch the matched client in a new `adm create` session
   via `adm exec ID /absolute/path/gallium_client --ozone-platform=wayland`.
   Wait for actual window/paint markers, hold only the owned connection's
   replies with an explicit barrier, exercise R1's -120,-120,+60 sequence,
   record and inspect screenshots and exact reconciliation against fresh
   resets. Verify NSpid/NoNewPrivs/Seccomp and service isolation. Destroy the
   owned adm session, stop owned test processes, remove only owned staging
   and verify cleanup. No application, service, runtime or GUI run in R3.
