# Protocol 14 — static-image delivery gate

**Pass** for Gallium `4cc2b85265aee6603f487c18436bf6e63460c3ec` on Chromium workspace `403c7a6d1e95965897f43af8fd83f51db11316a7`, build `cachewire.Ih3HOJEb`. This is a fixture result, not a claim about arbitrary web images.

Evidence on desktop: `/data/gallium/asset.DTE8ryRN/`. `evidence.sha` SHA-256: `9a69277ed409a05388b0c889c7d0c8f89d76eb9f0390267fce19b0c3a0986017`. From that directory run `sha256sum -c evidence.sha` and `python3 verify.py` (ImageMagick `magick`). `originals` identifies `/data/gallium/cachewire.Ih3HOJEb/{source.sha256,final.sha256,probes-final.log}`. Checked the source manifest in both checkouts, compared GN arguments, verified final binaries before and after testing, and hashed the staged native client (`checkout.verify`, `checks`, `args.gn`, `mini.sha`). No rebuild or product edits.

| Artifact | SHA-256 |
|---|---|
| `gallium_server` | `d453e9030f9b2189853f5925bd2a84b15db5406a2c282b821a5ec959204216dc` |
| `gallium_client` | `41f3f6f5601d53c05a8a3e0a88324f3d139a53f4cc42f21f2cd849a62c98875b` |
| `gallium_bridge.py` | `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676` |

## Native client, actual input and transport

Minibox-one `adm` 0.1.0, private Wayland workspace `s-L7XJ6I`, 1280×720, client PID 106620. A private PATH wrapper accepted only the expected desktop destination and bridge command, substituting the disposable bridge path. Real SSH used the existing verified host configuration, strict host checking, batch mode, no update, forwarding or multiplexing. Desktop `gate` wrapped `bridge` **after SSH**. It copied the actual frames in both directions, saving the next armed `imageAck` intact while continuing to forward other commands and snapshots. An explicit FIFO event forwarded the saved bytes once. No generated protocol messages on this path. `hold` and `nav` synchronized on observed frames, not sleeps; the server's 30-second credit/write bound was unchanged.

The server and bridge used private bwrap PID namespaces, read-only host root, private `/tmp`, and an inode-checked private bind over `/run/user/1000` (read-only for bridge). Private profile, HOME, cache, loopback HTTP only for fixtures, site isolation, default retry off. `sandbox` records owner-only 0700 directories, 0600 socket, renderer PIDs 44446/44447 in nested namespaces, zero effective capabilities, NoNewPrivs 1 and seccomp 2. No live sockets, profiles, credentials or service settings were used for the application. `run`, `pair.py`, `bridge`, `ssh`, `ui`, `pair.log`, `pair.err`, `server/off.log`, `apps.log`, `compositor.log` and `wire.44372` record the setup and run. The first staging launch lacked resource packs and exited; the successful launch used matching packs and V8 data. GPU access warnings are not hardware validation.

`gallium/fixtures/delayed-image/server.py` `/heavy`, port 38794. The private harness changed only the in-memory button handler to alternate yellow/orange so a second click was observable. Original PNGs, geometry, HTTP gates and no-store responses. Page origin in the screenshot: (8,106).

| Native evidence | Result |
|---|---|
| `held.png`, `clicked.png` | Both PNG requests held before headers. Click at page (50,32) changed the button to yellow, commit 10, before POST `/heavy`. |
| `credit.png` | Commit 11 introduced two pending IDs; one generation-8 `need`. Held the first receipt ACK. Down/up passed, orange paint 13 arrived and was presented before release. No second chunk during the hold. |
| `loaded.png`, `cached.png` | Completion replayed commit 13. Another click produced yellow delta 14, `new_assets=0 cached=17`, no new need or unsolicited images through reload. This is retained paint, not a persistent cache. |
| `reset.png`, `drained.png` | Reload baseline 17 issued fresh tokens. Held its first ACK, navigated to `/reset`, saw waiting 18/19 and full 20 (New document), then released the old receipt. Identical PNGs, no further old chunks. |
| `fresh.png` | Returned to `/heavy` on the same connection. Baseline 23 issued two new tokens and completed both images again. |

`verify.log` checks both full transfers against independently constructed 512² RGBA sources (2,097,152 bytes per pair), exact base64 and serialized static content hashes. Generations 8/17/23: 43/1/43 messages, 87 distinct receipts matched, no concurrent credits. For each of six image screenshots it checks all 80,000 displayed image-region pixels, including the 40² blue overlay. Loaded halves are red/green and magenta/cyan. Full source bytes were checked **on the wire**, not inferred from downscaled screenshots.

## Separate protocol and regression checks

- `probes.log`: minibox-one Python peers over the same strict SSH route directly to the private bridge, without the ACK gate. `image_test.py ... heavy` withheld credit, clicked, reset mid-transfer, sent stale and fresh demands, drained the old receipt and verified every restarted byte. Destroy bypassed outstanding credit. `prefetch_test.py`, `frame_input_test.py` and `control_test.py` passed, including nested input, observer/takeover and stale input.
- `negative.py`, `negative2.log`: disposable observers. Extra field, duplicate IDs, 129 IDs, digest as token, early ACK, wrong receipt and replay each closed the stream. Foreign, unknown and wrong-generation requests followed by live demand yielded only the requested live token. The initial probe waited for both introductions in one delta; the completed probe accumulates across deltas.
- `checks`, `*.tests`: GN `check out/Gallium '//gallium/*'`; 23 protocol, 92 client, 48 server, 2 extension and 5 Python bridge tests passed. `SnapshotTest.PendingImageRejectsBadBytesAndDropsOnReset` covers late chunks while reset and after a new baseline; `DemandTest.ResetDrainsExactlyOneReceiptWithoutExtendingDeadline` covers the deadline. Native testing delayed real ACKs, **not** fabricated or reordered inbound images. The original `probes-final.log` is prior evidence, not counted as this rerun.

`cleanup`: destroyed the owned adm workspace and minibox staging directory; stopped the private server, verified gate exit and removed private runtime, profile, temporary data and FIFOs. Retained evidence only. No live-service or human desktop test.
