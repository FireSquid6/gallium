# Integrated browsing acceptance — protocol 13

**Corrected renderer — `3fa558e2a0e4a9eb4502d1f66d6b45fa862790c3`.** The native Linux checks below passed on build `redact.7JIygY3D`. Readback-denied images are gray, including direct `<img>` draws. Wikipedia was navigable to the footer and back **with protected images hidden**, not fully rendered. These are representative checks, not deployment, hardware, performance or general compatibility results.

## Corrected pair and evidence

Private desktop receipts under `/data/gallium/`: `native.bAtuo5sD/` for this rerun (default below), `redact.7JIygY3D/` for the preceding build, image and Wikipedia tests on the same bytes. SHA-256 (`stage.sha` in both):

```
dee53b8577f0b7df3be69f07f7380744230b3d4fba52769ef9584a766bf74398  gallium_client
55cf08bf830ccc135a5e5684160732993bb7aefa6e58634e86d7ebb9ae3dab7e  gallium_server
33244331edfc6fcfc244bad0873f66929d18c2e4791faa37e8f731ce357bd0d9  gallium_extensions.pak
a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676  gallium_bridge
```

Reused, not rebuilt. HEAD and origin/main matched. All 208 manifest entries (170 Gallium, 38 other paths) matched both checkout and `/data/gallium/workspace/src`; compared `args.gn`, checked output and staged hashes, reran `gn gen out/Gallium --threads=4 --fail-on-unused-args` and `gn check out/Gallium '//gallium/*' --threads=4` (`provenance`, `identity`, `gn.log`, `mini*.log`, `server-final.log`). Prior `redact.7JIygY3D/{final.log,*.tests}`: 18 protocol, 88 client, 41 server, 2 extension and 5 bridge tests.

Minibox-one `adm` **s-Xzmowl**, Wayland 1280×720, installed sandbox helper. The client used strict OpenSSH with forwarding and multiplexing off; `client/route/ssh` substituted only the fixed bridge command for the private bridge. Desktop `bwrap` checked the private runtime inode and isolated PID namespace, HOME, cache, temp and profile. `READY=1`, UID-owned 0600 socket, `--site-per-process`, nested renderer PIDs, NoNewPrivs 1 and Seccomp 2 (`run`, `raw-bridge`, `pair.py`, `pair.log`, `sandbox`). No installed service, profile, host trust or human desktop changes. `events` records native actions; screenshots below use `.png`. See `apps.log`, `server/*.log`, `pair.err`, `evidence.sha` and `cleanup`. Destroyed the workspace and verified client and private Pulse exit; stopped servers and fixtures, removed staging, runtime, keys, isolated NSS and profile.

## Native actions on the corrected pair

- **Video and audio.** `https://clear.gallium.test:38787/clear.html` used the existing [nonmusical VP8/Opus fixture](gallium/fixtures/media-rendering/CLEAR.md) (`fixture.sha`, `streams`). A disposable CA signed a leaf for that host and localhost; only the server's private HOME NSS trusted it. Both range requests returned 206 (`tls.log`); no exception. Private PulseAudio 17 had only `clear` and `clear.monitor`; `playing.sink` identifies `gallium_client`. `samples` records label, signed 16-bit sample count, peak, RMS and active 20 ms blocks, not audio. Each observation covered 96,000 stereo-interleaved samples. `ready` blue and silent → Play (`play1`, `play2`, moving square, peak 5235, 50/50 blocks) → Pause (`pause` and `frozen` byte-identical, zero) → Seek (`seek`, also blue `reload` to red `red` at 3 s, zero) → replay peak 5506 → moving muted video (`muted`, `muted2`, zero) → unmute peak 5185 → Stop (`stop`, emptied, no picture, zero). `cross` and `redirect` showed gray while playing and zero after positive controls. Silent `video` → `silentseek` → `silent1`/`silent2` moved with DOM overlay and zero playback sample. Warm reset retained sound; new tab silenced it, closing that tab restored it, server disconnect silenced it (`warm`, `tab`, `resumed`, `disconnected`). Not physical speaker output or a claim of gapless playback.
- **Files.** `choose` → Cancel (`canceled`, no POST or staging); `home` selected `fixture.bin` with no staging before Open. `uploaded` showed Exact fixture.bin, POST `/check` 204 and one 0600 file under a 0700 transfer directory. `save` had a blank filename; `savecancel` left no destination. `named` → `saved` published 0600 `downloaded.bin` only after Save. Source, staged upload and download were each 65,536 bytes, SHA-256 `7daca2095d0438260fa849183dfc67faa459fdf4936e1bc91eec6b281b27e4c2`; source and download also passed `cmp` (`staging`). Oversize and redirect published nothing. Truncation did open Save: first cancelled, then independently retried with `truncated.bin` (`shortnew` → `rejected`, Transfer cancelled, no file, one `/short` request for that attempt). `filesreset`, `reset.log`, `shortfinal`: socket only after reload and failed save. HTTP GET can precede approval; local publication cannot be inferred from GET.
- **Permissions.** `permission` showed no-activation `NotAllowedError / prompt`. Clicked Get screen details and the browser's `127.0.0.1:38805` document-only buttons: `pdismiss` → `dismissed` (`NotAllowedError / prompt`), `pdeny` → `denied` (`NotAllowedError / denied`), fresh `?allow` document `fresh`, `pallow` → `allowed` (`Screens: 1 / granted`). Next document `next` returned to no-activation prompt. This is the fixture's real `getScreenDetails()` result for one virtual display.
- **Development extension.** Same private snapshot and profile, no injected test script. Without flag, `default` document 1 absent. With `--gallium-development-extension`, `match`, `match2`, `matchedreset` showed expected `kfbmhdmcdjflnbohnhcgnenefalhpcde` on documents 2 and 3, including reload and warm reset. Numeric host `wrong` 4 absent; `framed` 5 reported absent from matching cross-site child 6 (`/parent` and `/frame`). `return` 7 positive. After the private disable trigger and completed unload/write in `server/enabled.log`, reload `disabled` 8, `numeric` 9 and `disabledreturn` 10 absent. Removed trigger, restarted with flag: `restart` 11 absent, `server/restart.log` disabled, identical profile inode, snapshot and preference hashes (`profile`, `ext.sha`). Separate local `extension.log` also covers malformed preferences.
- **DevTools.** F12 `inspector`, selected `button#mutate` (`selected`), clicked Mutate and log (`mutation`), refreshed DOM and console (`refresh`, three main messages), filtered `yellow` (`filtered`, one warning). Reload closed the panel and restored the original document (`devsettled`); reopened and explicitly closed (`devopen`, `devclose`).

