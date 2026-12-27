# Opaque images and navigation gaps

Original solid-color images only. `127.0.0.1:38796` is the page origin and
`localhost:38796` the cross-origin image host. On a disposable server host run
`python3 gallium/fixtures/opaque-image/server.py`, then from the client
`python3 -B gallium/server/opaque_test.py HOST BUILD_ID`. The server binds
loopback only; the test releases its gate over the same strict SSH route.

- `/direct` requires two gray placeholders (whole and cropped), no image assets
  and no image chunks.
- `/page` permits only the CORS-granted and same-origin images, including a
  click replacement. Opaque images and the CSS background get placeholders;
  the denied CORS request yields no asset. Canvas readback must still raise
  `SecurityError`.
- `/masked` must not export the masked source. `/tainted` turns lime in
  the frame that paints a tainted canvas, which must not emit an asset.
- `/new` commits while a stylesheet blocks its first paint. Every event is
  checked: `waiting`, never `unsupported`, until release gives a full base.
  With the optional KILL command, a renderer crash must still report `unsupported`.
