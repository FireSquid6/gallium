# R4 — local scroll preview, native evidence

**Default on for the supported controller case.** No change to `gallium/11`,
Blink, cc, document, viewport, or image format. The only server change is
ordered idle checking in the existing wheel queue. R3 is still responsible
for proving coverage and deciding whether the page can be scrolled this way.
The client cannot identify scroll targets from pixels. No record means no
prediction (including unknown, fixed, sticky, nested, cancelled or observer
cases). A revoked epoch cannot come back just because its old pixels are cached.

## What runs

* `gallium/client/snapshot.cc`: the reader still validates the **whole**
  reconstructed state and paints the ordinary authoritative viewport every
  time. After `ScrollLayer` proof, `RasterStrip` clears to the last proven
  opaque backdrop and replays the one mover with the outer clip expanded and
  origin `-lo`. Inner clips, order, paths and bounds are unchanged. Replay
  moves the path nodes back even on optional failure. No second ops or asset
  history; the 32 MiB decoded-op cap and normal draw/verb budgets still apply.
  Pure position and ACK deltas reuse the immutable strip; a new epoch/window
  drops the reference. The optional buffer uses `UncheckedMalloc` with a
  Skia pixel-ref release callback. At most two live strip allocations in the
  process, including any old subsets retained during replacement, at most
  `2048 × 3072 × 4 = 24 MiB` each. Failure/pressure leaves ordinary replay
  available. One UI authority bitmap and one incoming viewport (each ≤16 MiB),
  one read/raster reply in flight. These are backing-store limits, not a
  measurement of compositor caches, transient decoder allocations or RSS.
* `preview.cc`, `picker.cc`: one UI `Presentation`. A wheel needs a real
  prior paint. Only an idle active focused unit-size page and an unmodified
  bounded vertical wheel can project. Commit to preview **after** successful
  enqueue. `extractSubset` shares pixels; no read task, second reader, full
  bitmap copy per wheel, synthetic command or retry. Rebase each remaining
  `dy` individually from actual `y`, clamped to `[0,max]`. At ≤`B/4` in
  travel direction send an `ahead` hint unless at the end or one is pending;
  R3 chooses the window from actual motion. A miss, unsafe geometry, exhausted
  budget or incompatible wheel restores authority and uses one ordinary wheel.
  Only sequenced wheels have an ACK; e.g. ACK16 never confirms ordinary 17.
* The presented commit/claim/view/epoch/window comes from a synchronous
  authoritative Views paint, never a preview or a stale revision. A replacement
  may rebase pending deltas **without** changing that tuple. Reserve server
  baseline slots for already received unpainted grants, outstanding sequenced
  wheels and possible ordinary wheel publications before extending the burst.
  Ordinary wheels have no settlement proof. Their count saturates at 16 and
  does not reset on paint or ACK; at saturation stay ordinary for that epoch. Maximum 16 outstanding; the server
  still has final say over concurrent revocation or eviction. During preview
  and until the matching exact paint, suppress new content actions, not releases.
  Same-context repaint without a prediction barrier, even with an unusable
  grant, does not stall typing or drag. A different viewport needs a fresh
  paint before any wheel. Blur
  releases held keys and cancels clipboard intent; actual capture loss resets
  rather than synthesizing an activating mouseup. A second press during a
  drag cancels it the same way because Views only delivers one release.
  Metadata-only URL/loading changes invalidate prediction but keep release
  obligations. An unsent claim-free reset survives same-view claim loss
  once, never a view switch or a previous write. Speculative tab actions stop
  display prediction without assuming selection succeeded. Resize, scale,
  navigation, claim/view transitions, missing bases, errors and shutdown drop
  incompatible visual state. Visual cancellation alone does not reset wire
  sequence or reject outstanding ACKs. Weak UI replies are invalidated on close.
