# Isolated conic background

Serve this directory on the disposable browser host with
`python3 -u -m http.server 38831 --bind 127.0.0.1`. After the listening
message, use the matching sandboxed server and Wayland client over strict SSH.
At each step wait for the title, completed navigation, export and visible
result. Navigation can itself briefly clear the page; require the final
renderer rejection for a negative, not just the first unsupported wire update.

1. Open `http://127.0.0.1:38831/`. Expect **Quarterly sales**, no partial
   warning and a sweep clipped to the right 160 × 160 of the orange panel.
   Red runs clockwise from 12 o'clock through 40% of the turn, then blue. The Sales label paints above it. The buttons and totals
   remain visible. The baseline before this change rejected `DrawRectOp`.
2. **Refresh** turns blue and reads Updated. Ctrl+Shift+R must yield the
   same page at base zero. **Use solid** replaces both sectors with green. Navigate afresh and **Remove**: only orange and the label
   remain in the panel. Neither transition should require a new baseline.
3. From the working chart visit `/?transparent`, `/?blend`, `/?opacity`,
   `/?backdrop` and `/?budget` separately, returning to `/` between them.
   Each must show Unsupported rendering without stale chart or buttons.
   These use a transparent stop, multiply, compositor opacity, backdrop blur
   and 40 alternating stops respectively. Return to `/` and verify recovery.
4. Run [M3](../m3/README.md) `unsupported` → `restore` and
   [embedded frame](../embedded-frame/README.md) **Block left** → **Restore
   left**. The latter must still report `partial frame: unsupported`, not a
   sweep inside a child. Stop the disposable server and fixture after use.