## Complementary checks on the same hashes

`probes.log` and `scroll.probe` are **SSH protocol peers**, not substitutes for those UI actions. Passed nested input, overlay and wheel targeting, prefetch acknowledgments and release, resize, stale claims, takeover, disconnect/resume, permission observer and token fencing, transfer bounds and cancellation, HTTPS media credit/reset and controller changes, inspector scope and revocation. A separate private launch served the warm-scroll fixture on 38795 after file tests; culled/restored paints matched full resets.

**Earlier exact-pair receipts, not a second public visit:** `redact.7JIygY3D/probes.log` covers direct full/cropped placeholders without image bytes, taint and masked pixels, navigation/resize, withheld credit and exact 2,097,152 RGBA bytes after reset. See `direct.png`, `mixed.png`, `swapped.png`. The filtered English Wikipedia Main Page (`server/filter.log`, debugging pipe) showed the protected-image warning and gray boxes at top; footer badges visible. `down6.png` equals `footer.png`, `back.png` equals `top.png` byte for byte. Rechecked `wire.py` against retained replies (`native.bAtuo5sD/wire-reviewed`): `reply-868683.bin` commits 7–57 form a successful paint chain after initial waits; `wiki-apps.log` presents 57. This does not repeat every earlier partial-frame, delayed-image UI or latency experiment.

## Historical run before the readback correction

The remaining sections describe **older builds only**. Their image counts, full-render claims and screenshots do not describe the corrected pair.

**Passed the representative Linux checks at `030bd4eec80032e86e822d815169981c397a3728`.** English Wikipedia rendered to the footer and back twice. The final pair also passed the fixture probes below. The latency result is a renderer-stage improvement, **not** an end-to-end speedup. This is not a deployment or a general web-compatibility claim.

### Historical pair and provenance

Private evidence on desktop: `/data/gallium/accept.c3Qzzaqv/` (paths below unless qualified). Build ID `inspect.vsJrIIR4`; SHA-256:

```
1639eb9e6a17fa222dbaeff6da5f61313d2202f27ffa37fc7c9d64cdd5fc3211  gallium_client
c7d1d1756885211dfb0a07356e9d9a8221733a7e7bb32d09bdeb8c1dfdc5f3fc  gallium_server
33244331edfc6fcfc244bad0873f66929d18c2e4791faa37e8f731ce357bd0d9  gallium_extensions.pak
```

