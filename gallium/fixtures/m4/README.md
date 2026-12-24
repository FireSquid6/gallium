# M4 browsing fixture

After M3 releases the port, stage only these files **flat** in a fresh private
server directory as in [M2](../../../GALLIUM_M2_SMOKE.md):

```bash
font=third_party/blink/web_tests/third_party/Tinos
files=(gallium/fixtures/m4/{index.html,b.html,c.html,page.css}
       "$font"/{tinos-bold.ttf,LICENSE.txt})
```

From that directory run `python3 -u -m http.server 38762 --bind 127.0.0.1`.
Wait for the bind announcement. For the gate, serve only on the remote host;
no forwarding or URL rewriting. Stop with Ctrl-C.

## Visible checks

Start in a fresh controlled tab. Use a 960×540 **page** viewport at 100% zoom.
Coordinates below are CSS pixels relative to content, not the desktop. Account
for browser chrome and any scaling. Wait for each visible result before acting.
Check the address, selected title and completed loading state on each navigation;
use browser events to check brief loading transitions rather than delaying requests.

1. Enter `http://127.0.0.1:38762/` in the address bar. Expect `M4 A`, teal
   `Page A`. Click **Go to B** (90,108): same tab, `/b.html`, `M4 B`, amber
   `Page B`. Back returns to A at `/`; Forward returns to B. Reload once:
   same URL, title `M4 B reloaded`, heading `Page B reloaded`. This marker
   uses Chromium's navigation type, not request counts or history restores.
2. Click **Clicks: 0** (160,168) once: `Clicks: 1`. Click the white Text
   field (160,228); it turns amber. Type `mint42` with the keyboard. Expect
   `mint42` in the field and `Result: MINT42` instead of `Result: empty`.
3. Set the client desktop clipboard to `sentinel`. Wheel down over the page
   until the heading disappears and the teal footer shows `Drag to copy:`,
   a white strip and `End of B`. Drag horizontally from (51,436) to (265,436)
   at the bottom scroll limit (y = viewport height minus 104). Only `PAGE-482`
   should be highlighted purple. The desktop clipboard should still contain
   `sentinel`. Press Ctrl+C; paste into a desktop editor and expect exactly
   `PAGE-482`, without whitespace. Use CLIPBOARD, not Linux primary selection.
4. Copy `desk-73` from the desktop editor. Wheel back to the very top, wait
   for the heading to settle, then click Text and confirm amber focus. Ctrl+A
   then Ctrl+V replaces `mint42` with `desk-73`; expect `Result: DESK-73`.
5. Left-click **Open C in new tab** (160,108). This is an ordinary
   `target="_blank"` anchor. Require a second tab in the same session, not
   a separate window or replaced B. Check `/c.html`, title `M4 C`, lavender
   `Page C` and `New tab destination`. Select B again: `Clicks: 1` and
   `Result: DESK-73` remain. Close C and verify B remains.

The document scrolls natively with the scrollbar hidden. The field, caret,
selection and clipboard edits are Chromium's; if they fail, inspect export
errors and scroll/selection commits rather than simulating them in JS.

## Local fixture check only

Stage the same files locally and run the same server command. In a disposable
`adm create` workspace, use `adm exec "$id" chromium --ozone-platform=wayland
--no-first-run --no-default-browser-check http://127.0.0.1:38762/` and
`adm wait-window "$id" --title 'M4 A'`. Repeat the steps above, inspecting
`adm screenshot` results. `adm clipboard write "$id" desk-73` and
`adm clipboard read "$id"` can substitute for the editor to check exact text.
Stop the local server and `adm destroy "$id"` before remote testing.
Local Chromium does not verify Gallium paint support, session routing or SSH.
