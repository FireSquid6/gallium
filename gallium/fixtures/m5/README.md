# M5 session and storage fixture

After M4 releases the port, stage exactly these three files **flat** in a fresh
private directory on the remote host (see [M2](../../../GALLIUM_M2_SMOKE.md)):

```bash
font=third_party/blink/web_tests/third_party/Tinos
files=(gallium/fixtures/m5/index.html "$font"/{tinos-bold.ttf,LICENSE.txt})
```

From that directory run `python3 -u -m http.server 38762 --bind 127.0.0.1`.
Wait for the bind announcement. Use only `http://127.0.0.1:38762/` on the
remote host for the gate, without forwarding. Stop with Ctrl-C. `/` and
`/index.html` serve the same file as distinct documents A and B.

## Visible checks

Coordinates are page CSS pixels at 100% zoom, viewport at least 600x400.
Wait for each visible result. Use two different named sessions on one account.

1. In the first session open `/` (`M5 A`). A clean profile shows `empty` twice.
   Click **Write RED** (108,180): expect `cookie-RED` and `local-RED`.
   Click **Bump** (108,348) twice: expect `JS counter: 2`.
2. In the second session open `/index.html` (`M5 B`). Expect both RED values
   and counter 0. Close the last attached **window** of the first session,
   not its tab. In B click **Write BLUE** (300,180). Expect `cookie-BLUE`
   and `local-BLUE`.
3. Reattach to the first session without navigating. A must still show the
   RED snapshot and counter 2. Click **Read both** (492,180): both values
   turn BLUE, counter stays 2. **Bump** must advance it to 3, proving the
   original JS variable is live, not just a retained picture.
4. In A click **Go to B** (300,348). Check the URL and title change to
   `/index.html` and `M5 B`, both BLUE values remain and counter resets to 0.
   Use the link, not Back (which can restore a cached document).

The cookie is a session cookie; persistence across server restarts is not tested.
Only the fixture's `gallium_m5` cookie and localStorage key are read or written.

## Local Chromium check only

From the repo root in Bash, define `files` as above, then:

```bash
workspace=$(adm create)
id=$(jq -r .id <<<"$workspace")
dir=$(jq -r .directory <<<"$workspace")/site
mkdir "$dir"
cp "${files[@]}" "$dir/"
adm exec "$id" python3 -u -m http.server 38762 --bind 127.0.0.1 --directory "$dir"
adm logs "$id"  # confirm Serving HTTP before continuing
url=http://127.0.0.1:38762/
open_page() { adm exec "$id" chromium --ozone-platform=wayland --no-first-run --no-default-browser-check --app="$1"; }
open_page "$url"
adm wait-window "$id" --title 'M5 A'
```

Inspect `adm screenshot "$id" "$dir/../check.png"` after each change. Use
`adm click "$id" 108 180` etc. for step 1. Then `open_page "${url}index.html"`
and `adm wait-window "$id" --title 'M5 B'`. Check `adm windows "$id"` for
window offsets (add 640 to B's x if tiled on the right). Leave A open instead
of detaching; repeat the BLUE write, read, bump and navigation checks. Run
`adm destroy "$id"` to stop both Chromium and the local server and remove the
staged files. This checks the fixture, not Gallium detach or session routing.