Reused binaries, not a clean rebuild. `combined.sha` overlays `../inspect.vsJrIIR4/final.sha` on `../integrate.Ja2E4TSf/build-source.sha`; all 117 paths matched both checkout and `/data/gallium/workspace/src`. Also checked all 170 tracked `gallium/` files and 38 changed Chromium paths (`src.sha`, `extra.sha`, `*.verify`, `verify`). With `gallium/build-env.sh` and recorded `args.gn`, reran `gn gen out/Gallium --threads=4 --fail-on-unused-args`, `gn check out/Gallium '//gallium/*' --threads=4`, `autoninja -C out/Gallium -j 12 gallium` (no work). Both output hashes matched before and after. `identity`, `build.log`, `binaries.sha`, `mini.log`, `client/SHA256SUMS`. Native tests: **18 protocol, 88 client, 41 server, 2 extension**, plus **5 bridge** (`*.tests`).

Minibox-one Wayland client in `adm` `s-c1mmUq`, 1280×720, 1264×606 content, installed sandbox helper. Real strict OpenSSH to desktop, no multiplexing, agent or port forwarding. A fixture route mapped only the fixed bridge command to the private bridge and allowed the opaque fixture's loopback gate POST. Desktop `bwrap` used a checked private `/run/user/1000` bind, private PID namespace, HOME, profile, cache and temp storage, Chromium sandbox and `--site-per-process`. No installed socket, service, profile or release changes. `pair.py`, `wiki.py`, `raw-bridge`, `client/route/ssh`, `pair.log`, `wiki.log`. Destroyed the owned workspace, verified client exit, removed remote staging, stopped both sequential private servers and fixtures, removed private runtime, profiles and notify sockets (`cleanup`). Evidence retained, not a runnable service.

### Historical English Wikipedia run, not a local copy

Typed `https://en.wikipedia.org/` in the client; the browser followed to `https://en.wikipedia.org/wiki/Main_Page`. No page edits or scripted scrolling. `adm scroll` at the page, nine batches of +4 and nine of −4 per trip. First trip `top.png` → `step1.png`…`step9.png` → `footer.png` → `settled.png`; repeated with pointer in the gutter (`footer2.png`, `end.png`). The settled footer shows license text, navigation links, **Wikimedia project** and **Powered by MediaWiki** badges. Steps 8, 9 and both settled footers are byte-identical. Both settled returns equal the initial top byte for byte (`evidence.sha`). Temporary loading boxes resolved; the first pass also showed a site hover-preview error because its summary XHR was blocked, not a Gallium rendering warning.

`bridge` passively copied replies before SSH. `wire.py` parses `reply-836894.bin`; `wire.log`, `positions`, `server/test-2-1.log` and `apps.log` separate wire from client presentation. Commit 39 was `waiting` before first paint. **40–89: 50 contiguous successful paints, no error, protected/budget image, missing glyph or missing frame marker**, 6,082,968 paint JSON bytes and 54 image packets (3,235,858 JSON bytes), excluding framing, state and SSH overhead. Settled commits 45 → 68 → 75 → 82 → 89 were presented. These are not latency samples.

The second private server alone used Chromium's anonymous debugging pipe for browser-level `Fetch.enable` interception, **no debugging listener**. `filter.py`/`server/filter.log`: default deny, fixture paths plus HTTPS GETs for the two documents, selected Wikipedia resource scripts/styles and static image paths on listed Wikimedia hosts; excluded score/media patterns and other types. Observed public allows: 2 document requests, 7 scripts, 2 stylesheets, 27 images. Denied login and banner scripts, two pings and the summary XHR. No provider challenge workaround, TLS exception, DOM substitution, arbitrary media or music retrieval. This tests that filtered Main Page layout, not unrestricted browsing or the consumer inspector via CDP.

### Historical repeats and their limits

`probes.log` and `server/test-2-0.log` are the strict SSH fixture run **without** a debugging pipe. Probes ran from minibox-one using the protocol peer, not clicks in native dialogs. The separate native UI run used the same binaries.

