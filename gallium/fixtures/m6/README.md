# M6 per-tab control fixture

After M5 releases the port, stage these files **flat** in a fresh private
remote directory as in [M2](../../../GALLIUM_M2_SMOKE.md):

```bash
font=third_party/blink/web_tests/third_party/Tinos
files=(gallium/fixtures/m6/index.html "$font"/{tinos-bold.ttf,LICENSE.txt})
```

There run `python3 -u -m http.server 38762 --bind 127.0.0.1`. Wait for the
bind announcement. No forwarding. Stop with Ctrl-C. Open these URLs in
**separate tabs**, not successive navigations of one tab:

- `http://127.0.0.1:38762/` — teal **M6 A**
- `http://127.0.0.1:38762/index.html` — amber **M6 B**

Each document has independent in-memory counters. Wait for the matching title,
viewport dimensions, counters and three CLEAR markers. Use left mouse only.
Coordinates below are page CSS pixels (at least 480 x 320); convert to desktop
pixels using the displayed page origin and scale. Save screenshots at each
checkpoint. Use separate `adm` workspaces so operating one window cannot
release held input in the other.

## Gallium checks

1. In one session let window 1 control A and window 2 create and control B.
   In A click (120,78) once and press `x` once. In B click twice and press
   `x` twice. Each click adds one click and one pointer down/up pair; each
   `x` adds one key down/up pair. Check independent totals against each
   starting snapshot. Key repeats are ignored; use Shift_L for holds.
2. Select A in window 2. Require observer status and A's counters. Record
   A's `window.innerWidth x window.innerHeight`. Resize only window 2 with
   `adm resize "$two" 960 540`. Confirm the new window bounds and scaled
   view but identical reported dimensions in both views. Resize window 1
   to a different size: both views must now report its new **page** size.
3. In window 1 move to (80,280), hold Shift_L, press left and keep it down
   (ARMED), then move to (360,280). Require `Keys: ShiftLeft`, `Left: HELD`,
   `Drag: ACTIVE` with the destination and an increased move count in both
   views. Only held moves under native pointer capture count; do not assert
   a particular number of move samples. No hover, blur, timer, resize or
   focus change resets the gesture.
4. Without releasing either input, take control in window 2. Require reversed
   roles and all three CLEAR markers **before** releasing anything locally:
   one additional key up and one pointer up **or** cancel, no extra click.
   Record counts. In window 1 release left and Shift_L, then click (120,78)
   and press `x`. In window 2 do the same click and `x` once. Confirm both
   views show exactly one additional click, pointer pair and key pair over
   the post-cleanup baseline, with no extra releases. Repeat the drag in
   window 2 and release normally; require ACTIVE then CLEAR. Use ordered
   server/protocol evidence for stale queued events, not a timed pause.
5. Repeat the hold and drag in window 2. Terminate only its bridge. Wait for
   server disconnect detection. Window 1 must see the same cleanup as step 4
   but remain an observer. Release window 2's local input. Repeat the click
   and `x` in window 1 before and after explicit takeover: only the latter
   pair counts. Verify all claims, including B if still owned, were released
   using server evidence. The page itself cannot identify the sender.

## Local stock Chromium sanity check only

From repo root in Bash with `files` above, run interactively. Inspect each
PNG before continuing; if the compositor still shows the preceding state,
recapture without repeating the input. Stop on failure and clean up the
workspace. This tests actual input and normal release, not Gallium ownership.

```bash
workspace=$(adm create)
id=$(jq -r .id <<<"$workspace")
site=$(jq -r .directory <<<"$workspace")/site
out=$(mktemp -d)
mkdir "$site"
cp "${files[@]}" "$site/"
adm exec "$id" python3 -u -m http.server 38762 --bind 127.0.0.1 --directory "$site"
adm logs "$id"  # require Serving HTTP on 127.0.0.1
url=http://127.0.0.1:38762/
curl -fsS "$url" | cmp - "${files[0]}"  # require success before launch
open_page() { adm exec "$id" chromium --ozone-platform=wayland --no-first-run --no-default-browser-check --app="$1"; }
open_page "$url"
adm wait-window "$id" --title 'M6 A'
adm resize "$id" 800 480
adm screenshot "$id" "$out/ready.png"  # 800 x 480, zero counters
adm click "$id" 120 78
adm key "$id" x
adm move "$id" 80 280
adm key-down "$id" Shift_L
adm button-down "$id" left
adm move "$id" 360 280
adm screenshot "$id" "$out/held.png"  # ACTIVE, both down 2 up 1
adm button-up "$id" left
adm key-up "$id" Shift_L
adm resize "$id" 1120 420
adm screenshot "$id" "$out/clear.png"  # 1120 x 420, CLEAR, both down 2 up 2
open_page "${url}index.html"
adm wait-window "$id" --title 'M6 B'  # verify B origin (560,0) before click
adm click "$id" 680 78
adm key "$id" x
adm screenshot "$id" "$out/b.png"  # both 560 x 420; B down/up 1, A unchanged
adm destroy "$id"  # stops local HTTP server too
```
