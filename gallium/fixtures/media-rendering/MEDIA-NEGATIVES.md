# Clear media: native ownership and teardown

Passed on `a6611664f12f13e2d88c61d959b083b03181de70` (product `7dddcf16fb2941f4d939f537605e9f20941b3525`). This covers only the bounded, same-origin [clear fixture](CLEAR.md). No direct-CORS or segmented implementation, protected playback, CDM, public media, or physical output test.

## Pair and receipts

Reused `789234fff5-media-authority.fIOvt6FW-r2` from `/data/gallium/workspace/src/out/Gallium`, not rebuilt. Compared `args.gn` and all 261 original overlay entries in the build workspace. 260 matched the checkout directly; the earlier `gallium/server/README.md` matched the product commit. The other two additions since that commit are design documents (`base`). Private evidence: `/data/gallium/media-negatives.441T7Y7Z/`, `evidence.sha` SHA-256 `b7163d44c20647325f163014b992b77bf71473bc2c0b4d1160dfec081b12ec3e`. See `source.sha`, `home.verify`, `workspace.verify`, `bin.sha`, `client.sha`, `mini.log`, `after`. SHA-256:

```
94ae87afe130a0e8fe322b7d80e921c14f52f93476c7e3a24205d1be2d990f57  gallium_client
ee745737fb52a7d03946006be6647c8119cba905ac06a26ecead83db9cb1bdfb  gallium_server
a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676  gallium_bridge.py
7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf  clear.webm
```

Minibox-one Wayland `adm` A `s-fifVTJ`, B `s-y3jl5O`, separate private PulseAudio 17 null sinks and monitors. Strict SSH substituted only the private bridge path. Desktop `bwrap` bound a fresh runtime over `/run/user/1000` for server and bridge, with private PID namespaces, temp, HOME and profile. `pair.log` READY, socket UID/mode checked by `pair.py`. Neither installed service used. `http://127.0.0.1:41969/clear.html` served the existing nonmusical VP8/Opus file from `accept.c3Qzzaqv` (206, `pair.err`). No trust changes. `cleanup`: stopped server and fixture, destroyed both workspaces, checked client and Pulse exits, removed remote staging and private runtime/profile.

## Native observations

`events` records actions, screenshot names below omit `.png`. `samples` records 96,000 signed 16-bit interleaved samples per observation as count, absolute peak, RMS and active 20 ms blocks. Zero means all samples zero in that window, not a bound on transition latency. `playing.sink` identifies `gallium_client`.

- A `ready` paused blue, silent; Play peak 5185, 50/50 blocks, moving square (`play1`, `motion`). B `observer` → `watching` reflected the playing DOM but kept a gray rectangle and zero audio.
- B **Take control**: `owner` red video, peak 5298, 50/50 blocks. A `revoked` gray and zero; still gray and silent after B navigated back and played again (`stillRevoked`).
- B Pause `pause` and `frozen` byte-identical, zero. Seek `seek` red at 3.00 s, zero. Replay peak 5506; Mute moving picture (`mute`, `mute2`), zero; unmute 5154. Ctrl+Shift+R warm reset `warm` retained playing media, peak 5297. Stop `stop` emptied the element, no picture, zero; another reset `stopped` remained empty and silent.
- Reload and Play `run1` → `run2` blue to red, peak 5120. Navigation to `about:blank` cleared both views (`blank`, `otherblank`), B zero. Return and Play `last` peak 5165; private server termination `disconnected`, `gone` removed content and both measured zero.

## Credit and denial checks

Separate real SSH peers on that server, not a forced native stall: `pressure.py` extends `gallium/server/media_test.py` to consume four nonempty PCM packets on the new owner without acknowledging any before reset and Stop. `pressure.log`: full paint despite withheld credit, Stop click cleared the video and PCM, subsequent reset did not restore them, session destruction completed. Observer baseline, deltas and revoked reset checked for audio and image/video bodies; takeover required a newer claim. `server.log` reported six worker drops per peer; the counter alone does not distinguish causes.

`gn check out/Gallium '//gallium/*' --threads=4` passed; 57 server, 94 client, 23 protocol tests passed (`*.tests`), including `BrowserTest.AudioRequiresCurrentControllerAndIncreasingClock`. Five focused server reruns passed (`focused.log`, `MediaExport.*:ComposeTest.*Video*:ComposeTest.*Media*`). `MediaExport.DirectClearOnly` exercises typed taint, redirect, demuxer, platform/decrypting decoder, encrypted clear lead and protected/hardware frame vetoes. `media/base/clear_media_export.h` and Blink `WebMediaPlayerImpl::CanExportMedia` additionally require unredirected, unchanged, same-origin URLs and reject encrypted configs and pending/active CDM state. These are model and source checks only, not cross-origin, redirect or DRM playback evidence.