- **Partial rendering:** `left.png`, `blocked.png`, `sibling.png`, `restored.png`: an unsupported child alone became gray; parent overlay survived, right child advanced to Revision 1, left returned. Wire 13 `missing-frame`. The independent sweep `/?blend` remained unsupported (26, `negative.png`), then navigation recovered. Not all unsupported content is isolatable: even initial child assembly showed a transient unsupported at 10 before 11 succeeded. This precedes Wikipedia.
- **Images:** both `/heavy` bodies held; yellow click painted first, then both split-color images and blue overlay (`held.png`, `clicked.png`, `heavy.png`). Held `/stale` → `/reset` → release left New document intact (`stale.png`, `reset.png`; cancelled request broke the fixture write in `wiki.err`). `image_test.py … heavy` withheld credit, reset mid-transfer and checked all 2,097,152 RGBA bytes. Still 1 MiB per image, 2 MiB deferred total, not unbounded image support. `opaque_test.py` checked display versus canvas taint, denied content, navigation and resize gaps.
- **Input and scrolling:** `frame_input_test.py` verified direct/nested click, focus, typing, overlays, independent wheels, replacement, observer, takeover and stale claims. `scroll_test.py` matched warm culled/restored paints to full resets. `prefetch_test.py` passed eight acknowledgments including bounds, release and one click. `control_test.py` and `reconnect_test.py` covered multiple claims, resize, disconnect, explicit takeover and overlapping resume.
- **Media:** `media_test.py` on loopback [CLEAR](gallium/fixtures/media-rendering/CLEAR.md), existing silent motion plus transcoded Chromium pink-noise fixture, not synthesized audio. Playback produced bounded PCM and increasing ticks; reset, withheld credit, takeover, observer silence and destruction passed. Native pause/seek/mute/stop, motion and isolated sink samples are **earlier** evidence. Same-origin clear VP8/Opus subset, not DRM, arbitrary codecs, gapless audio or device testing.
- **Files and permissions:** `files_test.py` exact 64 KiB upload/download, rejected bad names/sizes and truncation, fenced takeover/navigation. `permissions_test.py` dismissal, denial, document-scoped virtual `getScreenDetails` grant, observer exclusion, stale token, reset, navigation, takeover and disconnect. Not general local filesystem or device access.
- **Extensions:** separately reran `extension_smoke.py` against this server over its own private local Unix socket (`extension.log`): default off, opt-in native development snapshot, match/reload, isolated world, wrong host and child exclusions, disable, malformed prefs rejection and disabled restart. Earlier SSH UI evidence below; not general extension support.
- **DevTools:** `devtools_test.py` verified main DOM refresh, console scope, no child, form-value or replay leakage in the fixture, bounded events and revocation on close, reset, navigation, observer/takeover, resume and tab close. Native panel evidence below uses these exact hashes. No full DevTools, privileged evaluation or general debugging endpoint.

## Earlier milestone evidence

Directories relative to `/data/gallium/`. These are the independent milestone runs, **not** claims that every visual, negative or performance check was rerun on protocol 13.

| Revision | Evidence directory / build ID | Evidence to inspect |
|---|---|---|
| `d6fdfc6213` | `fourth.UXyz51gf` / inherited `footer-kQdGcnt1` | `REPORT.md`, `*.sha`, `final.build`, `pixels`, `pooled`, `metrics` |
| `f18ec0def4` | `sweep.pmuX8zvW` / `sweep-root-pmuX8zvW` | `root.build`, `root.hash`, `root.journal`, `proof.png`, `negative.png`; later bounded sweep replay supersedes the original placeholder |
| `b210679bbc` | `capacity.Pb72derC` / `capacity.Pb72derCc` | `c.build`, `c.sha`, `c.pixels`, `stale.png` |
| `5c9e377e18` | `frameinput.Sf5nyOE1` / `frameinput.Sf5nyOE1e` | `e.build`, `e.sha`, `e.sandbox`, `e.regressions` |
| `7510ed657d` | `clear.Irvcreux` / `clear.Irvcreuxj` | `j.log`, `j.sha`, `j.grid.png`, `j.denial.png`, `audio.jsonl`, CLEAR above |
| `7048367733` | `files.jEaWHjPF` / same | `gn.check`, `final.sha`, `final.test`, `final.upload.png`, `final.saved.png` |
| `509851c539` | `perm.eUR8m8qb` / same | `gn.check`, `final.pair`, `final.test`, `final.{allowed,denied,dismissed}.png` |
| `14abb09915` | `integrate.Ja2E4TSf` / same | `check.log`, `binaries.sha`, `*-native.log`, `adm.tar`, [extension scope](GALLIUM_EXTENSIONS.md) |
| `030bd4eec8` | `inspect.vsJrIIR4` / same | `RESULTS.md`, `final-check.log`, `out.sha`, `*4.png`: F12, DOM selection, mutation, refresh, filtered console, reload and close |

**Round 4:** instrumented `97428a4f9f` vs that baseline plus single-serialization change, 3 × 40 warm alternating wheel transitions per arm. Nearest-rank p50/p95 ms: write **6.332/7.216 → 4.991/5.559**, encode **11.771/12.955 → 10.216/11.391**; browser parse 8.746/9.827 → 8.817/10.183, client apply 5.386/10.458 → 5.324/9.691. Separately, input RPC to matching screenshot including polling **165.666/187.655 → 162.635/191.004**; visible p95 worsened. Application JSON 321,103 → 321,107 bytes (decimal ID widths); matching ready/restored pixels and reset comparisons. No production, cold-load or scanout inference.

The exercised path remains client replay of validated post-layerization paint, not server page pixels. No changes to validation, isolation, resource caps or authority were made for acceptance. These tests do not prove security against a compromised browser or eliminate every timing race.
