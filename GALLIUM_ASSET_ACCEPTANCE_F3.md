# F3 disposable native acceptance — incomplete

**WebGL did not pass.** Both GPU VM launches failed before boot. The ordinary pair did show the current cross-origin image through a real Wikipedia fundraiser reflow, controlled image paths, native moving clear video and separately authorized standalone audio. A delayed direct-video start failed; fresh playback worked. This is not a general acceptance certificate or a carry-forward of [F2](GALLIUM_ASSET_ACCEPTANCE_F2.md).

## Provenance and replay of checks

Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`, Gallium `69311c8c3fb795a05a3eee56ac24ec1280f963ef`, tree `cee3778fed8263bdbaae1b89c23e5ae5a22fec3d`, build `69311c8c3fb7-final.ryEfyeEZ`, `gallium/15` (native ready handshakes in `local/wire.*`). `/data/gallium/final.ryEfyeEZ/RECEIPT`: incremental build, not a clean SDK test; reports 359 passed, one disabled. Verified 73 receipt entries, 352 source entries, 19 payloads, archive and both executable dependencies before and after. Each guest received its own `bundle.tar`, checked before extraction; each checked the manifest digest, **all 19** files and both `ldd` resolutions before launch and after use. See `before`, `after`, `{wiki,local}/{stage,client.before,server.before,client.after,server.after}`. No product edits or deployment.

| SHA-256 | File |
|---|---|
| `f1e28dbb7cf8c2c1c6882587e6a2c539045b4c3a1cba75fae3a3b1cf57fd82e7` | bundle.tar |
| `e6acbc04f12926abe23e0c5a8f6da21ac8eb1a5ffcc242599620a65b497ddaa1` | gallium_server |
| `816662299bc5cc83351d8a3b648edca1c8d36526f8efd0b232ee977a43de1967` | gallium_client |
| `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676` | provision/server/gallium_bridge.py |

Private evidence `/home/firesquid/f3.VGkDe3qu/`, 387 entries, `evidence.sha256` digest `c0e7aada4f01ea5b055598839233b107aa978ac1520b6b43de35d12688a192b1`. Keep local: controlled event traces include test PCM. `commands` records invocations and harness versions. From there, all of these matched:

```sh
sha256sum -c --quiet evidence.sha256
py=/data/gallium/f2.fdAxk5Ka/py
(cd wiki && "$py" -B check.py | cmp - checked)
(cd local && "$py" -B verify.py | cmp - verified && "$py" -B render.py | cmp - render.log && python3 -B standalone.py | cmp - standalone)
```

## Isolation, transport and teardown

Verified 21 infrastructure receipts at `/home/firesquid/gallium-vm.mgk6IJBP/`. Two fresh NixOS/KVM boots per campaign, four vCPUs and 6144 MiB each, runner UID 1000, separate tmpfs roots, private EROFS stores, no host shares. Wiki used the smoke image; local added Bun and Noto Color Emoji. Management loopback forwards 24221/24222 are **not** the application connection. Each SSH host key came from its private serial console, not a network scan. Independent strict management pins; the client pinned the same server Ed25519 key for `192.0.2.1`, generated its own identity restricted on server to `.2`. Batch SSH, no forwarding, agent, multiplexing or key updates. `pair.py`, `pair.log`, `qemu.log`, `transport`: separate eth1 NICs over private Unix stream; strict SSH prechecks from `.2:56064` and `.2:47024`, actual native `.2:59170` and `.2:51806` respectively to `.1:22`.

| Guest | Machine ID | Ed25519 SHA256 fingerprint |
|---|---|---|
| Wiki server | `9f9c56d917324c128d3ec872b5869ec9` | `MFUX7v/Gzp7CpOwWlQmtQNeTIQlJ4zp4/TwWhNyiPnw` |
| Wiki client | `b03b295e84cc4483ad14a9139146d4d4` | `XZqUDvLZ/IL9k9iu61amj8Y4wjcEm24Ug673+orHqhw` |
| Local server | `d178bee63ba84d1cadfafe8f820c2c96` | `OxrfAqaY0Lqv4+wWX2pO2B0fqdhxUFTjB1WzAL+fumI` |
| Local client | `45013e8f0b374530b0587447f13e9f58` | `6H4UJ2Hlax0jPas0ZOTrF2ZGYMLx4cWAn+u+A+09EAM` |

Only Wiki server had external SLIRP with nftables allowing DNS and public IPv4 HTTPS, not a domain allowlist. Both local SLIRPs restricted; HTTPS fixture bound to loopback, guest HOME NSS only, resolver mapping `clear.gallium.test` to loopback. `local/initial.log`: missing private runtime directory before navigation; recreated mode 0700, launched fresh profile with notify and 0600 socket. Fixed SSH command ran a recording relay around the exact staged Python bridge. Server headless; native Wayland clients in guest adm. Client EGL errors; no client acceleration claim. `sandbox`: ordinary server GPU/renderer 700/756 and 843/897/1128, CapEff 0, NoNewPrivs 1, Seccomp 2. Not proof of virgl.

Owned adm workspaces `s-JQTv0z`, `s-cX7hTU`, `s-9PwAuv` destroyed, private Pulse exit requested. Wiki immediate post-destroy process listing still showed client names; no claim they had exited at that instant. Requested browser stops returned 143; local fixtures stopped and no product listeners remained. `pair.log` shows both launchers per pair exited 0, `live.zpd4ceji` and `live.zmbbe12i` removed. `gone`: no surviving recorded VM PIDs or live directories. Guest keys, CA, profiles, logs not exported and staging vanished with guests (selected diagnostic logs retained). Nix build outputs remain GC-able. No host trust, service, device, driver or ACL changes.

## One untouched cold Main Page

`wiki/`: 1600×1200 native window, 1584×1086 CSS before navigation. No retry, reload, zoom, fundraiser action, second fetch or opaque network body extraction. Default-redacted NetLog filtered to `requests`: one Main Page GET 10; original HTTP/2 GET 85 `thumb.wikimedia.org/wikipedia/commons/thumb/d/de/Spotify_Wrapped_2025_example.png/120px-Spotify_Wrapped_2025_example.png` (query omitted), `no-cors`, destination image, HTTP 200 WebP, 14,108 filtered bytes, no cache read or redirect. This is request metadata, not a network body hash.

Unlike F2 the banner **did** move the image, CSS (1191,316) → (1191,790). `gate.wiki` checked demand, canonical serialized static ID `8291b69c3e9d4eab19ee241cd889f4a77353c52b35f302949d0ead180e7e389a` and opaque tight 105×187 RGBA, four receipts in `chronology`. Both current `top.png` and `home.png` crops at (1199,896) independently reconstruct that ID and the same 78,540-byte SHA-256 `5d035c20d856295ee4d669e84cff37e6acb9d4cfc8c3d35aa9bf56f859c82eb9`. No public raw wire, tight scratch or NetLog retained.

`apps.log`, `browser.log`, input receipts: top 14/source 15 → End, footer 20/28 at Y 2785 → Home, return 26/42 → click. Both top exports 3199 glyphs/1 image/0 placeholders; footer 1902/0/12 with protected boxes and visible missing characters. Errors 5/6 before content, **none on commits 7–26**. Not all images or fonts rendered.

## Controlled native rendering

`local/`, 1280×720. Screenshots reflect adm output, not physical scanout. `verified`, `render.log` and contact sheets:

- `wire.874`: four cross-origin 32² draws at 8/12 including srcset, picture, CSS sprite, replacement, four `SecurityError`s, hidden image not drawn. Exact colors and tight bodies. Crop 15 checked 4×1 source, nearest, opacity and full rows; smooth row visual only.
- HTTP responses held: input reporting 18 → yellow 20. POST then withheld first image ACK, input 21 → orange 23 before release, gray assets. Replay 23 then cached 24/25 (`new_assets=0 cached=17`). Reload 28 retired after 65,536 encoded characters, reset 31 before stale ACK release, `reset` and `drained` identical. Fresh 34 completed. 43/1/43 chunks; both complete generations matched both 512² RGBA patterns and canonical IDs, 2 MiB total each. `heavy.jpg` checks 80,000 image pixels per state including overlay. `reuse` caught a light button, not a second yellow update. No latency claim.
- Finite GIF 41/42/43 red → amber → green, exact 96² crops and bodies, input on each. New client `wire.1046` reselected same document, green baselines 44/45, input 45, no clean refetch. Cross-origin ready but unsupported 49. SVG opaque/clean 53/57: vector, clip, bitmap, gradient order, exact 96×80 references and clean 64² body; filter/mask unsupported 60/63. No denied bodies.
- One 136×128 color glyph asset reused three times 66; green image added 69, removed 71. Unlike F2, aligned 214×128 crop at +2 px differed in two green samples by one level; returned exactly at removal. Canvas2D 74/76 matched upper 35,200 pixels to bodies; DOM overlay visible. Clean 79 → tainted gray 81 → still gray after DOM update 83, no new pixel bodies.

## Clear media, standalone audio and authority

Only authorized nonmusical `clear.webm` SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf` and existing packet-copy Opus `audio.webm` `41c2cb5f846aec6883cf2cbc2d6456b19f87eddbe5927ab970b10dde9e2f91e3` (`/data/gallium/opus.VZkn0ZuK/REPORT.md`, 201 matching packets). No real speakers. Pulse `-n`, private socket, only `clear` null sink and `clear.monitor`. `monitor.py` continuous per leg; `standalone` rechecks peaks and active counts against 50 consecutive 20 ms blocks per sample, 48 kHz stereo s16, 96,000 values. Some client underruns, no perfect continuity or instantaneous silence claim. Native screenshots can precede paint; `render.log` matches selected 320×180 crops to decoded video by view/layer, not unique commit identity.

