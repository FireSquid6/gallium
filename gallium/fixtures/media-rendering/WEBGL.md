# Hardware WebGL element check

Use a fresh matching [M4 pair](../../../GALLIUM_M4_SMOKE.md) with site isolation,
normal sandboxing and the changed Blink, cc and Gallium sources. Serve only
`webgl.html` and the desired regression fixtures on server loopback as in
[CANVAS.md](CANVAS.md). On Linux builds with `use_headless_gbm=true`, an
accessible DRM render node and matching EGL drivers, these **optional server
arguments** selected ANGLE on the tested NVIDIA desktop:

```sh
--ozone-platform=headless --enable-gpu --use-gl=angle --use-angle=gl-egl --render-node-override=/dev/dri/renderD128 --gpu-sandbox-failures-fatal=yes
```

Do not set an Ozone dump path. Confirm the renderer in the fixture console
and check the GPU process command line. Require `Seccomp: 2` and
`NoNewPrivs: 1` for both GPU and renderer. Software GL or unavailable WebGL
is not a pass. Do not relax sandboxing or enable unsafe fallback.

In a disposable `adm` client, navigate to `http://127.0.0.1:38785/webgl.html`:

1. **WebGL ready**: blue with an upper-right white square.
2. Click **Update WebGL**. Require **WebGL updated**, orange with the square
   at upper left. Both presentations must show **DOM above GL** overlapping
   the lower right. Each draw is one-shot with default buffer discard; check
   one image in each export and a client presentation for the wire update.
3. Click **Resize beyond limit**. Require **WebGL oversized** and a visible
   gray element with partial status, zero images, no orange or green canvas.
   Navigate back to the original URL and require a fresh blue frame.

Only an owned, active, origin-clean HTML WebGL drawing buffer is eligible.
Readback is synchronous during changed-resource preparation, after resolve
and before swap, not from a mailbox, compositor output or page. The limit
is 1024 per dimension and 262144 pixels per read; protected and half-float
buffers are excluded. The software Canvas2D asset budget and encoder rate
limit also apply. The encoder limit does not throttle GL readback.
See [accelerated Canvas2D](../accelerated-canvas/README.md) for its separate
check. Arbitrary texture layers still reject the page.

## Recorded run before element placeholders

Build `webgl.JhWenInma`, `minibox-one` Wayland client → `desktop` NVIDIA
RTX 5070 (ANGLE OpenGL ES 3.2) over strict OpenSSH. The transient server and
bridge each used a private bind mount of the same scratch socket directory;
the installed service PID and socket inode stayed unchanged. Only the test
client used `--gpu-sandbox-start-early --gpu-sandbox-failures-fatal=yes`;
its UI used software compositing. Server GPU 2038780, renderer 2040469 and
client GPU process 1951224 all had Seccomp 2 and NoNewPrivs 1. Wire 6 → 7
presented the two GL frames, 9 reset with 43 bytes, and reload 10 presented
blue again. Cross-site child revision 0 → 1 also passed. Evidence:
`/data/gallium/webgl-nv.tZ9CsiET/` (screenshots, `final.journal`, `apps.log`,
`sandbox`, `client.sandbox`, `frame.sandbox`, `before`, `after`, `cleanup`).

The reverse direction did **not** pass hardware validation. Mesa on the AMD
server started helper threads before sandboxing (GPU Seccomp 0); early
sandboxing denied the render node and `libEGL.so.1`. Do not use that route.
The default software Canvas2D draw, update and taint rejection passed on
that server. Build and regression logs: `/data/gallium/webgl.JhWenInm/`.
