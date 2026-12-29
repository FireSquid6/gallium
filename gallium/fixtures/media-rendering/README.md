# Local rendering probes

Independent cases: `canvas.html`, `webgl.html`, `tainted.html` + `marker.svg`,
and `video.html` + `motion.webm`. Reload to reset. No external assets.

## Stock Chromium check

From this directory, in Bash (run only the servers for the cases under test):

```bash
session=$(adm create)
id=$(jq -r .id <<<"$session")
dir=$(jq -r .directory <<<"$session")
trap 'adm destroy "$id"' EXIT
adm exec "$id" python3 -m http.server 38785 --bind 127.0.0.1 --directory "$PWD"
# Second origin only for tainted.html; no CORS grant.
adm exec "$id" python3 -m http.server 38786 --bind 127.0.0.1 --directory "$PWD"
# Video needs byte ranges. Serve just these two files.
adm exec "$id" bun "$PWD/serve-video.ts"
base=http://127.0.0.1:38785
curl -fsSI "$base/canvas.html"
curl -fsS -D - -r 0-1 http://127.0.0.1:38787/motion.webm -o /dev/null  # expect 206
adm exec "$id" chromium --ozone-platform=wayland --no-first-run --disable-background-networking "$base/canvas.html"
open_page() { adm key "$id" ctrl+l; adm type "$id" "$1"; adm key "$id" Return; }
shot() { adm wait-window "$id" --title "$1" && adm screenshot "$id" "$dir/$2.png"; }
shot 'Canvas ready' c
adm click "$id" 75 336
shot 'Canvas updated' cu
open_page "$base/webgl.html"
shot 'WebGL ready' gl
adm click "$id" 75 336
shot 'WebGL updated' glu
open_page http://127.0.0.1:38787/video.html
shot 'Video ready' v
adm click "$id" 75 336
shot 'Video at 3 s' vs
adm click "$id" 160 336
shot 'Video playing' vp
# Repeat while playing until a different frame is visible; no timing assertion.
adm screenshot "$id" "$dir/vp2.png"
open_page "$base/tainted.html"
shot 'Taint confirmed' t
# Inspect screenshots before cleanup; adjust clicks to the visible buttons if needed.
adm destroy "$id" && trap - EXIT
```

Observed in disposable adm 0.1.0, stock Chromium 158.0.8127.88 on Wayland at
1280×720. Inspected screenshots; workspace and servers destroyed afterward.
Titles match the visible status. A title alone does not prove presentation.
The white DOM label must overlap the lower right edge throughout each positive case.

- **Canvas ready**: purple, yellow square upper left. **Update canvas** →
  **Canvas updated**: green, square upper right.
- **WebGL ready**: blue, white square upper right. **Update WebGL** →
  **WebGL updated**: orange, square upper left. Both canvases draw only on
  load and click. Unavailable, failed or lost WebGL is not a pass; don't force a backend.
- **Video ready**: paused blue, white square at (8,28) within the video.
  **Seek to 3 s** → **Video at 3 s**: paused red, square at (200,28).
  These cues check submitted frame timestamps, not just `seeked`: an early
  trial with Python's HTTP 200 response showed the initial blue frame after
  `seeked`. Bun 1.4.4 returned 206 and both frame checks passed.
  **Play loop** → **Video playing**: the square moved right and wrapped back
  in subsequent screenshots. The four-second loop changes blue to red at 2 s.
  No timer, animation, recurring frame callback or JS repaint drives playback.
- **Taint confirmed**: gold circle on teal in stock Chromium; the single
  `getImageData` attempt threw `SecurityError`. Do not treat visible pixels
  as permission to export a protected resource.

These are browser reference results, not Gallium acceptance, GPU acceleration
proof or a hardware decoder test. Verify Gallium's actual layer/asset paths
separately; unsupported content must be explicit, never a page-pixel fallback.
No public provider or DRM coverage.

For the same-origin HTTPS VP8 + Opus fixture, controller and private sink checks,
see [Clear playback](CLEAR.md).

## Gallium video check

