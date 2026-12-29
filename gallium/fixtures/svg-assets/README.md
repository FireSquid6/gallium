# Inline SVG with a static PNG — protocol 15

Serve this directory twice on the disposable server, with `python3 -m http.server
--bind 127.0.0.1 PORT` on ports 38783 and 38784, without CORS headers. Both PNGs
are original 64×64 RGB swatches. The HTML uses ordinary SVG paint, not a canvas
or a serialized SVG asset.

Use a new native session with the [animation smoke](../../../GALLIUM_ANIMATED_SMOKE.md)
SSH recording harness. At 1280×720, scale 1, navigate from blank to
`http://127.0.0.1:38783/` with the following suffixes in order. Wait for
`SVG ready NAME` and the corresponding render or error, not a fixed delay.
Save `NAME.png` from adm; after each of the first two screenshots click (81,184)
inside the clipped area. Keep the full `wire.*` trace beside the screenshots.

| Suffix | Name | Expected result |
|---|---|---|
| `?opaque` | opaque | Other port, no CORS: clipped gray `protected-image`, no bitmap bytes |
| none | clean | Same-origin red/green PNG over blue, clipped to 48×40, then a hard-stop amber/purple gradient crossing the clip edge |
| `?filter` | filter | Gaussian blur: unsupported, cleared content |
| `?mask` | mask | Gradient-filled luminance mask: unsupported, cleared content |

Run `python3 /path/to/svg-assets/verify.py` in the capture directory (ImageMagick 7).
It compares all 7,680 pixels per SVG against integer rectangles, checks painter order
including retained suffixes, and requires exactly one 64×64 pending asset, demand,
16,384-byte RGBA chunk and acknowledgment. No other page may send image assets or
chunks. The canonical static ID must match the masked body: only 1,408 pixels
survive the 48×40 clip and 32×16 opaque overlap. All other samples must be
transparent black. This checks **wire emission**, not decoder internals.
A plain white circle mask is already supported and is not the negative case.

## Historical protocol 14 evidence — b84ce53c51 (before masking)

```sh
cd /data/gallium/svg-assets.UkvSvvtX
echo 'b14d5de0678dc944c7a1335e04870159e80763ce7fb8c2b01b134f1ac18dd981  evidence.sha' | sha256sum -c -
sha256sum -c --quiet evidence.sha
python3 verify.py
```

Reused `/data/gallium/anim-client.PxJ7pDot` (build ID
`8bdf2ceef0cd-anim-client.PxJ7pDot`); checkout and build workspace matched the
source manifest. `results.sha`, `bin.verify`, `final.sha` identify the same server,
bridge and staged client as the animation smoke. No product changes or rebuild.
GN check and protocol 23/23, server 53/53, client 94/94 passed. `probe.log` covers
heavy image credit/reset, controller changes and embedded-frame input over SSH.

Minibox-one adm `s-WWdho5`, PID 155482, strict SSH to desktop private bwrap
server, site isolation, disposable profile and runtime (0700, socket 0600).
`wire.95438`, view 6: protected 130 and clean 133→134 (both clicked after
presentation), unsupported 137/140. The new client used the same server as an
exploratory run (`s-Z8hgTL`); both PNG requests revalidated with HTTP 304.
Both workspaces, staged files, servers, runtime and profile were cleaned up.
No live service, external content or change to static image authorization.
