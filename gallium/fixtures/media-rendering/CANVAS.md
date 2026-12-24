# Software Canvas2D regression

Use a matching disposable [Gallium pair](../../../GALLIUM_M4_SMOKE.md) with
normal sandboxing and site isolation. Include the modified `cc/layers/texture_layer*`
files, `third_party/blink/renderer/core/DEPS` and
`third_party/blink/renderer/core/html/canvas/html_canvas_element.cc` in the
build checkout. Put `canvas.html`, `tainted.html`, `unrelated.html` and `marker.svg` in a
private fixture directory on the server. From that directory run:

```bash
python3 -m http.server 38785 --bind 127.0.0.1 & first=$!
python3 -m http.server 38786 --bind 127.0.0.1 & second=$!
trap 'kill "$first" "$second"' EXIT
```

Check both URLs with `curl -fI` on the server (`canvas.html` on 38785,
`marker.svg` on 38786). Do not add a CORS grant. In the real client in
`adm`, connect over OpenSSH and use `http://127.0.0.1:38785/` with each path:

1. `canvas.html`: inspect **Canvas ready** (purple with yellow square at upper
   left). Click **Update canvas**. Inspect **Canvas updated** (green, yellow
   square at upper right). White **DOM above 2D** must overlap the lower right
   throughout. There is no recurring draw to repair a missed update. Expect one
   image in each export and a client raster/present following the wire delta.
2. `tainted.html?transition`: verify **Clean canvas** with a purple square.
   Click **Taint canvas**. The same element draws the second-origin marker.
   Require title **Taint confirmed** (`getImageData` threw `SecurityError`),
   a light gray square and partial rendering, no purple or marker. Expect
   `images=0` and `placeholders=1`. Click **Update DOM**: require **DOM updated**
   with the same gray square. Reload: purple returns and partial status clears.
3. `tainted.html`: require the same placeholder on initial load. A marker
   failure or an unexpectedly readable canvas is not a pass.
4. `unrelated.html`: the `bitmaprenderer` texture has neither canvas export
   role. Require **Bitmap transferred**, `unsupported texture` and a whole-page
   unsupported reset, not a gray element.

Stop both fixture servers, destroy the workspace and remove the disposable
server runtime. The check covers composited software Canvas2D only, not
accelerated contexts or arbitrary textures.

Before element placeholders, verified on `desktop` → `minibox-one` with build `canvas.YPZH6kFmb` (software
compositor, renderer PID namespaces and seccomp). Wire 6 → 7 changed the
canvas, and 11 and 13 cleared the two tainted views with 44-byte unsupported
messages. Local evidence: `/data/gallium/canvas.YPZH6kFm/b.*` (screenshots,
server journal, client log, sandbox status and build results).