Use a disposable [M4 pair](../../../GALLIUM_M4_SMOKE.md) with the software
server, normal sandbox and site isolation. Copy `video.html`, `motion.webm`
and `serve-video.ts` into a private directory on the server. Run
`bun serve-video.ts` there. The explicit range handler is needed on Bun
1.3.3, which returned 200 for a plain `Bun.file` response. Check on the server:

```sh
clip=http://127.0.0.1:38787/motion.webm
curl -fsS -D - -r 0-1 "$clip" -o /dev/null     # 206, bytes 0-1/2932
curl -fsS -D - -r 1500- "$clip" -o /dev/null   # 206, bytes 1500-2931/2932
curl -sS -D - -r 3000- "$clip" -o /dev/null    # 416, bytes */2932
```

Connect the real `adm` client over SSH. Open `http://127.0.0.1:38787/video.html`
using the literal host. The overlapping DOM label now makes this a denial
check: require the label over a gray rectangle, no video marker or video
asset on the wire, and no stale frame after seek, playback or reset. Same-origin
video also requires an unobstructed, fully visible 1:1 draw without child slots.
Use [clear.html](CLEAR.md) for the unobstructed playback check.

Click **Cross-origin source**: the same element reloads the same silent clip
from `localhost` without CORS. Require **Cross-origin video ready** in the
title, a gray video rectangle with partial status, the overlapping DOM
label, zero exported images and no stale square. Reload the original URL and verify the overlap still denies video. Navigate away to
[the child-frame check](../embedded-frame/README.md) and verify the parent
slot and child updates. Stop both fixtures and the disposable pair.

**Recorded run before element placeholders:** `video.FAdfyoJ1h`, desktop → minibox-one, strict OpenSSH.
Client presents 8 and 10 showed blue and red. Playback after the paused
seek showed the square moving and wrapping, red → blue → red (91–108),
with the overlapping label intact. Each sampled motion delta carried one
new image. Source change reset 149 (45 bytes); reload 152 restored blue.
Child revisions 0 and 1 presented at 156 and 158 with distinct sandboxed
renderers. See `/data/gallium/video.FAdfyoJ1/` (`h.*`, `sync.png`, `range`,
`cleanup`). A separate throwaway diagnostic build marked a metadata copy
protected or marked the surface a reflection at the synthetic 3 s seek.
Both cleared the prior image (44-byte resets, `fault.*`); neither injection
is in the final build. No protected media or CDM was used.

## Missing element regression

Build `media.s24FREgJb`, matching sandboxed pairs over strict OpenSSH, evidence
in `/data/gallium/media.s24FREgJ/` (`final.journal`, `b.apps.log`, screenshots
and `nv/` for hardware). On the software minibox server, clean → tainted →
DOM update → reload presented at 6 → 8 → 9 → 11. Initial taint passed at 14;
`bitmaprenderer` rejected the page at 15. The silent VP8 source change showed
only the video in gray at 46, with its overlapping label intact; reload was
blue at 50. Sibling omission/recovery and nested leaf updates still worked.
Rounded corners, a blur, multiply blend and two 400×400 canvases together
rejected the page in separate negative checks.

On the isolated desktop RTX 5070 server, WebGL draw, update, oversize and
reload presented at 6 → 8 → 10 → 12. Accelerated Canvas2D clean → taint and
alpha → oversize → reload presented at 14 → 16 and 18 → 20 → 22. Each
missing element reported zero images and one placeholder. Only the three
clean Canvas2D draws logged accelerated readbacks. No forced context loss,
protected playback or CDM test.

## Regenerate the original visual clip

```bash
ffmpeg -f lavfi -i 'color=blue:s=320x180:r=8:d=2[a];color=red:s=320x180:r=8:d=2[b];[a][b]concat=n=2:v=1:a=0[base];color=white:s=48x48:r=8:d=4[box];[base][box]overlay=x=8*n:y=28' -an -pix_fmt yuv420p -c:v libvpx -g 8 -b:v 100k motion.webm
ffprobe -v error -count_frames -show_entries stream=codec_type,codec_name,width,height,nb_read_frames:format=duration,size motion.webm
```

FFmpeg n9.0.2: 2,932 bytes, 4 seconds, one 320×180 VP8 stream, 32 frames,
no audio stream.
