# Native generated-asset regression — a251d5e542

Evidence: `/data/gallium/generated.RmbQD0Kq/` on desktop. `head` is
`a251d5e542986a520e2dff2e921c8a5c37df2a34`. Reused `out/Gallium` from
`/data/gallium/workspace/src`, not an installed pair. All 253 entries in
`/data/gallium/anim-client.PxJ7pDot/overlay.sha` matched both checkouts;
`results.sha` matched the binaries, tests, build flags and args before and
after. The embedded ID `8bdf2ceef0cd-anim-client.PxJ7pDot` alone would not
establish this. `tests` reran GN check `//gallium/*` and 23 protocol, 53
server and 94 client tests successfully. SHA-256:

```
5ec822633319be8e6d206dae20f4420c37d1dce22867c43298ff764e0fb0210b  overlay.sha
8fb3dd0ee2a074edfed1b1cb369637a126358843e64c88d53d717fceea6bd2eb  gallium_server
c84720910df834d282a76b891cb960a612bb50bcb94af01c6e5a8dcdfb660c48  gallium_client
9465912dc51921652a48a121f82129de3f185efe2e7ee51d081d71aca9a117a8  fixture.sha
```

`client.sha` and `mini.verify` cover the staged client runtime. Minibox-one
Wayland `adm` s-lXxigF (1280×720) used the root-owned 4755 Chrome helper,
early/fatal GPU sandbox and software UI. Strict batch OpenSSH to
`firesquid@desktop.trex-city.ts.net` ran only the scratch bridge (`ssh`,
`bridge`). Both desktop bwrap namespaces mounted the same private runtime
at `/run/user/1000`, hiding the installed socket; neither live service was
used. `run` and `pair.py` record device mounts, separate profiles, site per
process and loopback servers. Only the nine hashed fixture files were staged:
38785 served the pages below, 38786 only `marker.svg`, without CORS. `pair.err`
records requests. No new product endpoint, font transfer or page capture.

## Native observations

Numbers are presentation commits in `apps.log` matched to `server/off.log`
(default) or `server/on.log` (NVIDIA), not renderer-local export counters.
Screenshots are named below. `pixels` samples (60,160), (200,160), (300,160),
(380,160), (60,365) in order.

- [Bitmap glyph](../bitmap-glyph/README.md): three image draws, zero
  placeholders, A/B and C/D outlines with one small and two large faces.
  `before/full/restored.png` (28 → 30 → 31), click (77,132) twice. The green
  square resolved after the loading state. Trimming white from 230×160+10+160
  yielded identical 214×129 pixels across all three (`glyph.trim`); showing
  the square moved the block down 2px, hiding it restored the original crop.
  `font.sha` identifies desktop Noto Color Emoji. No separate wire asset-ID
  inspection. `m8/late-paint.html` (67,137) showed the face, three green
  squares and one gray with partial status (`latefull.png`, 24); toggling
  off cleared the warning (`lateoff.png`, 21, earlier cycle).
- [Software Canvas2D](CANVAS.md): `c1–2.png` (43 → 45), (88,355) switched
  purple to green and moved yellow right under the DOM overlay.
  `tainted.html?transition` (341,204) replaced purple with gray, **Taint
  confirmed**, zero images, one placeholder (50). DOM update (243,204)
  preserved denial (53); reload restored clean pixels (56). Initial taint
  also denied (59); unrelated bitmaprenderer rejected the page (62, 44-byte
  reset). See `t1–6.png`. Default WebGL was unavailable (`defaultgl.png`),
  not counted as a pass. No unsafe software fallback.
- [Hardware WebGL](WEBGL.md): strict NVIDIA recipe, RTX 5070 driver 620.70.06,
  ANGLE OpenGL ES 3.2 in console and GPU PID 100954 in `gpu`. `gl1–4.png`
  (11 → 13 → 15 → 18): update (89,357) changed blue to orange and moved
  white left, DOM still above GL. Resize (210,357) gave gray partial, zero
  images and one placeholder; reload restored blue.
- [Accelerated Canvas2D](../accelerated-canvas/README.md): `/`, buttons at
  y=460, x=69/128/177, then `/?alpha`, x=241 and reload. `a1–7.png` (21,
  23, 33, 35, 38, 40, 43): 512×384 accelerated reads, update, blue burst
  completion, confirmed taint denial, pink cutout, oversize denial and clean
  recovery. Both denials showed gray and zero images. `/grid.html` logged
  eight 160×160 reads, one deferral then the ninth read without input;
  presentation 46 → 47 resolved the placeholder to green (`a8.png`).

`*.sandbox` records Seccomp 2 and NoNewPrivs 1 on client GPU and server
GPU/renderers. Protected-video exclusions remain in `html_canvas_element.cc:349`
and `drawing_buffer.cc:484`; no protected stream or DRM playback was tested.
`adm` was destroyed, staged client removed, both servers stopped (`pair.log`),
wrapper exited 0, and scratch profiles, sockets and listeners were removed.
