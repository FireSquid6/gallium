# Delayed ordinary image

On a disposable Gallium server host run `python3 gallium/fixtures/delayed-image/server.py`.
The server listens on loopback only. Restart it between runs to reset both gates.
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

The PNG occupies the full 1 MiB decoded replay budget. Cropping does not
reduce that charge. The existing 1024-pixel per-axis cap and internal 2 MiB
snapshot bound remain; the transfer path does not make oversized images eligible.