* `browser.cc`: at the reader's first observation after `WaitForSnapshot`,
  **before** `ReadSnapshot`, freeze the writer's started epoch/sequence. This
  is a user-space ordering boundary, not knowledge of kernel arrival time.
  Reject future/decreasing ACKs; only the reader may rendezvous for the
  exact racing write to succeed. No lock spans socket I/O, the UI never waits,
  and a completed older ACK can proceed even during a blocked newer write.
  Image/audio credits go directly to the same sequenced writer with their
  original view and survive user-queue cancellation. Neither settles a wheel.

## Deterministic checks and precision limits

`preview_unittest.cc` drives the real protocol endpoints over gated byte pipes,
`BrowserStream`, `RenderStream`, UI presentation and input decisions. It uses
explicit delivery, write-body and read barriers, not elapsed-time assertions.
From 960, before releasing replies, `-120,-120,+60` shows 1080,1200,1140;
ACK1 at 1060 rebases to 1120, ACK3 at 1110 settles exactly. Full 640×480
pixel comparisons against ungranted resets include 840/1080, above and below
the initial viewport, local clipping, path reuse, gaps showing the second
backdrop, reversals, both edges and replacement. Other cases include the real
server `RememberGrant` ring under rolling ACKs, stale paint and mismatched
contexts, queue rejection, miss, event 17, denied/retired leases, reset,
observer, failed writes, held-input cleanup, credit cancellation, and
pressure with two held pixel refs then repeated replacement.

Two distinct precision findings:

1. `HardEdgeRoundingDeclinesOnlyOptionalStrip` reproduces the translated
   non-AA rect at `0.49998`: red at viewport `(5,0)` but white at strip
   `(5,600)`, red one row later. `StableEdges` declines optional projection
   for non-translation matrices and off-1/16-grid rect, clip or translation
   fields. The grid is exact even at three times the coordinate cap. No
   tolerance for that hard edge; normal viewport and wheel remain available.
2. Skia analytic AA can round differently where the viewport cuts a glyph-like
   path. Diagnostic `build.BxqiIj55/client.log` compared both strip subsets
   and canonical granted replay to ordinary reset. Canonical matched every
   pixel; in dense triangle **previews only**, 1080 differed at 1/307200
   `(23,479)` and 590 at 2/307200 `(24,12)` and `(24,13)`; observed maximum
   channel deltas R3 G2 B3 A0. `ClippedTriangleAlwaysSettlesExactly` permits
   only those specific observed ARGB pairs at those coordinates, not a
   general tolerance. Settled authority remains byte-exact. These measurements
   are **not** a bound on every possible antialiased path.

## Builder and evidence

Task base `705337172ba37caf10bf2f362e0d27715b3b2dc3`. Pinned independent
`~/gallium-build/workspace/src/out/Gallium`, evidence root
`~/gallium-build/r4.EV0WwZhy/`. Stopped only the owned R3 `t1mg` group with
SIGINT after 448 actions (130); `before`, `group`, `stop.log` show identity
and no old compilers before mirroring. Verified the R3 predecessor patch,
44 source hashes against task HEAD, builder sources/args before changes and
predecessor hashes on retries. Fresh candidate directories and IDs. Scoped
pending snapshot, **not clean builder HEAD**. `pass2.sh` also verifies
the previously untouched client README against builder `a3c8b1de810` and
records its prerequisite doc diff. This evidence report is separate.

* `t1mj` GN public protocol dependency; `t1mm` test dictionary chaining;
  `t1mn` two AA comparisons; `t1mp` diagnostic above. All exit 1, not passes.
* `t1mq` 73/34/18/5 plus objects, superseded on review. `t1mr`, `t1ms` GN
  direct dependencies for test-only real server composition code fixed.
  `t1mt` 79/34/18/5 plus objects. `t1mv` preflight stopped at README mismatch
  before copying. All these and final focused program collected/removed.
