# F3 WebGL — disposable hardware pass

This follow-up closes only the WebGL gap in [F3 native acceptance](GALLIUM_ASSET_ACCEPTANCE_F3.md). The frozen `gallium/15` server rendered the [fixture](gallium/fixtures/media-rendering/webgl.html) on **ANGLE (Mesa, virgl (NVIDIA GeForce RTX 5070/PCIe/SSE2), OpenGL ES 3.2)**. The native client presented the update, gray oversized denial and fresh blue frame. No client GPU acceleration or physical scanout claim.

## What changed

The sole server remedy was `-E MESA_SHADER_CACHE_DISABLE=true` on the guest user unit, with the [normal gl-egl arguments](gallium/fixtures/media-rendering/WEBGL.md), fatal GPU sandbox failures and site isolation. No early server sandbox switch, sandbox relaxation, rebuild, deployment, system or driver change.

- At `69311c8c3fb795a05a3eee56ac24ec1280f963ef`, `gpu/ipc/service/gpu_init.cc:527–625,1013` normally initializes GL before sandbox entry on Linux. `baseline` reproduced the multi-thread failure in `GpuInitLegacy`. The GPU thread sampler missed the process; the thread name below comes from an independent bounded EGL probe, not a Chromium stack attribution.
- `mesa.py`, `mesa`, `mesa.optout`: on the same guest Mesa 26.3.3, `eglInitialize` added `python3:disk$0`, still present after context destruction until EGL termination. With the [Mesa disk cache opt-out](https://docs.mesa3d.org/envvars.html#envvar-MESA_SHADER_CACHE_DISABLE), one thread throughout and the same virgl renderer. Also documented in `content/utility/on_device_model/on_device_model_sandbox_init.cc`. `libgallium-26.3.3.so` SHA-256 `a046de71e165df133524c6b0e3e0246e81221072cd35301cce27c8ab2ef3e499` matched the VM closure. `hardware` records server QEMU NVIDIA, renderD128 and KVM descriptors and virglrenderer/NVIDIA mappings.
- `first`: guest user manager stopped the first opted-out unit (143) before navigation; initial connection found no socket. Held guest management sessions open and relaunched the same unit, same setting. `sandbox`, `final.sandbox`: server GPU 1166 and both renderers 1232/1233 had Seccomp 2, NoNewPrivs 1 and CapEff 0; final per-thread counts also match. `client.sandbox`: client GPU 823 same restrictions after client EGL errors.

## Native evidence

Private directory `/home/firesquid/glx.lbSb4g2r/`, 72 entries, `SHA256SUMS` SHA-256 `b451ef36c5ca5944b2755e8e0b46da7fd97153551157cc9fd5cc60e053a413fd`. Recheck from there:

```sh
sha256sum -c --quiet SHA256SUMS
/data/gallium/f2.fdAxk5Ka/py -B check.py | cmp - checked
```

`wire.1207` (SHA-256 `ab76d50eab22c9711ad8effb3bb4a220e8ec75e17a581f7e43e92146583b5a31`) records framed events around the staged bridge. `apps.log`, `browser.log` and 1280×720 guest adm captures:

| Commit | Wire bytes | Presentation |
|---|---:|---|
| 7 | 354397 | `ready.png`: blue, upper-right white square; click reported 7 |
| 8 | 315528 | `updated.png`: orange, upper-left square; resize reported 8 |
| 9 → 10 | 2110 → 8914 | Intermediate UI delta then `denied.png`: 1025×180 layer 6 replaced by `missing-media`, zero images, one placeholder, partial status |
| 13 | 354400 | `fresh.png`: same URL re-navigation, new baseline, original blue body (HTTP 304) |

`waiting` events 6, 11, 12 during navigation. `check.py` verifies canonical image IDs, full 230400-byte RGBA patterns (blue SHA-256 `4f84977784b60a89fba2d563af79f2f817f8d42f9d16341dd5a618ab081bebb5`, orange `6069e1211670a2f586151fde2d55251fb7c8b8e048010fafd00ba7162ca13d96`), and every visible canvas pixel outside the DOM overlay at screenshot canvas origin (40,138): 53088 per positive, 176651 gray on denial. The common overlapping DOM crop remained identical; “DOM above GL” visible throughout. No image bodies in 9–10.

## Provenance and teardown

`/data/gallium/final.ryEfyeEZ/bundle.tar` SHA-256 `f1e28dbb7cf8c2c1c6882587e6a2c539045b4c3a1cba75fae3a3b1cf57fd82e7`, same [F3 executable hashes](GALLIUM_ASSET_ACCEPTANCE_F3.md). Both copies verified before extraction; host receipts, archive and payload before/after, both guest manifests (19 files) and normalized `ldd` before/after matched. `payload`, `stage`, `before`, `after`, `*.paths`. Only loopback `webgl.html` SHA-256 `17cb2f1fc9ccda894f43f0ec98e9a955c0f985f7508b1f26829ee7c72f3d5fbc`; `zero` checked one 192000-byte private null-monitor sample against zero.

`pair.py`, `pair.log`, `qemu.log`, `transport`: one fresh KVM pair, independent tmpfs roots and EROFS stores, no host shares, both SLIRPs restricted, distinct serial-pinned Ed25519 keys. Native strict SSH PID 993 from `192.0.2.2:60638` to `192.0.2.1:22`, server fingerprint `SHA256:/+v9pLqz+HJOkHYfthR+veL5PKMBs2aAfJdtjMnfTBU`. `cleanup`: destroyed adm `s-TkZ27u`, requested private Pulse exit, stopped browser (143) and fixture (0); no product processes listed, stale socket remained inside guest. Both launchers exited 0. Supervisor, wrappers, QEMUs, management SSH PIDs and `live.fe2mn7qg` gone, including disposable guest state and keys. Prior loader evidence unchanged (`previous`).
