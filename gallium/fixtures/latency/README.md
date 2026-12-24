# Input to displayed response (M9 diagnostic)

Use the [M4 staging and picker recipe](../../../GALLIUM_M4_SMOKE.md) with the
matching release pair and a new dedicated session. Stage **only `index.html`**
in the private fixture directory on `minibox-one`. Serve there with
`python3 -u -m http.server 38762 --bind 127.0.0.1` on an unused port. Await
`Serving HTTP`, verify remote content and desktop refusal. No forwarding.
Record build IDs, hosts, link type/speed, concurrent load, SSH settings and
RTT/loss (e.g. `ping -c 20 minibox-one` if it resolves to the SSH peer).

On desktop use one fresh 1280×720 `adm` Wayland workspace. Navigate the
focused **controller** to `http://127.0.0.1:38762/`. Inspect an `adm screenshot`:
at 100% scale the teal scroll well starts at page origin + (32,32); subtract
that offset to get X Y. The blue step square starts at (384,112) in the page.
Use the actual origin, not necessarily the [M6](../../../GALLIUM_M6_SMOKE.md)
example below. Leave the window unobscured; no other input during the run.

```bash
out=$(mktemp -d /data/gallium/latency.XXXXXXXX)
export TMPDIR="$out"
/usr/bin/python -c 'import PIL; print(PIL.__version__)'  # Python 3 + Pillow
/usr/bin/python -Bu gallium/fixtures/latency/measure.py "$id" "$out/shots" 8 111 \
  --count 40 > "$out/results.jsonl"
tail -1 "$out/results.jsonl"
```

Require successful exit and a complete summary. Save the workspace logs,
server export/wire and client presentation traces alongside the JSONL and
inspect `shots/*.png`. For repeats use a fresh navigation in a new tab and
a new output directory. The helper stops the grid on completion. On failure
inspect `last.png`, stop updates or close the **tab** (detaching leaves JS
alive). Follow M4 cleanup, including destroying only your workspace.

## Warm text scroll (separate from M9)

Serve only `warm.html` on server loopback port 38795 as above. With a
1264×601 page at scale 1, navigate to `http://127.0.0.1:38795/warm.html`
and add `--warm` to the measurement command. This runs just the wheel loop
on a 64 px root scroll range. Compare `ready.png`, `down.png` and (for even
counts) restored `scroll.png` against a full-paint baseline. Alternate fresh
baseline/candidate pairs and inspect the wire lengths, not just timings.

`python3 -B gallium/server/scroll_test.py HOST BUILD_ID` uses a separate
controller on that fixture. It reconstructs the text layer from each delta
and compares commands and geometry to explicit full resets. The 26 lines
stay in the same local coordinates. Visible-rect culling removes the first
line going down and restores it going up. This is neither a layout change
nor a geometry-only update: an unchanged suffix can be retained, but the
omitted line must be sent again when it reappears. The second moving layer
only changes geometry. No new glyph assets are needed.

## Interpretation

- `adm control` sends real pointer, wheel and key events and captures local
  compositor PNGs over its private JSON-RPC socket. No server screenshots,
  page instrumentation clock, or DOM acknowledgement. Scroll alternates
  directions and detects the first new stripe at the entering edge, then
  waits for the opposite edge before the next wheel event.
- Clicks and ordinary `a` keystrokes advance a separate patch at (416,144).
  Its red channel is `97 * (clicks + input length) mod 256`; only `click`
  and `input` handlers advance it. `burst` uses the same field while 384
  M3-style flat rectangles repaint independently on animation frames. Before
  every burst key the helper requires another visible grid change, outside
  the timed interval. Check `grid_before` and `grid` against the traces.
  This stresses visual paint traffic, not cold image downloads.
- Report nearest-rank p50/p95 `upper_ms` by kind and count. These are
  **upper bounds** from desktop monotonic time just before input RPC to
  completion of decoding the first matching screenshot. Include `injection_ms`,
  `polls`, `final_capture_ms` and overall `capture_ms` (all polls including
  readiness). Injection and capture can overlap application work; don't
  subtract them. Sampling misses intermediate frames and can itself add load.
  Compare repeated runs under matched conditions, including stock Chromium
  if useful, before attributing burst differences to SSH queueing. This is
  serialized input, not sustained typing throughput or physical scanout.
  The 30 s wait limit diagnoses missing progress, not an acceptance target.
