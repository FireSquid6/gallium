# F4 native acceptance — scoped results, not a blanket pass

The same frozen F4 bytes delivered a current Wikipedia thumbnail, usable input before image completion, masked static and inline pixels, hardware-backed WebGL, moving clear video and standalone audio across distinct Linux guests. **The half-opacity image row did not render** (protected gray, including a variant without the red background). One same-origin video start was gray and silent; a separate fresh run succeeded. There were audio drops and brief drain tails. These limits and the partial-page placeholders below remain. No F3 runtime result counted as an F4 pass.

## Identity and replay

Gallium `b03b65bc37ec48fa0c95252bb47f34023b3cd315`, tree `2e24e4d381be9f3f5d1ac1779d3d68297782860b`, Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`, `b03b65bc37ec-final.zKs2t79B`, `gallium/15`. Private freeze `/data/gallium/final.zKs2t79B/RECEIPT` reports 377 passes, disabled DemuxerOverride excluded, incremental build resumed after timeout, not a clean SDK test. No rebuild or product change here.

| File under freeze | SHA-256 |
|---|---|
| `RECEIPTS.sha256` | `d98d522bb7e88b3c919f24fe5e5aa51c0aae8bfbcdff2dd460469bf2e883d1df` |
| `bundle.tar` | `cf07d9e9048cdc42b67202f2a6b11e177fc33b8772bf3a50e7a155d7335304b7` |
| `bundle/SHA256SUMS` | `c8c45e4fd4015b67784722ea29dc3e82320704152bc18233b5af8664640c32bc` |
| `bundle/gallium_server` | `7d1390244dd94ef476bc3ef77bfd6d4d242d82292462aa8977a64c00d11e468f` |
| `bundle/gallium_client` | `18b65653f10684b0da2f763b4f18dc1e37cc1c81a426c70090b64918f940f046` |
| `bundle/provision/server/gallium_bridge.py` | `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676` |

Private evidence `/home/firesquid/f4.8BOpmfBG/`, `evidence.sha256` (535 entries) SHA-256 `277ed368881831c94719c140ac01fe39496b556002efc39a635df4d4d2cccb20`. Keep local; controlled traces contain test PCM. `commands` records harness details. Offline rechecks from that directory passed:

```bash
set -eo pipefail
sha256sum -c --quiet evidence.sha256
py=/data/gallium/f2.fdAxk5Ka/py  # interpreter only
(cd wiki; "$py" -B check.py | cmp - checked)
(cd local; for test in static glyph play; do "$py" -B "$test.py" | cmp - "$test.log"; done; cd svg; python3 -B verify.py)
(cd gl; "$py" -B check.py | cmp - checked)
```

`before`, `after`: 94 receipt checks, 356 archived source files, archive and 19 payloads, both executable dependencies. Each of six guests checked its own copy before extraction into an empty destination, manifest digest, all payloads and both `ldd` results before and after use (normalized addresses matched). See `stage`, `{client,server}.{before,after}` per directory. Local and GL gates recorded native ready handshakes. Wiki gate retained only selected metadata and display hashes, not a raw wire.

## Transport, isolation and teardown

Three fresh pairs, not a single uninterrupted session. `pair.py`, `pair.log`, `qemu.log`, `transport`: independent NixOS KVM boots with separate machine IDs, tmpfs roots, read-only EROFS stores, no host shares. Each management pin came from the corresponding private serial console. Management ports 24221/24222 were not the app path. Client-generated identity restricted to `.2` on server, server Ed25519 serial pin for `.1`, strict batch SSH, no forwarding or multiplexing. Native SSH ran a guest recording gate around the exact staged bridge, not a fetch proxy.

| Directory | Native `192.0.2.2` source port → `192.0.2.1:22` | Server Ed25519 SHA256 |
|---|---|---|
| `wiki` | 53126 | `PkpTL57Y1cHxWmwnVURly9rt5pjjew6MR3Lw4nh6Qx0` |
| `local` | 49930, 43062, 37422 | `eol8rIfX3nr7YX3pKBrcuphF8A1XhHmND22PBvX4NSU` |
| `gl` | 60802 | `mv/xXlxIRAxp05p/mwjDFkwICclVq+NV8/xN3PMoeLY` |

Only Wiki server had external networking (DNS and public IPv4 HTTPS, not a domain allowlist). Both fixture pairs restricted; loopback sites, test TLS CA only in disposable guest HOME NSS. `local/initial.log`: first sites unit failed importing the omitted opaque fixture server; staged that file and restarted sites before navigation. No host trust, driver, service, privilege, sandbox or deployment changes. Guest adm native Wayland screenshots, not physical scanout; client EGL errors, no client acceleration claim.

`cleanup`, `pair.log`, `gone`: destroyed `s-9CgYTt`, `s-atLBVv`, `s-SbfRfo`, requested private Pulse exits, browser stops 143, fixture units 0. All six launchers exited 0. Recorded supervisor, launcher, QEMU and management hold PIDs and `live.f33h03ei`, `live.v4rb0eh9`, `live.0h762e7m` gone. Guest keys, profiles and guest-local trust vanished with the guests; private evidence and existing Nix outputs remain.

## Cold Wikipedia Main Page

`wiki/`: 1600×1200, CSS 1584×1086 before navigation. One untouched navigation; no reload, zoom, banner action, retry or second manual fetch. `requests.early` filtered from default-redacted NetLog before End: Main Page GET 10, original HTTP/2 GET 85 `thumb.wikimedia.org/wikipedia/commons/thumb/d/de/Spotify_Wrapped_2025_example.png/120px-Spotify_Wrapped_2025_example.png` (query omitted), no-cors, destination image, WebP 200, 14,108 filtered bytes, no redirect/cache read seen. Post-stop `net.json` was empty and that parse failed; the earlier record does **not** establish a whole-session request count. No public network body or raw public wire retained.

`chronology`, `apps.log`, `browser.log`: draw 10 on layer 10 at CSS (1191,316), commits 11–12 updated layer 11. Top input reported 12 → End, footer 18 at Y 2191 → Home, return 23 → click. Draws 22–23 brought the same thumbnail back. Two demands, two chunks each, four ACKs. `top.png` and `home.png` independently reproduce the delivered opaque 105×187 crop at (1199,422), canonical static ID `8291b69c3e9d4eab19ee241cd889f4a77353c52b35f302949d0ead180e7e389a`, tight 78,540-byte RGBA SHA-256 `5d035c20d856295ee4d669e84cff37e6acb9d4cfc8c3d35aa9bf56f859c82eb9`. This is not a WebP hash. Pre-content errors 5–6, **no wire errors 7–23**. Protected boxes and missing footer characters remain; no fundraiser reflow observed.

## Controlled static, timing and lifecycle

`local/wire.738`, `wire.925`, `wire.1416`, `static.log`, native 1280×720. Checks reconstruct pending bodies by token, canonical digest, dimensions, demand and receipt order; the retired prefix is compared to the matching completed body. The controlled wire tests establish what crossed this boundary, not absence of browser-local decoding or revocation of previously shown pixels.

- Cross-origin srcset, picture, CSS sprite and replacement 7/9: exact 32² delivered bodies and screenshot pixels, four `SecurityError`s. `sites.log` includes the hidden no-cors request, but no fifth hidden draw/body or full sprite. Crop 12 nearest center and whole rows exact; smooth draw present, not a filtering fidelity claim. Half-alpha 240×120 row `protected-image`, screen RGB 229 gray. Same at 693 removing the red background. This differs from F3; not counted as positive opacity support.
- Current `delayed-image/server.py` as `delay.py`, `/heavy`: two 512² sources produced only two 200² bodies, 160,000 bytes each, first with a 40² transparent-black hole under blue. No original backing or center marker there. Both complete transfers matched exactly. 80,000 native image pixels checked per held, yellow, credit, orange, complete, cached and fresh capture.
- Gate monotonic ns: mouse reporting 15 at 48986062780 → yellow 16 at 48992559025 (**6.496 ms**), before POST 58005361134 with both HTTP responses held. First ACK held 58042331112; input reporting 17 at 58679690960 → orange 18 at 58715120923 (**35.430 ms**), before release 70755879937 and last chunk 70782938898. These are input-to-result relay intervals, not display latency. Native presents and captures confirm usable updates while gray, replay of 18, cache 19/20 (0 new, 17 cached). Generation 23 retired after 65,536 encoded characters; reset 26 before stale release, `reset.png` and `drained.png` identical, fresh 29/30 complete. Generations 15/23/29: 7/1/7 messages.
- `/markers` 34–36: two distinct 32² crops, no outer edge marker, hidden marker counts 0 → 64 → 0 with new re-cover token; translucent neighbor retained red underneath and displayed RGB (127,0,128). `/capacity` 39/40: both 512² destinations fully in view, 2,097,152 bytes, 43 messages, first masked, second genuinely fully visible. All 524,288 screenshot pixels checked. Separate clip 678 padded off-crop samples with zero; full cover, group and transform 682/686/690 protected without bodies. Late-paint hover 45/47 denied; cleared 48 three 96² green draws share one body, fourth budget gray, no 400² backing.
- GIF 52–54 exact red/amber/green bodies, presentation and clicks. Native termination and reselect same session, green 55/56 and click 56; cross-origin unsupported 60. `local/svg/wire.925` is the SVG navigation slice: opaque protected 64, clean 68 vector → clip → bitmap → gradient, 1,408 exact surviving and 2,688 transparent-black samples; filter/mask unsupported 71/74. Stock verifier checks all four 96×80 crops and no other bodies.
- `glyph.py`, `glyph.log`: 77/78 → 80 → 81 phase shift +2 and return, 24² green pending image. Exact F4 31×29 and 60×57 per-placement bodies against prior independent `glyph.bIE56OAh/ref.*` references, not a transported 136×128 strike. Equal large siblings share; changed phase changes large ID. Clip 84 removes 243 nonzero-alpha pixels, cover removes 961, sibling unchanged. Full cover 88 and transform 92 no glyph image bodies. Native crops matched references, including clipping and cover.

## GPU and Canvas

`gl/`: same frozen payload, separate restricted hardware pair. Verified prior `glx.lbSb4g2r` recipes; `server-vm` uses the matching `glf3.3xgvSW3m/qemu` and defaults, NVIDIA 620.70.06 nixGL/GBM, libglvnd and libdrm scoped to server QEMU. `hardware`: QEMU 854080 KVM, renderD128, NVIDIA descriptors and virglrenderer mappings. Guest browser unit `MESA_SHADER_CACHE_DISABLE=true`, normal gl-egl, fatal GPU sandbox failures and site isolation. `gpu`, `sandbox`, `browser.log`: ANGLE Mesa virgl NVIDIA GeForce RTX 5070 OpenGL ES 3.2, GPU 683 actual guest `/dev/dri/renderD128` FDs 58/59; GPU and renderers 741/742 all sampled threads Seccomp 2, NoNewPrivs 1, CapEff 0.

`wire.718` SHA-256 `a6fbc0fad84ad37f3aa6a40e8e657eefa76cd9af0d377523be8a8ead6350181e`, `checked`: WebGL 6 blue → 8 orange → 9 oversized 1025×180 gray denial → 12 fresh blue. Canvas2D 15 purple → 16 green. All five 230,400-byte bodies and IDs exact, **4,512 transparent-black samples under DOM and 53,088 visible pixels compared per positive**, unchanged overlapping DOM crop per pair. Clean 19 → taint 21 → DOM update 23 gray, no further image bodies. Private monitor prefix compared to 192,000 zero bytes; upstream broken pipe after `head` closed.

## Authorized clear media only

`local/tls/clear.webm` SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf` and existing packet-copy `audio.webm` `41c2cb5f846aec6883cf2cbc2d6456b19f87eddbe5927ab970b10dde9e2f91e3`. No generation, music, protected inputs, CDM or real sound. Only client private Pulse `clear` null sink and `clear.monitor`, continuous 48 kHz stereo s16le, 20 ms blocks, 50 per reported sample; `direct.log` sampled buffer/sink latency 19,888/3,449 µs, not end-to-end latency. `play.py`, `play.log`, `m.jpg`, `shots-*`, `requests`, `allrequests`, `browser.log`. Decoded video matched 320×180 native crops by page/layer and hash, not unique paint time. Audio worker drops (including 33) and drain tails preclude perfect continuity or instantaneous silence claims.

