# F5 native acceptance — scoped results

The corrected F5 pair delivered the current Wikipedia crop across fundraiser reflow, accepted input during two independent image stalls, and delivered masked images, active GIF frames, hardware-backed WebGL, clear video and standalone audio. **Not a blanket pass:** the half-opacity crop was protected gray; a cold `clear.html` on Python HTTP was gray and silent despite a full Basic load. The separate instrumented TLS 200 and 206 runs worked. One negative peer lost its connection during teardown. There were audio drops, underruns and short drain tails. These results use the same frozen binaries throughout, not earlier leaf runs.

## Identity and offline replay

Gallium `69b0c510abe293adc113bdc59a5f4a3739c3d56e`, tree `771bef6debe52bc7470d6292ccb3e495b924b29e`, Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`, `69b0c510abe2-final.NkCm75hN`, `gallium/15`. Private `/data/gallium/final.NkCm75hN/RECEIPT` records an incremental build, 684 passes, existing disabled DemuxerOverride excluded. No rebuild, binary substitutions or deployment here.

| File in freeze | SHA-256 |
|---|---|
| `RECEIPTS.sha256` | `6c49a506cb0d6f56731289197d33302f111a9c2d29125922deef1f9fc426e178` |
| `bundle.tar` | `8f510b876622b8958f6230798d48588fffd704f013092ac742c2700a1e3ecc79` |
| `bundle/SHA256SUMS` | `ba37f3f5f63be08b4bfc0ac206a22ddde504be603a4258a81794f13d4d29630e` |
| `bundle/gallium_server` | `d38e642f8eb40eb7893f425dd8e8eb8be1ce1f6406e1a7f5b1fb1c2615e3a351` |
| `bundle/gallium_client` | `e067e976e6ec470674a65634c218a23efcf26b433b90d0f92dce94ac58aeae25` |
| `bundle/provision/server/gallium_bridge.py` | `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676` |

Private evidence `/home/firesquid/f5.EgMWQDMZ/`, `evidence.sha256` (648 files) SHA-256 `ca0ead399fc3958ad7ef1872f2ee57c3ccf2534d25bf7287443b353b4e63fef9`. Keep local: controlled traces contain authorized test PCM. `commands` records the sequence, not a script for replay. These offline checks passed:

```bash
set -eo pipefail
unset PYTHONOPTIMIZE
cd /home/firesquid/f5.EgMWQDMZ
sha256sum -c --quiet evidence.sha256
py=/data/gallium/f2.fdAxk5Ka/py  # interpreter only
for d in wiki gl; do (cd "$d"; "$py" -B check.py | cmp - checked); done
(cd local
 for t in static glyph play receipt; do "$py" -B "$t.py" | cmp - "$t.checked"; done
 "$py" -B checkgif.py | cmp - gif.checked
 cd svg; python3 -B verify.py)
