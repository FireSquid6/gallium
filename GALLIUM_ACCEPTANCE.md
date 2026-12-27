# Integrated browsing acceptance — protocol 13

**Historical results.** This run predates removal of the direct `<img>` readback exception. Its image counts and screenshots do not describe current behavior: qualifying readback-denied images now appear gray and send no pixels.

**Passed the representative Linux checks at `030bd4eec80032e86e822d815169981c397a3728`.** English Wikipedia rendered to the footer and back twice. The final pair also passed the fixture probes below. The latency result is a renderer-stage improvement, **not** an end-to-end speedup. This is not a deployment or a general web-compatibility claim.

## Pair and provenance

Private evidence on desktop: `/data/gallium/accept.c3Qzzaqv/` (paths below unless qualified). Build ID `inspect.vsJrIIR4`; SHA-256:

```
1639eb9e6a17fa222dbaeff6da5f61313d2202f27ffa37fc7c9d64cdd5fc3211  gallium_client
c7d1d1756885211dfb0a07356e9d9a8221733a7e7bb32d09bdeb8c1dfdc5f3fc  gallium_server
33244331edfc6fcfc244bad0873f66929d18c2e4791faa37e8f731ce357bd0d9  gallium_extensions.pak
```

Reused binaries, not a clean rebuild. `combined.sha` overlays `../inspect.vsJrIIR4/final.sha` on `../integrate.Ja2E4TSf/build-source.sha`; all 117 paths matched both checkout and `/data/gallium/workspace/src`. Also checked all 170 tracked `gallium/` files and 38 changed Chromium paths (`src.sha`, `extra.sha`, `*.verify`, `verify`). With `gallium/build-env.sh` and recorded `args.gn`, reran `gn gen out/Gallium --threads=4 --fail-on-unused-args`, `gn check out/Gallium '//gallium/*' --threads=4`, `autoninja -C out/Gallium -j 12 gallium` (no work). Both output hashes matched before and after. `identity`, `build.log`, `binaries.sha`, `mini.log`, `client/SHA256SUMS`. Native tests: **18 protocol, 88 client, 41 server, 2 extension**, plus **5 bridge** (`*.tests`).

Minibox-one Wayland client in `adm` `s-c1mmUq`, 1280×720, 1264×606 content, installed sandbox helper. Real strict OpenSSH to desktop, no multiplexing, agent or port forwarding. A fixture route mapped only the fixed bridge command to the private bridge and allowed the opaque fixture's loopback gate POST. Desktop `bwrap` used a checked private `/run/user/1000` bind, private PID namespace, HOME, profile, cache and temp storage, Chromium sandbox and `--site-per-process`. No installed socket, service, profile or release changes. `pair.py`, `wiki.py`, `raw-bridge`, `client/route/ssh`, `pair.log`, `wiki.log`. Destroyed the owned workspace, verified client exit, removed remote staging, stopped both sequential private servers and fixtures, removed private runtime, profiles and notify sockets (`cleanup`). Evidence retained, not a runnable service.

## English Wikipedia, not a local copy

Typed `https://en.wikipedia.org/` in the client; the browser followed to `https://en.wikipedia.org/wiki/Main_Page`. No page edits or scripted scrolling. `adm scroll` at the page, nine batches of +4 and nine of −4 per trip. First trip `top.png` → `step1.png`…`step9.png` → `footer.png` → `settled.png`; repeated with pointer in the gutter (`footer2.png`, `end.png`). The settled footer shows license text, navigation links, **Wikimedia project** and **Powered by MediaWiki** badges. Steps 8, 9 and both settled footers are byte-identical. Both settled returns equal the initial top byte for byte (`evidence.sha`). Temporary loading boxes resolved; the first pass also showed a site hover-preview error because its summary XHR was blocked, not a Gallium rendering warning.

`bridge` passively copied replies before SSH. `wire.py` parses `reply-836894.bin`; `wire.log`, `positions`, `server/test-2-1.log` and `apps.log` separate wire from client presentation. Commit 39 was `waiting` before first paint. **40–89: 50 contiguous successful paints, no error, protected/budget image, missing glyph or missing frame marker**, 6,082,968 paint JSON bytes and 54 image packets (3,235,858 JSON bytes), excluding framing, state and SSH overhead. Settled commits 45 → 68 → 75 → 82 → 89 were presented. These are not latency samples.

The second private server alone used Chromium's anonymous debugging pipe for browser-level `Fetch.enable` interception, **no debugging listener**. `filter.py`/`server/filter.log`: default deny, fixture paths plus HTTPS GETs for the two documents, selected Wikipedia resource scripts/styles and static image paths on listed Wikimedia hosts; excluded score/media patterns and other types. Observed public allows: 2 document requests, 7 scripts, 2 stylesheets, 27 images. Denied login and banner scripts, two pings and the summary XHR. No provider challenge workaround, TLS exception, DOM substitution, arbitrary media or music retrieval. This tests that filtered Main Page layout, not unrestricted browsing or the consumer inspector via CDP.

## Final repeats and their limits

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
