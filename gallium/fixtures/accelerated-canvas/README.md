# Accelerated HTML Canvas2D check

Follow [the NVIDIA hardware recipe](../media-rendering/WEBGL.md) with a fresh
matching build, desktop server in its own socket namespace, and a disposable
minibox `adm` client over strict OpenSSH. Leave the installed service alone.
On minibox, verify `/opt/google/chrome/chrome-sandbox` is root-owned mode
4755 and set `CHROME_DEVEL_SANDBOX` to that path for the client. Use the
client flags `--gpu-sandbox-start-early --gpu-sandbox-failures-fatal=yes`.
Require `Seccomp: 2` and `NoNewPrivs: 1` on GPU and renderer processes. Add
`--enable-logging=stderr --vmodule=html_canvas_element=1` on the server.
Serve only `index.html`, `grid.html` and [marker.svg](../media-rendering/marker.svg) using
[the two loopback ports](../media-rendering/CANVAS.md), without CORS.

1. Open `http://127.0.0.1:38785/`. Require **Opaque ready**, purple with a
   yellow upper-left square, black lower-left cutout and **DOM above 2D**
   overlapping the lower right. Click **Update**: require **Canvas updated**,
   green, yellow upper right, same cutout and DOM overlap. Require a server
   `Gallium accelerated Canvas2D readback 512x384` for each draw, one image
   per supported export and corresponding wire/client presentation. A GPU
   process or a matching software screenshot alone does not establish this.
2. Click **Burst**. After the finite sequence stops, require **Burst complete**,
   blue with yellow top center. No further click or redraw should be needed.
   Intermediate draws can show gray while deferred. A burst alone does not
   prove that the renderer hit the rate limit.
3. Click **Taint**. Require **Taint confirmed** (`SecurityError`), zero images,
   a gray canvas with partial status and no old pixels or marker. Marker
   failure or an unexpectedly readable canvas is a failure.
4. Reload with `?alpha`. Require **Alpha ready** with pink showing through the
   cutout instead of black. Click **Oversize** (512×513): require **Canvas
   oversized**, gray canvas with partial status, no purple or red pixels, and no
   successful oversized readback. Reload to verify a fresh clean export.
5. Open `/grid.html` to draw nine 160×160 canvases once in a single task
   (921600 bytes). Check for a `Gallium deferred accelerated Canvas2D readback`
   log and then nine successful GPU reads in total, nine images presented
   without further input, eight blue tiles and one green at bottom right.
   Without a deferral log this verifies the grid, not the retry.

Only top-left, non-single-buffered RGBA/BGRA8 producer snapshots matching the
current 2D transfer qualify for GPU readback. The renderer main thread shares
1 MiB and eight attempts per 1/30-second window, capped at 1024 per dimension
and 262144 pixels per image. Readback is synchronous. Over-budget transfers
clear the old export and request a weak, coalesced retry of the latest frame;
continuous contention has no fairness guarantee. No texture or page fallback.

## Recorded run before element placeholders

`accel.UCFDwwq3a`, minibox-one Wayland client → desktop NVIDIA RTX 5070
(ANGLE OpenGL ES 3.2). Confirmed GPU PID 2102957 via `nvidia-smi pmon`,
renderer 2103770 and client GPU process 1986113 sandboxed as above. Client
UI used software compositing. The isolated server and bridge shared only a
scratch socket through private bind mounts. Installed PID and socket inode
were unchanged before, during and after cleanup.

Wire commits 4 → 6 showed the opaque update and overlap. Burst reset on
8, 10 and 12, then settled at 15. Taint cleared the view on 17; alpha
passed on 18; oversize cleared it on 19. Both rejections had zero images
and 44-byte resets. The grid logged eight reads, one deferral and one final
read before presenting nine images at 20. WebGL draw/update passed at 22 → 23.
Evidence: `/data/gallium/accel.UCFDwwq3/` (`a.build`, `final.journal`,
`browser.journal`, `apps.log`, screenshots, `*.sandbox`, `gpu`, `cleanup`).
