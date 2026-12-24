# Gallium MVP implementation plan

[`GALLIUM_SPEC.md`](GALLIUM_SPEC.md) is the acceptance contract. Land these milestones in order unless noted. Each gate should leave a runnable check or a short manual recipe with expected results. **Prove the post-layerization, pre-raster split before investing in the full browser UI.** The proof ships in the real client and server, not in a separate prototype.

- [x] 0. Reproducible Linux build and two-machine smoke test
- [x] 1. Session picker over OpenSSH
- [x] 2. Post-layerization, pre-raster rendering proof
- [x] 3. Incremental and recoverable render stream
- [x] 4. Browser navigation and input
- [x] 5. Independent session and window lifecycles
- [x] 6. Per-tab control
- [x] 7. Reconnect
- [ ] 8. Required browsing journeys
- [ ] 9. Packaging, latency, and acceptance rerun

## 0. Get a reproducible Linux build on both machines

Pin the upstream Chromium revision and document dependency sync, GN args, build targets, and how to stage the server and client. Start from [Chromium’s Linux instructions](docs/linux/build_instructions.md); use a project-local Nix dev environment for tooling where needed. Record the real SSH alias and `adm` setup in a smoke-test recipe without committing credentials or machine-specific paths. Keep Chromium’s sandbox enabled.

**Disk layout:** Build both x86-64 Linux targets on `desktop`. Keep the build checkout under `/data/gallium/workspace/` so synced Chromium dependencies, downloaded toolchains, and GN/Ninja outputs all land on `/data`. Keep project build caches and temporary files under `/data/gallium/cache/` and `/data/gallium/tmp/`; use a build-scoped `XDG_CACHE_HOME`, `GIT_CACHE_PATH`, `CIPD_CACHE_DIR`, `TMPDIR`, and `CCACHE_DIR` if using ccache. Verify writes from tools that may ignore these variables. Don’t move the existing source checkout without asking. On `firesquid@minibox-one`, use `~/gallium/` for the staged server runtime, test profile, and runtime cache. Do not use the slower `/archive` disk or copy the build tree, build caches, or toolchains to the server.

**Gate:** From documented setup, build both targets, verify the large build directories and caches live on the intended mount, smoke-run the headless target on the server without a display, and launch a Linux Wayland window in `adm` on the client. Record revision, build args, and exact commands. Verify the staged server runs with the server host’s runtime libraries. This is a baseline, not proof of Gallium rendering.