```

`verify`, `before`, `after`: 484 receipt checks, 364 archived source paths, archive, 19 payloads and executable dependencies, equal after address normalization. In **each** guest, `stage` checked the transferred archive before extraction into an empty destination. `{client,server}.{before,after}` checked the manifest digest, all payloads and both `ldd` reports, equal after normalization. The restricted gates logged native ready messages; the Wiki gate recorded selected metadata and display hashes only.

## Isolation and cleanup

Three consecutive disposable Linux KVM pairs, six distinct machine IDs, tmpfs roots, read-only EROFS stores, no host shares. `pair.py`, `pair.log`, `qemu.log`, `transport`: serial Ed25519 pins for management on localhost 24221/24222. Guest-generated client key restricted to `.2` on server. Native client ran strict batch SSH without forwarding or multiplexing, from `192.0.2.2` to `192.0.2.1:22`, using the server serial pin. Guest recording gates wrapped the unchanged staged bridge, not browser fetches.

| Pair | Native source port(s) | Server Ed25519 SHA256 |
|---|---|---|
| `wiki` | 55392 | `IL9XPRzoUUGVZo8EaS3hnWctP9I/KSEacwYeP003Q9M` |
| `local` | 38302, 43632, 44576 | `AQgkIEm5n1l+XJjF2tIIF5R8KFNwg2OPmthhwagg/h8` |
| `gl` | 50094 | `/ojtnm8ytT/W814085UTM20sNKCLTAj+qKq/oh/K1vQ` |

Only the Wiki server had public egress (DNS and public IPv4 HTTPS, not a domain allowlist). Fixture servers were loopback-only in restricted guests. Local TLS used guest HOME NSS and browser-only name mapping. No host trust, driver, privilege, service or sandbox changes. Native screenshots are guest adm Wayland captures, not physical scanout or proof of client acceleration. Wiki client reported `register-nix-paths.service` failed (`boot`); staged dependency checks and native launches worked.

`cleanup`, `local/other.cleanup`, `local/restart`, `pair.log`, `gone`: destroyed `s-AjOILw`, `s-eiCIUa`, `s-CCsiwC`, requested private Pulse exits, browser stops 143, fixture stops 0. Six launcher exits 0. All recorded supervisor, launcher, QEMU and management hold PIDs and `live.y888xbmr`, `live._h8_hmf1`, `live.f360pguq` gone. Keys, profiles and guest trust vanished with the guests.

## Cold Wikipedia Main Page

`wiki/`: 1600×1200, CSS 1584×1086 before navigation. One untouched navigation, no reload, zoom, banner action, retry or manual asset fetch. `requests.early` before End and `requests.return` after Home filtered default-redacted NetLog in the guest session. Main Page GET 10; original HTTP/2 GET 85 `thumb.wikimedia.org/wikipedia/commons/thumb/d/de/Spotify_Wrapped_2025_example.png/120px-Spotify_Wrapped_2025_example.png` (query omitted), no-cors image, 200 WebP, 14,108 filtered bytes. No redirect or cache read seen for that request. No raw public wire or network body retained; not a whole-session count.

`chronology`, `browser.log`, `apps.log`: layer 10 draw 9 at CSS (1191,316); fundraiser reflow moved it to (1191,790) at 12. Input reported 12 → End → footer 17 at Y 2785 → Home → 22 → click. Two demands, each 65,536 + 39,184 encoded characters, four ACKs. `top.png` and `home.png` both reproduce the delivered opaque 105×187 crop at (1199,896), canonical static ID `8291b69c3e9d4eab19ee241cd889f4a77353c52b35f302949d0ead180e7e389a`, tight 78,540-byte RGBA SHA-256 `5d035c20d856295ee4d669e84cff37e6acb9d4cfc8c3d35aa9bf56f859c82eb9`. This is not a WebP hash or second decode. Pre-content errors 4–5; no wire errors 6–22. `footer.png` shows sister projects, languages and legal links, with protected boxes and missing characters.

## Original images, progress and visibility

`local/`: 1280×720. `requests`, `allrequests`, `static.log`, `gif.log`, `browser.log`, `receipt.checked` and `static.checked` correlate browser NetLog source → original load request by isolated navigation, URL, mode, response, type, length, order and observed pixels. These are **different ID spaces**, not a shared numeric key. The network logs do not independently expose a Blink object pointer. The frozen implementation binds the receipt to the selected ImageResource; mismatched generator, forged or retired proof cases belong to the unit tests, not injected native events. `visual` is a prefix of `wire.775`. Checks reconstruct by token, require demand before chunks, receipt/ACK order, canonical IDs, dimensions and exact native crops.

- Original cross-origin no-cors srcset, picture and CSS JPEG: four exact 32² results across 7/8, replacement 10 and four `SecurityError`s. Hidden request 37, no fifth body or full sprite. `opaque.png`, `swap.png`.
- **Committed HTTP crop**, not a data URI: GET 63 → Basic 487690, 200 image/png, 77 bytes, one `/image-crop/sprite.png`, 4×1 file SHA-256 `f55a150f89428c115943ebadd528bc7327e6351abc7f4fa4cab477db96964324`. Commit 14 nearest center, smooth center and whole rows matched all native pixels; smooth contains no red. Canonical IDs `518c5969…`, `c22cb875…`, `798dde03…` in `static.checked`. Half-alpha row protected RGB 229 gray, **not** a rendering pass. Old embedded `data.html` 72 denied all four.
- HTML picture Basic 227 → 487715 and anonymous CORS 233 → 487716 (matching ACAO), both 3,172-byte PNGs, exact distinct 32² bodies at 59, replacement 268 → 487721 at 62. Credentialed 239, redirect 245, wrong decoder MIME 251 and hidden 257 produced no additional body despite page readbacks. Cold 282 → 487723 at 66; warm other document 69 protected, one GET. `select`, `replaced`, `cold`, `warm` captures.
- CSS `/markers` GET 141 → 487702, 144 bytes. Two distinct 32² crops; 38/39/40 show 0/64/0 center marker samples with a new re-cover token, no outer marker, red underneath the translucent neighbor (screen 127,0,128). Clip 46 has 1,536 transparent-black positions outside the exposed center. Full cover/group/transform 49/52/56 no bodies. `/capacity` 43 delivered two fully in-view 512² destinations, 43 messages, 2,097,152 bytes, first masked, second genuinely visible; checked 524,288 pixels.
- `/heavy`: two 512² sources produced two 200² bodies at 20/21 and fresh 34, 160,000 bytes each. First SHA-256 `e84a0cf9ae3f546d7b88fa7d0a25c5ee4e5793588d787716a6c65530b0770dc8`, 40² transparent-black hole under blue, no backing or marker there. Compared 80,000 native image pixels per held/yellow/credit/orange/complete/cached/fresh capture.
- Gate monotonic ns: input reporting 17 at 51640578268 → yellow **19** at 51649922147 (**9.344 ms**), before POST 62227366387 while both HTTP responses were held. First ACK held 62255046059; input reporting 21 at 62899033493 → orange **23** at 62939036884 (**40.003 ms**), before release 71049893185 and last chunk 71072549752. Relay intervals, not display latency. Native 23 presented three times; cache 24, zero new/17 cached. Reload generation 27 retired after 65,536 encoded characters matching a completed prefix. Reset 31 preceded stale release; `reset.png` and `drained.png` identical with no new delivery until 34. Generations 17/27/34: 7/1/7 messages.
- SVG original `split.png` GET 322 → Basic 487729, 182 bytes. `svg/wire.775` exact navigation slice: opaque protected, clean 80 vector → clip → bitmap → gradient, 1,408 surviving and 2,688 transparent-black samples, filter/mask unsupported 83/86. Stock verifier checks all four native crops and no other bodies.
- Private late-paint and glyph toggle variants use HTTP solid green PNGs instead of the old unbound `canvas.toDataURL()` source (`commands`). Hover denied 90/94; clear 95 three 96² green draws sharing one body, fourth gray budget placeholder, no 400² backing. `glyph.checked`: 98 → 101 (+2 px with 24² pending toggle) → 103 return. Exact 31×29 and 60×57 bodies and native placements against independent `ref.*` glyph references, no 136×128 strike. Equal large siblings share; phase changes ID. Clip/cover 106 removed 243/961 nonzero-alpha samples, sibling unchanged. Full cover 110 and transform 114 no glyph body.

## Animated image

`wire.775`, `gif.second` (prefix of `wire.1023`), `gif.checked`: original silent 425-byte `animated-image/signal.gif` SHA-256 `83c2a2b5ceccd7c2b9f94a5d5964856504ccfe570bc937369e5eab04c6a89c68`. One same-origin GET 400 → Basic GIF input 9 request 487740. Version 102 slot 5 actual indices 0/1/2, crop 0,0 96×96. Exact red/amber/green 119–121 presented, captured and clicked. Terminated owned client, reselected same session in a new native process: green 122/123 and click 123, no second GET. Foreign 414 denied 127. Cold 426 → 487744 red 131, warm other document protected 135, one cache GIF GET. Redirect 139, wrong PNG type 143, data 146, CSS 150 and covered 154 denied. Clip 512 → 487756 slot 7 indices 0/1/2 at 158–160, exact left half plus 4,608 transparent-black positions each. No other image bodies or pending chunks in GIF intervals.

## Hardware GL and Canvas

`gl/`: verified prior recipe and matching `glf3.3xgvSW3m/qemu` and defaults. `server-vm`, `pair.py`, `server`: server-only NVIDIA 620.70.06 nixGL/GBM, virtio-gpu-gl-pci, EGL headless renderD128, guest ANGLE gl-egl, `MESA_SHADER_CACHE_DISABLE=true` in browser unit, site isolation and fatal GPU sandbox failures. `hardware`, `gpu`, `sandbox`, `browser.log`: host QEMU 1013524 KVM, NVIDIA and render descriptors, virglrenderer mappings; guest ANGLE Mesa virgl NVIDIA GeForce RTX 5070 OpenGL ES 3.2. GPU 706 renderD128 FDs 58–62. GPU and renderer 764/765 sampled threads Seccomp 2, NoNewPrivs 1, CapEff zero.

`wire.744` SHA-256 `6580cab7b0d2063486a07b3751900af5e499f4b74c74585e42a78c017ec0cb96`, `checked`: WebGL blue 6 → orange 8 → oversized 1025×180 gray denial 10 → fresh blue 13. Canvas2D purple 16 → green 18. Five exact 230,400-byte bodies, each 4,512 transparent-black exclusions under DOM and 53,088 visible pixels checked, stable overlap per pair. Clean 96² at 21 → taint 23 → DOM change 25 gray without new bodies. `zero`: 192,000 private monitor bytes matched zero; upstream broken pipe after `head` closed.

## Authorized clear media only

`local/tls/clear.webm` SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf`, existing packet-copy `audio.webm` `41c2cb5f846aec6883cf2cbc2d6456b19f87eddbe5927ab970b10dde9e2f91e3`. No generated audio, music, protected playback or CDM. Private Pulse null sink `clear` and `clear.monitor` only. Continuous per-leg 48 kHz stereo s16le, 20 ms peak blocks, 50 per sample. `play.checked`, `shots-*/blocks`, `dynamic/shots-covered`, `media.jpg`, `wire.{1023,1264,1303}`. Monitor markers are not instantaneous action boundaries. Decoded video hashes identify 320×180 crop content by page/layer, not unique presentation times.