- **Standalone `<audio>`**, not inferred from video: original anonymous CORS GETs 461/497 `https://clear.gallium.test:38787` → `https://localhost:38787/audio/{ok,full}.webm`, destination audio, matching ACAO, audio/webm, both complete 206 bytes 0–31468, 31,469 filtered, browser receipts 762705/762709. `wire.925`: no image/video bodies, layer authority or chunks in audio intervals. Controller claim 2/player **0** delivered 185 nonempty signed PCM packets (−5045 to +5366), bounded lengths and increasing ticks, reset baseline 362. Monitor peaks play 5341, pause/paused seek 0, resume 5260, mute 0, unmute 5203, active seek 4995, reset/fresh 5448/5271, Stop 0. Request 480 no-cors despite ACAO played in-page with no export, zero. Player 2 native claim 2 (37 packets, peak 5341) → peer claim 3 (`wire.1077`, four packets), native observer zero → native claim 4 (29, peak 5066). Disconnect one active block then silence from block 237.
- **Direct AV** 274 anonymous CORS full 206, 34,187 bytes, layer 5 moving, 62 nonempty PCM packets. Peaks play 5340, pause and paused 3 s seek 0, resume 5238, mute and Stop 0. Absent CORS 395 gray and silent.
- **Segmented** 292/297/302 then 307/314/319: init+0+1 → new init+2+3 on unbuffered seek (686/8868/8220 → 686/8060/8276 bytes). Layers 11/13 peaks 5279/5207, paused, muted, replacement-ready and stopped zero. First short post-seek captures all matched one frame. Separate replacement 332/337/342 → 347/354/359 layer 21 showed five distinct post-replacement frame matches and peak 5195; layer 27 play 5353 → pause 0 → resume 5309 → Stop 0. Copied last unit gray and silent.
- **Same-origin**: first Python HTTP 200 `clear.html` in-page playing but gray/silent (`original.log`), cause not isolated. Fresh Bun TLS same-origin 900 full 206, view 25 layer 9 moving, 5340 → pause/seek 0 → resume 5081 → mute/Stop 0. Dynamic `video.html` variant using the same clear file: 304 play 5340 → 312 gray cover, 316 covered reset → 320 paused reveal, red seek, resume 5330 → 330 removal, 334 reset. No video hash, image op, authority or PCM in checked denied intervals. One active block at cover, then blocks [114,548) and [606,end) silent. No retroactive withdrawal of in-flight data claimed.
- `probes.log`: strict client-guest lifecycle, media, segments, audio, negative and image peers all exited 0. Stale close/Stop, observer/former-owner redaction, takeover, withheld credit, reset/replacement/destroy, two players denied, absent/missing/wrong/credentials/redirect/split/MIME negatives, half/copied/covered/in-place/reopen/reuse denied. These supplement, not replace, the native evidence.
