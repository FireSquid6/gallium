# Protocol 14 — finite animated GIF smoke

**Pass for `686a3a66c530e38f6e7fe68a3179b2d91555ed02`**, using the unchanged [silent fixture](gallium/fixtures/animated-image/README.md). On desktop:

```sh
cd /data/gallium/animated-smoke.2ohPU1Vp
echo 'ba066911cfe062e4cae60a4f076db7d2501616a2f6fc49074bc9c2fa152677d7  evidence.sha' | sha256sum -c -
sha256sum -c --quiet evidence.sha
python3 verify.py  # ImageMagick 7
```

## What reached the native window

`wire.88647`, `server/off.log` and minibox-one `apps.log` identify matching wire, raster and present commits. One navigation to `http://127.0.0.1:38783/`, one GIF fetch, view 4 claim 1. The capture loop sampled the native window and clicked on color changes, saving another screenshot after each click. `verify.py` checks the full 96×96 rectangle at window (56,154) before and after, **all** inline RGBA pixels and the draw at page (48,48). The actual mouse down/up messages at page (120,114) carried the following `presented` values:

| Native capture | Color | Base → presented | Inline image ID prefix |
|---|---|---|---|
| `clean/2-E03040.png` | red | 38 → 39 | `b6d2ba46` |
| `clean/16-FFB435.png` | amber | 39 → 40 | `17c93f64` |
| `clean/29-16B66A.png` | green | 40 → 41 | `a1fcf915` |

All three used layer 10, one new image and one cached asset per raster. No reload, grant change, static demand or client-synthesized frame between colors. The fixture has no click handler; clicks witness input during playback, not a scripted stop. The single pass ended green (`completed.png`). Opening a blank tab then closing it returned to the same document under claim 2, green on fresh base-zero commits 48/49 (`reattached.png`, click 49), without another GET.

- **Interrupted playback:** `?interrupt` follows the same clean path. Red 57 and click under claim 2, then actual address-bar navigation to `about:blank` before amber. White baseline 60, two click pairs reporting 60, then tab switch/return and white baselines 67/68. No subsequent image or stale draw through the end of the trace. See `interrupt/`, `removed*.png`, `strip.png` and `strip2.png`.
- **Negative:** `?protected` loaded the same bytes from port 38784 without CORS. After clean playback and again in a fresh native process, SSH connection and new session (`wire.89836`, same disposable server), the protected-ready title was followed by unsupported 53 and 77 respectively; reattachment still unsupported 84/85. `warm*.png`, `cold.png`, `cold-end.png`, `cold-reset.png` show cleared content and warning. Across both traces the only emitted assets/draws were the six clean commits above (39–41, 48–49, 57); other paint was rectangle-only. This checks emission, not internal decoder calls.

The checks use observed pixels, input, presents and fresh baselines, not sleep durations. They don't guarantee every intermediate frame under load, hardware GPU behavior or arbitrary animations.

## Provenance, isolation and regressions

Reused `/data/gallium/anim-client.PxJ7pDot` on Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`. The build label `8bdf2ceef0cd-anim-client.PxJ7pDot` predates the commit; the overlay hashes, including the seven changed paths, matched **both** pushed checkout and build workspace. See `original`, `prior.verify`, `overlay.sha`, `final.verify`, `workspace.verify`, `results.sha`, `checks`, `after`, `mini.sha`, `transfer`. SHA-256:

- server `8fb3dd0ee2a074edfed1b1cb369637a126358843e64c88d53d717fceea6bd2eb`
- client `c84720910df834d282a76b891cb960a612bb50bcb94af01c6e5a8dcdfb660c48`
- bridge `a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676`
- `signal.gif` `83c2a2b5ceccd7c2b9f94a5d5964856504ccfe570bc937369e5eab04c6a89c68`

`adm` 0.1.0 Wayland 1280×720 `s-hVuhAe` / `s-n78eDy`, client PIDs 143503 / 147476. Private PATH `ssh` restricted the desktop destination and replaced only the bridge command. Strict existing host verification, batch mode, no forwarding, host-key updates or multiplexing. Desktop `gate` recorded after SSH; no ACK hold armed on native runs. `probe.sh`, `pair.py`, `bridge`, `ui`, `cold-ui`, `capture` record the harness. Private bwrap PID namespaces, read-only root, private `/home`, `/tmp`, private runtime over `/run/user/1000` (read-only to bridge), disposable profile/cache, loopback fixtures, site isolation. `sandbox`: 0700 directories, 0600 socket, renderer PIDs 88380/89046, zero effective capabilities, NoNewPrivs 1, seccomp 2. No live service used. `pair.log`, `probe.log`, `cleanup`: both workspaces, staged files, private runtime, profile and servers removed/stopped.

`tests` reran GN check and protocol 23/23, server 53/53, client 94/94. `probe.log`: strict minibox SSH heavy fixture, click with credit withheld, exact 2,097,152 RGBA bytes, reset/retransfer and destroy, resize baselines, stale generations, disconnect and explicit takeover. No product or fixture edits.