**Verified:** [Build and smoke recipe](GALLIUM_BUILD.md) at Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`. Both targets built under `/data/gallium`; the staged server produced `<body>42</body>` without a display or missing runtime libraries, and its renderers showed PID namespace and seccomp isolation. The `adm` screenshot shows the Wayland client rendering the baseline fixture. Local evidence: `/data/gallium/build.log` and `/data/gallium/wayland.g72Jd3WU/`. Server evidence: `~/gallium/baseline.Z74rgk7g/` on `minibox-one`.

## 1. Connect the real session picker to the explicit server

Add Linux server start/stop commands, initially backed by a per-user service and a private Unix socket. A non-PTY `ssh -T <destination> …` bridge relays to the existing socket; it never starts the service. Use system SSH configuration, agent and host-key verification. Put the handshake and semantic session operations in a reusable client core, separate from the Linux shell. Ship the real picker with destination entry and session list/create/select. The protocol should be transport-independent, versioned, and bounded at decode; defer separate traffic lanes until there is evidence they are needed.

**Gate (1–7, 33–35):** In `adm`, connect via a configured SSH alias and create/select a named session. Close the terminal that started the service and attach again. Stop it and verify the picker gives the explicit start command without starting anything. A mismatched build fails at handshake, before any page traffic. SSH failures are distinct from a missing service; unknown or changed host keys are never silently accepted.

**Verified:** [Two-machine smoke recipe](GALLIUM_M1_SMOKE.md). The real picker created, listed, and selected sessions over OpenSSH in `adm`. Closing the starting terminal left the same service invocation running; stopping the service showed start instructions without restarting it. A mismatched build, DNS failure, and unknown and changed host keys were rejected. All 14 focused tests passed. Evidence: `/data/gallium/m1.4V863wB7/`.

## 2. Draw one real remote page without rasterizing it on the server

Open a real work window with a minimal tab strip. Serve a deterministic fixture on the server’s loopback only. Investigate `cc/trees/client_layer_tree_host_impl.cc` (`FinishCommit`/`PullPropertiesFrom`), the picture-layer raster source, and `cc/paint/` as starting points, not as wire APIs. Capture layer state and paint records at the commit boundary; send an initial snapshot with assets and apply it in the client’s local raster/compositor path. Start with overlapping, transformed and clipped content, text with a font not installed on the client, and an image. Keep the capture asynchronous and keep native Chromium objects and process-local handles off the wire. The server may generate image/media assets but must not rasterize the exported page into tiles or frames.

**Gate (25, 31, 34):** On the two machines over SSH, the real client shows the fixture at the unchanged loopback URL while a direct HTTP request from the client machine cannot reach that service. Inspect an `adm` screenshot and correlate one commit through server export, wire message types, and client raster/present traces. Verify from the code path and instrumentation that the exported page does not go through server page raster/readback and that no page pixel payload exists. If the seam cannot preserve this fixture without page pixels or synchronous client acknowledgements, resolve that before proceeding.

**Verified:** [Two-machine render smoke recipe](GALLIUM_M2_SMOKE.md). Commit 1 exported three layers, ten shaped glyph outlines, and one image in a 56,076-byte snapshot. The matched server export, no-damage, wire, and client raster/present traces and inspected `adm` screenshot are under `/data/gallium/m2.uJR1m5HT/` (the `clean.*` rerun used a fresh profile and cache). The server loaded the unchanged loopback URL; a direct desktop request was refused. The exported renderer bypassed tile preparation and compositor-frame production, with guards on the raster and render-pass paths and no page-pixel fallback.

## 3. Make the render stream incremental and recoverable

Add ordered deltas against an explicit baseline, stable layer/asset references, and bounded queues and asset caches. Define when resources can be released and how a fresh snapshot resets a view on tab switch, reattach, or lost baseline. Cover transform, clip, effect and scroll changes, asset introduction/reuse, and layer removal. Inventory non-picture contributions early (especially out-of-process frames, accelerated content, and compositor-only updates). For detectable unsupported content, report what cannot be rendered; never silently substitute page pixels or leave a stale frame looking current.

**Gate (23, 31, 33):** Change a small part of a fixture and show that only changed layer/paint state and new assets go over the wire; unchanged assets are not resent. Check clip, opacity, scroll-only updates, removal, and recovery after forcing a baseline reset. With a deliberately stalled receiver, server commits continue, queue memory stays bounded, and the client converges after resync. Exercise one deliberately unsupported contribution and verify a clear visible error distinct from offline state.

**Verified:** [Incremental stream smoke recipe](GALLIUM_M3_SMOKE.md); evidence in `/data/gallium/m3.7cc196qz/`. Paint and geometry deltas reused existing assets, including across clip, opacity, scroll and animation changes. While SSH was stalled at commit 123, the server published 82 more states; on resume a 125-byte delta converged to commit 205. Forced reset, restore and reattach produced identical screenshots. Unsupported rendering cleared the stale view and was visibly distinct from offline. All 25 focused tests passed.

## 4. Make one window usable as a browser

Bind the work window to Chromium navigation state: address bar, back/forward/reload, titles and loading state. Route mouse, keyboard, scrolling and selection through Chromium, including coordinate conversion for the displayed viewport. Bridge plain-text clipboard actions through the desktop clipboard and Chromium’s normal page behavior; don’t mirror the clipboard continuously. Route ordinary link-driven new tabs into the same session. Keep navigation and input in the reusable core, with clipboard and window integration in the shell.

**Gate (8, 28–30):** In the real client, navigate between deterministic pages, use back/forward/reload, open a normal new-tab link, type into a JavaScript-driven field, scroll, drag-select, and copy/paste text in both directions between the page and the client desktop. Verify rendered results and browser UI, not just that a command returned success.

**Verified:** [Browser interaction smoke recipe](GALLIUM_M4_SMOKE.md). The two-machine `adm` run exercised address navigation, back/forward/reload, click and JS-driven typing, scroll, drag selection, and exact plain-text copy/paste both ways. An ordinary link opened a second tab in the same session; reselecting the first tab retained its live click count and edited text. Screenshots, clipboard checks and traces: `/data/gallium/m4.6nFEQ1Gk/g.*`. All 30 focused tests passed.

## 5. Make sessions independent of desktop windows

Use one normal Chromium profile/storage boundary per remote account, with named sessions owning live tabs rather than owning profiles. Implement multi-window attachment, tab selection/closure, empty sessions, explicit destruction, and detach without closing tabs. Broadcast semantic tab/session changes from the server. Verify that the chosen headless integration handles renderer-driven new contents and normal Chromium profile behavior rather than recreating them in the client.

**Gate (6–13, 24):** Attach multiple windows to the same and to different sessions. Close a session’s last tab and reopen one without recreating the session. Close its last client window and return to the same page with unsaved JavaScript memory intact. Destroy a session and verify all its attached windows return to the picker, while another session stays open. Verify cookies and local storage written by a deterministic page in one session are visible at the same origin in another session.

**Verified:** [Session and storage smoke recipe](GALLIUM_M5_SMOKE.md). Three windows exercised two named sessions on the real server. Closing the last tab left an empty session that could reopen a tab; closing all attached windows preserved the same live tab and its unsaved JS counter. Separate sessions shared same-origin cookies and local storage. Destroying one session returned both of its attachments to the picker and left the other session interactive. Evidence: `/data/gallium/m5.GJkacDYc/`. All 34 focused tests passed.

## 6. Arbitrate control per tab

The server is the sole authority for input and viewport changes: a fresh attachment opening an unclaimed tab gets control, a claimed tab opens in observer mode, and explicit takeover takes effect without approval. Reject stale input at dispatch, including input already queued during takeover. On takeover or detected disconnect, clear held keys/buttons, cancel active gestures and release all applicable claims; never promote an observer automatically. Observer resize only scales the locally rendered view. Gate control-requiring input at the server from the first input milestone; this milestone completes the multi-attachment behavior.

**Gate (17–23):** Two windows drive two different tabs in one session. Open a claimed tab as an observer and resize it without changing the page’s reported viewport. Take over with a key/button held and a gesture in progress; verify former-controller events do not reach the page, state is cleared, and fresh input works. Kill a bridge and verify claims release on server detection without observer promotion. Use focused protocol tests with explicit ordering for stale queued input and disconnect cleanup across multiple claims.

**Verified:** [Control and viewport smoke recipe](GALLIUM_M6_SMOKE.md). Two real windows controlled separate tabs. Observer resize only scaled the image; controller resize changed the viewport in both views. Taking over during a held Shift key and captured drag cleared both, and former-controller input was rejected. Killing the bridge released both of its claims and did not promote the observer. The ordered protocol probe checked stale generations and multi-claim cleanup. Evidence: `/data/gallium/m6.AT9zxxLe/`.

## 7. Reconnect without reviving control or replacing work

Keep the last-viewed session/tab on the server under an opaque reconnect ID. A disconnected window shows offline state and retries transient errors with backoff. Discard input instead of buffering it. Reattach to the last tab as an observer even if unclaimed; if it disappeared, show the current tab list. Distinguish a missing session or server incarnation change from a retryable link loss or SSH that needs attention; stop automatic retries when user action is required. Resume rendering from a fresh baseline.

**Gate (13–16, 21–22, 33):** Break SSH without stopping the server. Verify offline state, claim release, no replay of input attempted offline, and return to the same live tab as observer. Repeat after another window takes control, after closing only the tab, and after destroying the session. Stop/restart the server and verify no replacement session is created. Exercise SSH attention separately. Use fake clocks for retry behavior and explicit server events for ordering; don’t test by sleeping for a fixed interval.

**Verified:** [Reconnect smoke recipe](GALLIUM_M7_SMOKE.md). Real OpenSSH bridge drops released claims, discarded offline input and restored the live tab as an observer, whether it was claimed or unclaimed. A closed last-viewed tab showed the current tab list; destroyed sessions, server restart, missing service and SSH host-key attention stopped automatic retries without creating a replacement. Fake-clock and ordered protocol tests passed, including overlapping resume fencing. Evidence: `/data/gallium/m7.GdqSj3X4/`.

## 8. Pass the three required browsing journeys

Run all three with the release-candidate client and server over OpenSSH. Fix gaps in paint/asset, input and Chromium integration that block these journeys; add deterministic regression pages for issues found on public sites. Keep unsupported behavior visible rather than introducing a pixel fallback. This milestone can begin as soon as navigation works.

**Gate (25–31):**

- **Next.js todo app:** On the server, bind to `localhost:3000`. From Gallium, add, edit, and complete a todo. Edit the fixture’s source and observe Fast Refresh without manually reloading. No app-port forwarding or URL rewriting.
- **Wikipedia:** Open an article, confirm visible content, and scroll to a later section.
- **Hacker News:** Open the front page and follow the first story to its destination. Also verify an ordinary new-tab link remains in the same session; use a deterministic fixture if that day’s story doesn’t provide one.

**Partial; gate blocked:** [Browsing smoke report](GALLIUM_M8_SMOKE.md). Release candidate `m8.qIp4RoRkf` passed the Next.js journey (including Fast Refresh at unchanged `http://localhost:3000/`), Wikipedia scrolling and the same-session new-tab fixture. The Hacker News front page rendered, and clicking the first story reached its destination, but the provider served a “Just a moment…” challenge with out-of-process frame content that Gallium cannot render. A normal ranking recheck still showed the same first story. No challenge bypass or pixel fallback was attempted. Evidence: `/data/gallium/m8.qIp4RoRk/` (`f.refresh.png`, `f.later.png`, `f.newtab.png`, `f.hn.png`, `d.story.png`, `d.story.journal`).

