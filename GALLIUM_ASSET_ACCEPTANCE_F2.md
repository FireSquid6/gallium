# Frozen F2 — scoped native asset acceptance

**Pass for the cases below.** On the first and only cold English Main Page visit, the selected cross-origin photo matched the delivered pixels exactly, both at the top and after returning from the footer. Other images remained protected. No fundraiser appeared on this visit, so this is **not** a repeat of the earlier banner shift. The [F non-pass](GALLIUM_ASSET_ACCEPTANCE.md) stands. No F or development-build result is counted here.

## Pair and audit trail

`e06f740bcfda994c412ad76687c2d0fd961c1681`, Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`, `e06f740bcfda-final.zDruUfa7`, `gallium/14`. Desktop `/data/gallium/final.zDruUfa7/RECEIPT`; verified all 426 `RECEIPTS.sha256` entries, the disposable desktop bundle (19 files), and the minibox copy (all 18 except the server), including paks, before launch and both copies again after use. `ldd` resolved both executables. An initial uncompressed transfer was cancelled before launch; only the verified replacement ran.

| File | SHA-256 |
|---|---|
| `gallium_server` | `72b2b22ab7c548b36c61d74f41dabcb3247f13b60de032cb1bed8b9fdf825499` |
| `gallium_client` | `fb4d46a2952fd05ced88f714f33321ad8f169f4de382b5475b994ec1ec08d5c4` |
| `provision/server/gallium_bridge.py` | `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676` |

Private desktop evidence: `/data/gallium/f2.fdAxk5Ka/`, 350 files, `evidence.sha256` SHA-256 `a14482c70355922e8dc05714b7b98e3216930ec6c35baa180b540fe7579fec32`. From there:

```sh
sha256sum -c --quiet evidence.sha256
./py -B wiki-check.py | cmp - wiki-check
./py -B verify.py | cmp - verified
./py -B render.py | cmp - render.log
```

`py` points to local Nix Python with Pillow; SVG checks use ImageMagick. See `receipt.verify`, `bundle.sha`, `local.verify`, `mini.verify`, `after`, `mini.after`. `apps.log` records raster and Views presentation, not physical scanout. `wire.*` is **controlled fixtures only**: protocol events including authorized test assets and test PCM, not SSH traffic or network response bodies. Keep local. Commit numbers restart by server. Screenshots are native adm captures, not browser screenshots.

## Wikipedia — untouched cold visit

Minibox-one adm `s-vu9sPE`, normal 1600×1200 Wayland window, negotiated 1584×1086 CSS before navigation. Fresh desktop profile. No retry, reload, zoom, banner action, special layout, secondary fetch or opaque response extraction. `actions`, `main`, `net`: default-redacted NetLog, one `GET https://en.wikipedia.org/wiki/Main_Page` (10). Original request 79 to `thumb.wikimedia.org/wikipedia/commons/thumb/9/9c/Icecore_4.jpg/250px-Icecore_4.jpg`: one HTTP/2 GET, `no-cors` image, HTTP 200 WebP, 13,036 filtered bytes, no redirect or cache read. This count is not a body hash.

`gate.wiki` recorded metadata and checked the demanded 171×114 rendition twice. It verified the canonical serialized static ID `25811b36bf1220bd7bcbad30f8ef6679d0b83843cb733968e67f11e3de1df38d`, decoded 77,976 fully opaque RGBA bytes, SHA-256 `7a8eeb3f1239d05df8bb6b737f079e2988b86006f0535cdef93477701ce2f704`. Full-source draw at CSS (53,324), screen (61,430). `pixels.py` → `pixels`: all 19,494 pixels equal in **each** of `top.png` and `home.png`, zero channel error. Tight scratch removed; `wiki-check.py` independently reconstructs both receipts from the screenshots against `chronology`. No raw Wiki wire or NetLog retained.

| Screenshot | Client present / export source | Scroll Y | Export glyphs / images / placeholders |
|---|---|---:|---:|
| `top` | 16 / 14 | 0 | 3128 / 3 / 1 |
| `footer` | 23 / 30 | 2757 | 2084 / 0 / 12 |
| `home` | 31 / 44 | 0 | 3128 / 3 / 1 |

End reported 16, Home 23, final click 31. `server/wiki.log`, `chronology`, `apps.log`, `wiki.jpg`: zero `missing-glyph` ops observed, visible partial-rendering warning and protected boxes, **zero wire errors across page commits 8–31**. The server logged error flags before content (4, 6, 7) and at requested process-group termination (32, source 0, zygote/network shutdown), not during that traverse. No claim that all images or other layouts work.

## Controlled rendering — same binaries, 1280×720