* **Pre-follow-up `t1mw`, exit 0**, `build.xuUbDywc`, ID
  `r4-88c501d0bcdef0-build.xuUbDywc`, `pending.patch` SHA-256
  `88c501d0bcdef0937701dbb8ea16f4176ef3d3aaa2e2892bf2933c61a1fa2b04`.
  11 paths matched `SOURCE_SHA256SUMS` on both trees. `provenance`, `args.gn`,
  `pool`, `gn.log`, `build.log`, `client.log`, `server.log`, `protocol.log`,
  `bridge.log`, `object.log`, `object.sha256`, `SHA256SUMS`, `status` retained.
  `gn gen out/Gallium --threads=2 --fail-on-unused-args`, `gn check out/Gallium
  '//gallium/*' --threads=2`, generated link pool depth one, `autoninja -C
  out/Gallium -j 2 gallium_{client,server,protocol}_unittests`, each with
  `--test-launcher-jobs=2`: **80/34/18 passed**, `python3 -B
  gallium/server/bridge_test.py -v` **5 passed**. Then explicit `picker.o`
  (compiled), `snapshot.o`, `browser.o`, `preview.o` targets verified.
  SHA-256 client `1aad94fb0d90c2a5c91b43a2d35927c62f9cafd681f356444ae185e7c2a63f02`,
  server `a40704b48e18b883dfc7aeacda5af4d0af7c5c55df72f1c8c70d671d3010abc1`,
  protocol `02ccb09905ed74a9d32a16097879a2577f4c5519d4b7686576bab667450330c4`,
  picker `1a3d0e28842c5eefdbd0304b4d1b68c49fe8ef652504ae4acedbfaa19bb9b7f4`.
* Scoped `git diff --check`, pinned clang-format and offline codehygiene 0.5.0
  (existing Nix Python/NumPy). Simplified subset bounds guard. Kept compact
  coordinate ranges and input gate, descriptive test names and explicit
  fixture builders/assertions despite line/layout warnings. No installs.
* `t1mx` parent `t1jv` started `apps.sh` on that immutable candidate,
  `GOMAXPROCS=2`, `-j 2`, `concurrent_links = 1`, ~188 GiB disk and ~10 GiB
  RAM available at launch, swap full. `apps.log`, `apps.resources`,
  `apps.status` on exit, `apps.sha256` on success. **Not a link pass.**

## Follow-up after queue review

* `Tab::Forward` passes the existing queue depth and current idle state to
  `WheelFence::Accept`. A physically held key/button with no earlier commands
  still refuses sequencing. With an asynchronous hit ahead of the wheel the
  idle decision must wait: an earlier up may release the hold. `Tab::Finish`
  retains the live target, owner, lease, generation and sequence checks;
  `WheelFence::Start` now takes and requires actual idle there. No injection
  when still held. `PendingMouseUpCanDrainBeforeWheelInjection` exercises
  those production admission/start decisions with an explicitly blocked up,
  both still-held and released outcomes. Not real `FrameSinkIdAt` IPC.
* `OrdinaryPublicationsCanEvictEvenAPaintedAck` drives the actual 17-record
  `RememberGrant` ring through 33 publications. After painting ACK16, hold
  all 17 ordinary deliveries: wheel 34 stays ordinary, as does the next
  after a same-epoch repaint. New epoch restarts at sequence one. Other
  follow-up tests cover hard-edge null-strip ordinary input between paints,
  metadata-only holds and single chord cancellation, different viewport
  before paint, and claim-loss reset recovery on the framed transport.
  New-tab capacity uses real tabs before the synthetic choose-tab entry.
