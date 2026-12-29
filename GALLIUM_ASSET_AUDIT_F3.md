# F3 independent evidence audit — scoped PASS

**Pass for the combined demonstrated workflows on `69311c8c3fb795a05a3eee56ac24ec1280f963ef`, tree `cee3778fed8263bdbaae1b89c23e5ae5a22fec3d`, build `69311c8c3fb7-final.ryEfyeEZ`, `gallium/15`.** Standalone audio and separate disposable Linux hosts are evidenced directly, not inferred from video or separate processes. `d7021091ff` added only the [incomplete native report](GALLIUM_ASSET_ACCEPTANCE_F3.md). Its two failed GPU launches remain failures. The [WebGL supplement](GALLIUM_ASSET_WEBGL_F3.md) closes that gap in a separate guest pair using the same frozen executables, not a single uninterrupted session. No credit from F2, the earlier blocked runs or retired hosts. No remaining blocker for this scope.

## What I checked

I compared all 352 frozen source hashes to Git blobs at the product commit, verified the frozen source, archive, bundle and receipt lists below, and checked guest records against the same bundle manifest before and after use. The build was incremental against Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`, not clean SDK validation. Logs account for 359 passes (89 server, 95 client, 23 protocol, 2 extension, 5 bridge, 52 + 2 + 91 Blink); disabled DemuxerOverride not counted. I did not build, launch, play media, contact hosts or repeat the campaigns.

| Private path | Entries | SHA-256 of list or archive |
|---|---:|---|
| `/data/gallium/final.ryEfyeEZ/RECEIPTS.sha256` | 73 | `fdf3660ed782149c312e7c979a28af5ffa985091eaa2a94da65b8cf72af6ea1f` |
| `/data/gallium/final.ryEfyeEZ/bundle/SHA256SUMS` | 19 | `f13651318b668b0daacca40f131f515435745be8a4722006c4813dd0c756af72` |
| `/data/gallium/final.ryEfyeEZ/bundle.tar` | — | `f1e28dbb7cf8c2c1c6882587e6a2c539045b4c3a1cba75fae3a3b1cf57fd82e7` |
| `/home/firesquid/f3.VGkDe3qu/evidence.sha256` | 387 | `c0e7aada4f01ea5b055598839233b107aa978ac1520b6b43de35d12688a192b1` |
| `/home/firesquid/glx.lbSb4g2r/SHA256SUMS` | 72 | `b451ef36c5ca5944b2755e8e0b46da7fd97153551157cc9fd5cc60e053a413fd` |

I reproduced the reports byte for byte offline (the F2 path supplies Python only):

```bash
set -eo pipefail
py=/data/gallium/f2.fdAxk5Ka/py
cd /home/firesquid/f3.VGkDe3qu
(cd wiki; "$py" -B check.py | cmp - checked)
(cd local; "$py" -B verify.py | cmp - verified; "$py" -B render.py | cmp - render.log; python3 -B standalone.py | cmp - standalone)
cd /home/firesquid/glx.lbSb4g2r
"$py" -B check.py | cmp - checked
```

## Hosts and authority

`pair.py`, `pair.log`, `qemu.log`, staging, transport and cleanup records corroborate three fresh KVM **pairs**: separate NixOS boots, machine IDs, serial-pinned Ed25519 keys, tmpfs roots and read-only stores. Native client SSH used strict checking on private eth1 from `192.0.2.2` ports 59170, 51806 and 60638 to `192.0.2.1:22`, not the management forwards or a simulated SSH peer. The guest recording gate wrapped the staged bridge; it was not an HTTP proxy. Only the Wiki server needed external HTTPS. No evidence of a new fetch proxy, live deployment, retired-host use, host trust or driver change. The six launchers exited 0 and the private live directories vanished (`gone`, `cleanup`, pair logs). This is guest destruction, not proof every process had exited at the first workspace snapshot or that retained private receipts and Nix outputs were erased.

I reviewed `image_load.cc`, `compose.cc`, `tabs.cc`, Blink `web_media_player_impl.cc` and client replay checks. The browser checks original request eligibility, live frame/document and draw or player binding. Native Chromium draw/decoder attestations are trusted against JS, not a compromised renderer. Static demand resolves live sent references; hashes identify content, ACKs restore credit. The client checks generation, applied state, lengths and canonical identity. The demonstrated static limits are 1 MiB per source, 2 MiB deferred total, 65,536 encoded characters per chunk message and one outstanding receipt. Inline pixels have a separate 1 MiB budget. These are not process-memory or transport-buffer bounds.

**No hidden or opaque raw bodies** means no original opaque network file, arbitrary URL read or hidden-only image payload observed on these tested output paths. It does not mean no decoded pixels: admitted opaque display pixels are intentionally delivered, and ordinary clean sources can include cropped or overlaid pixels. Nor does it forbid local browser decoding, guarantee secrecy of previously delivered data, or establish a universal negative. The public corpus retains filtered metadata and display hashes, not a raw public wire capture. Controlled traces contain test PCM; keep private.

## Rendering evidence

- **Wiki:** one cold Main Page GET 10, original no-CORS image GET 85, WebP 200, 14,108 filtered bytes. `chronology` shows the same 105×187 draw moving from CSS (1191,316) to (1191,790), including a transient protected state. Top 14 → End 20 → Home 26: both current crops at (1199,896) reproduce the canonical static ID and 78,540-byte RGBA SHA-256 `5d035c20d856295ee4d669e84cff37e6acb9d4cfc8c3d35aa9bf56f859c82eb9`. Not a hash of the WebP. Footer placeholders and missing glyphs remain.
- **Usable before complete:** `local/wire.874` gate monotonic ns: heavy navigation 70826293592, baseline 18 at 70843156720; input reporting 18 and yellow 20 at 71499148448 while HTTP held. First ACK held 76843023361; input reporting 21 and orange 23 at 77544139689 while images still gray. Release 86891821434, final generation-18 chunk 86986050941. `apps.log` and crops corroborate separate presentation and later replay of 23, then cached 24/25 (0 new, 17 cached). These are relay anchors, not measured paint latency. Generation 28 retired after one chunk; baseline 31 before stale release, unchanged drained view, fresh 34 completed. Both complete 43-message generations matched both 512² bodies.
- **Other native cases:** selected sources, sprite, replacement, crop and four taint errors; finite GIF 41–43 and green reattach 45; SVG ordered opaque/clean 53/57, unsupported filter/mask; one color glyph reused three times 66, two one-level green differences at 69, exact return 71. Canvas2D 74/76 matched 35,200 pixels each; taint 81/83 stayed gray. Not universal image, vector or font support.
- **Supplement:** `browser.log`, EGL and QEMU device evidence agree on ANGLE/Mesa virgl backed by RTX 5070. After the multithreaded sandbox startup failure the guest unit disabled Mesa shader disk cache, not sandboxing. GPU 1166 and renderers 1232/1233 recorded zero effective capabilities, NoNewPrivs 1, Seccomp 2, as did sampled ordinary guest workers. `wire.1207` and screenshots: 7 blue → 8 orange, 9–10 no image bodies and 1025×180 gray denial, 13 fresh blue. Full 230,400-byte positives and 53,088 visible pixels each matched; 176,651 gray pixels outside overlay. No client acceleration or physical scanout claim.

## Clear media evidence

- **Standalone:** `audio.html` uses `<audio>`, not a video surrogate. Original destination-audio anonymous CORS GETs 340/444 from `https://clear.gallium.test:38787` to `https://localhost:38787`, matching ACAO, exact `audio/webm`, both entire 206 ranges 0–31468; browser receipts 814459/814473. Request 425 lacked CORS mode despite ACAO and played in-page without export. The browser pins one playing audio-only player and request; Blink checks clear Opus and current playback. No video layer, video frame or image payload in the tested standalone intervals (484 path assets). Controller claim 2/player 4 delivered 183 nonempty packets, including fresh PCM after reset baseline 232. I decoded signed little-endian samples on this host: −5045 to +5366. Null-monitor peaks: play 5341, pause and paused seek 0, resume 5102, mute 0, unmute 5280, active seek 5203, reset/fresh 5492/5292, Stop 0.
- **Roles:** player 9 native claim 2 → peer 3 → native 4; four peer packets, native observer silent, regained peak 5047. One active disconnect block before zero. `probes.log` covers withheld credit, former owner, stale Stop, two players, missing/wrong CORS, credentials, redirect, split and MIME denials. Not generic audio capture, instantaneous silence or speaker verification.
- **Direct and segmented:** fresh full CORS 206s 276/800, moving video and signed PCM; settled play 5400, pause/seek 0, resume 5210, mute/Stop 0. Delayed start failed; cause unresolved. MSE init+0+1 → fresh init+2+3 for unbuffered seek, peaks 5340/5355. Follow-up view 21 layer 11 confirms distinct post-replacement frames and signed PCM (−4880 to +5094); pause/resume and stopped silence separately sampled. Copied unit denied. Initial reopen probe timed out; targeted reopen/reuse rerun passed (`remaining.log`). No protected playback, uninterrupted delivery or arbitrary streaming support claimed.