- **Static and crop**, `wire.688753`: `static` 10 → `clicked` 14, four `SecurityError` results. Two origins, direct, 1x srcset, 2x picture corner, CSS sprite and cyan replacement. All four 32² crops per state matched demanded bodies and expected colors with adjacent white backing. Hidden JPEG fetched, not drawn. `crop` 17: one 4×1 asset, nearest center, half-opacity and whole sprite checked pixelwise; smooth row visually inspected (`sheet.jpg`).
- **Held versus complete**: `sites.py` used the delayed fixture with a two-color click toggle. `sites.log`, `verified`, `heavy.jpg`: baseline 20 about 35 ms after navigation at the gate; click reporting 20 → yellow 21 while both HTTP responses held. After POST, pending 22; one image ACK withheld, click reporting 22 → orange 24 before release, gray assets. Last chunk about 20.5 s after navigation including operator holds, not a latency bound. Replay 24, then cached 25/26 (`new_assets=0 cached=17`). Reload 29 held after one chunk; navigation reset 33 before stale ACK release, `reset` and `drained` byte-identical. Fresh 36 completed. 43/1/43 chunk messages; both full transfers matched two independent 512² RGBA patterns and IDs. `render.log` checks 80,000 pixels per selected state including overlay. Retained paint only.
- **Finite animation**: `gif/`, `endgif` red → amber → green 61/62/63, 96² wire and screenshot checks with down/up reporting each. Terminated client, launched a new client and selected the same session: `wire.690100` fresh baselines 64/65, `attached` still green, input 65, no second clean GET. Cross-origin protected GIF ready but unsupported 69; also cold `wire.693004` 9. No image bodies on either denial.
- **SVG and glyph**, `wire.690100`: `opaque`, `clean`, `filter`, `mask` 73/77/80/83. Vector → clip → image → gradient order, entire 96×80 reference regions and 64² clean split body checked. Opaque gray; filter/mask unsupported without export. `g0–2`: one 136×128 Noto Color Emoji body referenced three times at 86; green square delivered at 89 then removed at 90. Trimmed 214×129 crops identical despite 2px shift (`verified`, `controlled.jpg`).
- **Canvas and WebGL**: `c1–2` 93/94; `t1–3` clean → tainted gray → still gray on DOM change. `wire.693004`, `gl1–3` 12/14/16 blue → orange → oversized gray. Upper 35,200 pixels matched each authorized 2D/GL body; overlays inspected separately. `hw.jpg`: alpha over pink, update, burst purple → green → blue, taint and oversize denial. `a1` preceded raster; `a2` still showed the initial paint, not used as update proof. Server ANGLE NVIDIA RTX 5070 OpenGL ES 3.2, driver 620.70.06, PID 692906, render node, zero effective capabilities, no-new-privileges and seccomp mode 2 (`gpuinfo`, `hw.sandbox`, `server/server.log`). Client EGL initialization errors; no claim of client acceleration or hardware video decode.

## Authorized clear media and authority

Only the [nonmusical clear fixture](gallium/fixtures/media-rendering/CLEAR.md), SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf`, and its remux. Loopback HTTPS, private HOME NSS CA. PulseAudio `-n`, private Unix socket, only null sink `clear` and `clear.monitor`. Continuous reader during each positive leg, measured configured latency 10,000 µs. Each sample: 96,000 interleaved s16 values, 48 kHz stereo; peaks below are monitor measurements, not speakers. `wire.690100`, `render.log` match full 320×180 crops to decoded bodies by layer; repeated hashes need not identify unique commits.

- **Direct**: `requests` 248 anonymous CORS HTTP 206 bytes 0–34186. `direct.jpg`, `directshots/`, `direct.samples`: layer 5 motion, peak 5341; established pause and 3 s seek silent, resumed 5282, mute and Stop silent, cleared white. Pause transition had 4/50 active 20 ms blocks. `direct=absent` played in-page but stayed gray and silent, no video or PCM export.
- **Sealed MSE**: `segments.original`, `fixture.log`, `requests` 345/353/358 and 363/370/375, anonymous CORS init+0+1 then fresh init+2+3 (686/8868/8220 and 686/8060/8276 bytes). Unbuffered 3.3 s seek replaced the element, not Range playback. `mse.jpg`, `low.samples`, `lowactiveShots/`: moving layers 17 and 19, peaks 5340 and 4870 (35 and 31 active blocks); idle, paused, muted, replacement-ready and stopped samples zero. `pause.samples`, `pauselegshots/` layer 25: 5340 → established pause zero with identical held screenshots → resume 5169. Immediate Stop included 2 active blocks, `established` zero. Client audio summaries report zero drops but nonzero underruns on some legs; no instantaneous silence or broad timing guarantee.
- **Authority**: `lifecycle.log`, `media.log`, `segments.log` cover stale close, observer and former-owner redaction, takeover, replacement, withheld PCM credit, reset and destroy. `negative.log` covers incomplete, copied last unit, covered, in-place seek, reopened and reused element through Stop/reset using scratch `tls/segments.html`; copied unit also gray and silent natively (`negready`, `negmove`, `negative.samples`). `verified` checks controller state, image references, chunks and PCM. Frozen F2 `final.zDruUfa7/server.log` passed `MediaExport.DirectClearOnly` and `SegmentPresentation.SealedBatchExpiresWithoutMutation`. Encrypted/protected/hardware vetoes are **model only**. No CDM, protected playback or real audio device.

## Isolation and cleanup

Strict batch SSH from minibox to desktop, fixed command substitution only (`client/route/ssh`), no forwarding, multiplexing or host trust update. Server and bridge used bwrap private PID namespaces, read-only root, private HOME/profile/tmp and inode-checked private runtime over `/run/user/1000`, read-only for the bridge. Neither live service used. `pair.log`: three supervised profiles, requested SIGTERM exits 143. `cleanup`: owned adm destroyed, Pulse and final client gone, `/tmp/f2.2HKIYI0u` removed. Fixtures stopped, private sockets, profiles, trust, keys and scratch binaries removed. No deployment, rebuild, host trust or product edits.