* Deliberately stopped only `t1mx` with SIGINT (130, 208 actions); captured
  `mx-before`, `mx-group`, `mx-stop.log`, verified compiler exit, collected.
  `pass3.sh` verified predecessor source/args, R3 hashes, four newly touched
  server sources against task HEAD and the new 15-path manifest. **`t1mz`
  exit 0**, collected, `build.xRN2aBdE`, **`r4-1a793c4130883c-build.xRN2aBdE`**,
  pending patch SHA-256 `1a793c4130883c0993c7c23cf82f5ab49fa6add6719b5e6fa6cb81caf166ecf0`.
  Same GN checks, depth-one pool and test commands: **84 client / 35 server /
  18 protocol / 5 bridge passed**. Explicit object targets after suites:
  `picker.o`, `tabs.o`, `compose.o` compiled, `snapshot.o`, `browser.o`,
  `preview.o` verified. Full files/hashes in `object.sha256`, `SHA256SUMS`,
  `SOURCE_SHA256SUMS`, `provenance` alongside logs as above. SHA-256 client
  `a5f7509a673113ba3947fc9ee70fb63124f3a8acb140299d1e40b140d1858c0f`,
  server `736fe014ea3fef683ab6b5d354ee6fa4b10c3158ca8947492ad69ee39234ebf1`,
  protocol `f959fa77da9cce905bc3d6ace7b93a3917bcda19bb3f24d231ba55de3c113d1e`,
  picker `f47faf886270b2a64a1a3e9424024e193b0d7df0fb217f1f4bb3bb626cb9d650`,
  tabs `de4ebd8b73a5eb82ee72e7ad5d99f301e12bd0e12c15fac2e7b9aa5efe8cd96f`.
  Reviewed follow-up hygiene diagnostics (test builders, explicit similar
  burst setups, names); kept separate assertions for distinct regressions.
* Full app PROGRAM **`t1n0`**, parent `t1jv`, started on this immutable
  candidate, jobs 2 and one link slot. `apps.log`/`apps.resources` with
  `apps.status` on exit and `apps.sha256` on success. Not a link pass.

## Request-boundary follow-up — final R4 candidate

`PageView::ResizeIfNeeded` now records the requested size in `Presentation`
**before** enqueueing resize. An incompatible request immediately removes
input eligibility, without requiring a new reply or blanking the visible
bitmap. `Painted` cannot rearm input from a late old-size frame. The requested
size survives page resets; a control change clears it for the observer.
`ResizeBlocksFromRequestThroughOldReplyUntilMatchingPaint` covers 640×480
paint → request 800×480 → old reply and paint → new reply before paint →
matching paint → eligible wheel against that commit, then observer recovery.

* Intentional stop `t1n0`, SIGINT 130, 145 actions. `n0-before`, `n0-group`,
  `n0-stop.log`: no old compiler left. Collected. Same `pass3.sh` scoped
  preflight and commands. **`t1n1` exit 0**, collected, `build.5gnRJefb`, ID
  `r4-b0d98517dd2bf6-build.5gnRJefb`, patch SHA-256
  `b0d98517dd2bf6a8aee837005abe58441e5bfe4cad7864b30f3a134f78538f4c`.
  All 15 source paths and provenance verified, GN gen/check and pool passed,
  **85 client / 35 server / 18 protocol / 5 bridge** passed; all six explicit
  production object targets passed including freshly compiled `picker.o`.
  Client SHA-256 `13df15a172a070ea701830b8149026ae641561e2a1b3a1ed9b498b41b8cd2612`,
  server `736fe014ea3fef683ab6b5d354ee6fa4b10c3158ca8947492ad69ee39234ebf1`,
  protocol `63c31d75440781a045100af5f28220c374d91fdfb8c3432c028275824ee134d6`,
  picker `62622570c59b0fedc47d352be5bbe5802eac93cd63b3c911b46293ff63b54dd8`.
* **`t1n2`** parent `t1jv` resumed full apps in the same immutable build,
  jobs 2, one link slot. See `apps.log`, `apps.resources`, `apps.status`
  on exit and `apps.sha256` on success. Not a link pass.

No live application, actual Views event dispatch, Blink grant, renderer IPC,
SSH fixture, screenshot or physical presentation claimed. R5 still needs full
links and isolated matched runtime checks in `GALLIUM_SCROLL_R3.md`, including
negative fixture behavior, paired observer/takeover and gated previews vs
confirmed paint. No service, socket, profile or installed runtime touched.
