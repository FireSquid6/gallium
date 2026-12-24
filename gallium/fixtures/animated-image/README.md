# Finite animated image

From the checkout root on the browser host, run these in separate shells.
Wait for both listening messages. Stop both with Ctrl-C after the check.

```sh
python3 -u -m http.server 38783 --bind 127.0.0.1 --directory gallium/fixtures/animated-image
python3 -u -m http.server 38784 --bind 127.0.0.1 --directory gallium/fixtures/animated-image
```

Start observing presentations **before** navigating. Use a fresh visible tab at
100% zoom. The page reveals the decoded image once and sets the title; there
are no subsequent script updates, timers or CSS animations. A GET or a ready
title alone does not establish presentation.

- `http://127.0.0.1:38783/` → `Gallium GIF ready`. On navy, sample the center
  at (96,96) CSS pixels relative to the content viewport. The 96×96 square
  plays **red `#e03040` → amber `#ffb435` → green `#16b66a`** once and stops.
  Require at least one nonterminal color followed by green on distinct client
  presentations, with no unsupported state. Check a fresh baseline of the same
  completed document (reattach without reloading) still shows green. A lone
  green screenshot is inconclusive; repeat with observation armed earlier.
- `http://127.0.0.1:38783/?protected` → `Gallium protected GIF ready`. Only the
  image comes from port 38784, without CORS. Stock Chromium displays the same
  sequence, but drawing this image would taint a canvas. In Gallium require
  explicit unsupported rendering or a protected placeholder with warning,
  never an exported frame, cached clean-image reuse or stale previous view.
  Run after the clean case as well as on a cold connection.

For a deterministic check of saved client presentations, run this Bash snippet
from the evidence directory. Supply the initial, intermediate, terminal,
post-completion and fresh-attachment screenshots in order. The sample point
assumes a 1280×720 `adm` window with the default toolbar and scale. Capture
on client presents rather than sleeping; a coalesced intermediate frame means
this stronger three-color check needs a new capture.

```bash
check_frames() (
  set -eu
  test "$#" = 5
  for expected in E03040 FFB435 16B66A 16B66A 16B66A; do
    actual=$(magick "$1" -format '%[hex:p{104,207}]' info:)
    test "${actual:0:6}" = "$expected" || { echo "$1: $actual != $expected"; exit 1; }
    shift
  done
)
check_frames red.png amber.png green.png completed.png reattached.png
```

Run Chromium's existing controlled-clock tests for advancement, incomplete
frames, finite repetitions and activation with
`out/Gallium/cc_unittests --gtest_filter='ImageAnimationController*'`.
Correlate baseline/delta application and client presents; don't assume one
wire update per frame. Check clean asset references resolve after a reset and
that protected input reaches neither pixel decode for export nor asset emission.
Inspect client output, not server page pixels or canvas copies of the GIF.

Reproduce and inspect the original silent, single-pass asset with ImageMagick:

```sh
cd gallium/fixtures/animated-image
magick -size 96x96 -delay 150 xc:'#e03040' xc:'#ffb435' xc:'#16b66a' -loop 1 signal.gif
magick identify -format '%wx%h %T %[pixel:p{48,48}]\n' signal.gif
! grep -aq NETSCAPE signal.gif  # No GIF repeat extension.
```