## 9. Measure, package, and rerun the acceptance suite

On the real machine pair, measure input-to-visible latency for scroll, typing (including JavaScript-driven input), and clicks that change the page. Record network conditions and p50/p95 per interaction, including typing during an asset/visual update burst. If visual traffic measurably starves input, test prioritization or separate traffic lanes within the same logical protocol and rerun the same scenario. Comparisons may use local Chromium or an existing external pixel-remoting tool, never a Gallium pixel mode. The maintainer judges feel on a fast LAN; there is no numerical acceptance threshold.

**Gate (1–5, 32–35):** Install the build pair using the documented Linux instructions, rerun the lifecycle, browsing, multi-window, reconnect, mismatch and unsupported-rendering checks, and retain commands, screenshots, and trace summaries. Confirm the desktop shell can be kept out of focused protocol tests and session operations don’t depend on UI automation. Separately record where the best-effort LinkedIn → Google sign-in → Easy Apply flow stops; don’t bypass provider checks or submit an application. This exploration does not gate release.

**Not run:** The [latency fixture and measurement helper](gallium/fixtures/latency/README.md) were prepared and checked against stock Chromium in `adm`. Gallium latency, packaging and release acceptance were not run after the milestone 8 blocker.

## Test evidence

Use a disposable `adm` Wayland workspace for desktop tests, with the real server on the other Linux machine. Wait for explicit readiness/results, save useful artifacts outside the workspace, then destroy it. Use protocol-level tests for ordering and rare failures, not as substitutes for the desktop journeys. Never add full-page pixel streaming, including as a debug tool; local client screenshots are test evidence only. No agent CLI, public SDK, or restart restoration is needed.