- **Direct:** first 238 showed layer 5 paused, then after operator delay gray and silent with additional requests 248/259 including a tail range (`delay.jpg`); cause not established. Fresh 276 and 800 anonymous CORS 206 bytes 0–34186, moving layers 11 and 17 in views 1 and 21. `follow.jpg`, `settled.log`: play 5400, pause and paused 3 s seek zero, resume 5210, mute and Stop zero, settled white. Absent CORS 385 played in-page, gray and silent.
- **MSE:** requests 295/303/308 and 313/320/325, anonymous CORS init+0+1 then fresh init+2+3 for unbuffered 3.3 s replacement (686/8868/8220 then 686/8060/8276 bytes). Layers 17/19 peaks 5340/5355; idle, pause, mute, replacement ready and Stop zero. Early post-seek screenshots all matched one frame. Follow-up `wire.1911` 756/764/769 then 774/781/786, view 21 layer 11 showed distinct moving red frames and peak 5329, stopped white and silent. `resumed.log` layer 29 play 5340 → pause zero → resume 5237 → Stop zero. Copied last unit gray and silent. Early Stop screenshots sometimes gray, not used as settled white evidence.
- **Standalone `<audio>`:** original 340 and 444, destination audio, anonymous CORS from `https://clear.gallium.test:38787` to `https://localhost:38787/audio/{ok,full}.webm`, matching ACAO, both complete 206 bytes 0–31468, 31,469 filtered each (not 200). Browser receipts 814459/814473. Native audio-only intervals `wire.1046`: 484 path assets, no video, image bodies or layer authority. Player 4 claim 2, 183 nonempty PCM packets: play 5341, pause/paused seek zero, resume 5102, mute zero, unmute 5280, active seek 5203, reset/fresh 5492/5292, Stop zero. Absent CORS 425 in-page playback, no export, zero. Player 9 claim 2 peak 5342 → strict peer takeover claim 3 (`wire.1333`, four packets) observer zero → native retake claim 4 peak 5047. Client termination left one active block (3883), next sample zero. `owner.jpg`, `owner.log`, `standalone.py`.
- `probes.log`: strict guest lifecycle/media/segments/audio peers passed stale close, observer/former-owner redaction, takeover, stale Stop, withheld credit, reset, replacement, destroy, two simultaneous players denied and absent/missing/wrong/credentials/redirect/split/MIME negatives. Supplemental MSE half/copied/covered/in-place denied; first reopen reached Ready without initial video authority and the probe timed out (`wire.1835`, status 124). Targeted reopen/reuse rerun passed through Stop/reset (`remaining.log`). No CDM or protected playback.

## GPU blocker

`gl.log`, `vm.nix`, `pair.py`: one server `-vga none -device virtio-gpu-gl-pci -display egl-headless,rendernode=/dev/dri/renderD128` attempt with scoped host GBM/GLVND failed `eglGetDisplay failed: EGL_SUCCESS`, render node init failed, exit 1. Separately authorized corrected loader attempt, same VM and virtual device: `gpu/{vendor,server-vm,qemu,defaults,pair.py,pair.log}`. Matching 620.70.06 nixGL absolute JSON, vendor GBM and libglvnd/vendor library paths, host `libnvidia-egl-gbm.so.1` preload only on actual server QEMU. Loader failed `libdrm.so.2` not found, exit 127. Both stopped before serial pin; launch scripts preserve argument construction, not live argv captures. No guest virgl, render-node, accelerated sandbox, WebGL pixels, update or denial proof. No unsafe fallback, flag search or sandbox change. F2 hardware results do not cover F3.