- **Basic 200 held:** `tls/cases.py`, `cases.http`, GET 529 `/held.webm`, last 256 of 34,187 bytes withheld. `held.prefix`: loadeddata, click reporting 164, playing title, gray through 167, no video/image, authority or PCM. `held.log` idle, attempt and withheld zero. Guest verified TLS control GET `/release` 204 (`barrier`, server monotonic 210627830236–210650502339); browser Basic 799792 completed; first layer 5 at 168, 210650537842. 93 nonempty packets, moving native crops, monitor peaks 5341/5185, pause and paused 3 s seek 0, resume 5363, mute/Stop 0. Separate fresh `/full.webm` 1235 → 534205 200, paused blue layer 16 at 864 then motion and 206 nonempty packets. `first200.log` generic sampler label `denied` is the click name, **not** the outcome (5340; `shots-direct200/ready.png` vs `deniedheld.png`).
- **Basic 206:** 547 → 799794 `/ok.webm`, bytes 0–34186/34187, layer 11 at 203, 62 packets; 5340 → pause/seek 0 → resume 5221 → mute/Stop 0. Fresh dynamic TLS 810 → 534203, full 206, layer 9 at 527 peak 5340 → gray cover 535/reset 541 → paused reveal 545, red seek, resume 5330 → removal 555/reset 559. No video hash, image op, authority or PCM in checked denied intervals. One active block at cover, then [114,546) and [603,end) silent. First dynamic monitor launch stopped on an existing output directory before action; preserved prior shots and restarted separately.
- **Plain HTTP failure retained:** 729 Python HTTP 200 `clear.html` video GET, full 34,187 bytes, Basic log 616913, in-page playing but gray/silent (`original.log`). Cause unresolved. Subsequent `video.html` 743 was a cache read with zero admitted bytes (616915), also gray/silent (`covered.log`). Neither counted as a positive.
- **Standalone audio**, not inferred from AV: original anonymous CORS GETs 755/791 `https://clear.gallium.test:38787` → `https://localhost:38787/audio/{ok,full}.webm`, destination audio, matching ACAO, audio/webm, 206 bytes 0–31468/31469, receipts 258593/258597. No image/video bodies, layer authority or chunks. Claim 2 player **0** delivered 185 nonempty packets, signed −5045 to +5366, bounded lengths, increasing ticks. Peaks play 5342, pause/paused seek 0, resume 5052, mute 0, unmute 5304, active seek 5306, reset 491/fresh 5223/5251, Stop 0. No-cors 774 despite ACAO silent without export. Player 2 claim 2 (36 packets, peak 5342) → peer claim 3 (`wire.1264`, four packets), native observer zero → native claim 4 (29 packets, 5178). One active disconnect block then silent from 235. Worker drops including 33 and client underruns preclude gapless or instantaneous silence claims.
- **Direct AV** anonymous CORS 565 full 206 layer 17 moving, 62 packets, 5460 → pause/seek 0 → resume 5329 → mute/Stop 0. Absent CORS 686 gray/silent. **MSE** 583/588/593 then 598/605/610: init+0+1 → fresh init+2+3 on unbuffered seek (686/8868/8220 → 686/8060/8276 bytes). Layers 23/25 peaks 5133/5101, pause, mute, replacement-ready and Stop zero. Short layer-25 captures matched one frame only. Separate replacement layer 33 had five distinct post-seek matches and peak 5342. Layer 39 play 5442 → pause 0 → resume 5308 → Stop 0. Copied last unit gray/silent.
- **Strict SSH peers:** `pressure`, `probes.log`, `rest.log`, `receipt.checked`. Basic 200/206, CORS and MSE withheld credit, observer/old-owner redaction, takeover, replacement and destruction. One cold cache GET, warm document denied. First MIME denial reached playing/reset but unexpected EOF awaiting session destruction (`wire.1579`); no leaked body, not a clean teardown pass. Separate MIME `wire.1639` and remaining cases exited 0: redirect, unsupported same-origin CORS, split ranges, scaled/clipped, truncation, replacement and navigation. `wire.1830/1860` four held PCM packets each, retirement baselines 741/753, four late credits each, no further authority/bodies. Lifecycle, media, segments, audio, negative, heavy, markers and capacity peers exited 0, including stale Stop/close, two players, missing/wrong/credentialed and copied/covered/reopened source cases.

The exact build's `server.log` passes `MediaExport.StandaloneReceiptVetoAtHandoff` using the final worker predicate and a model write counter, **not** a scheduled native retirement race. Protected-source cases remain model-only. The evidence concerns what crossed the observed boundary, not absence of browser-local decoding, a compromised renderer, withdrawal of bytes already handed off, physical audio or universal page compatibility.
