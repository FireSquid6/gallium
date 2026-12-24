# Delayed ordinary image

On a disposable Gallium server host run `python3 gallium/fixtures/delayed-image/server.py`.
The server listens on loopback only. Restart it between runs to reset all gates.
Use a matching client over strict SSH in an isolated desktop, at 100% zoom.

1. Open `http://127.0.0.1:38794/first`. Wait for `holding /first.png` in
   the fixture log and `gallium present` for the page. No image headers or
   bytes have been returned. Expect a button, a gray 200×200 box with a
   blue square on top and **Reserved space** below. Click the button and
   require **Clicked** on yellow before releasing the image.
2. On the server host run `curl -fsS -X POST http://127.0.0.1:38794/first`.
   The two halves become red and green; the square stays blue, the label
   stays put and the button stays yellow. At page coordinates (20,90),
   (170,90), (100,160) expect #ff0000, #00ff00, #0000ff. The placeholder
   and completed asset share a paint commit; completion replays that commit.
3. Open `/stale` on the same origin and wait for the second held request
   and gray box. Navigate to `/reset` and require **New document**. POST
   `/stale` as above. No image may appear in the new document.
4. While `/first` remains released, run
   `python3 -B gallium/server/image_test.py HOST BUILD_ID` on the client.
   This opens a separate disposable session, withholds the first image
   credit, demands a click-driven yellow paint and a fresh reset, then
   verifies the restarted transfer's digest and every RGBA byte.

## Two-image capacity gate

Repeat steps 1–2 with `/heavy`, waiting for **both** `holding /heavy.png` and
`holding /second.png`. Expect a second gray box at page (220,64). POST `/heavy`
once to release both. Require magenta and cyan at (240,90) and (382,90) in
addition to the first image, overlay and yellow click result. Navigate to
`/reset`. Run `python3 -B gallium/server/image_test.py HOST BUILD_ID heavy`.
The credit probe checks the click before returning the first credit, resets
mid-transfer and compares both complete content IDs and every encoded byte.

Each distinct PNG costs 1 MiB decoded, the per-image cap. The two together
fill the 2 MiB deferred draw allowance. Repeats and crops still cost the full
source on every draw. Inline assets have their own unchanged 1 MiB budget.
Only static bodies can extend internal JSON (4 MiB hard cap); paint stays
within the original 2 MiB wire envelope. Large mixed captures can still fail.

### Verified pair

`capacity.Pb72derCc` on `f18ec0def41eba4203e9ae6a7ed20d932db2d449` plus
this overlay, Chromium workspace `403c7a6d1e95965897f43af8fd83f51db11316a7`.
Evidence `/data/gallium/capacity.Pb72derC/`: `c.build` (GN check, 17 protocol,
49 client, 11 server, 5 bridge), `c.pair`, `c.sha`, `c.ldd`, `c.sandbox`
(renderer 2168374), `c.credit`, `c.first`, `c.lifecycle`, `c.pixels` and
`c.apps.log`. Strict SSH to minibox-one, isolated Wayland client. `held`,
`clicked`, `release`, `loaded` PNGs show commits 8 → 9 → 10, two completions
on 10. `released.journal`: 2,811,120 internal bytes, 3,174-byte paint delta.
`reset`, `before`, `after` PNGs are identical across navigation and canceled
stale response. `overdone.png` shows three 400² draws, the fourth placeholder
and warning; `restore.png` matches `late.png`. `glyph.png` shows three color
glyphs alongside the 512² green image. See `teardown.journal` and `c.cleanup`.
