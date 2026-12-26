# Opaque images and navigation gaps

Original solid-color images only. `127.0.0.1:38796` is the page origin and
`localhost:38796` the cross-origin image host. On a disposable server host run
`python3 gallium/fixtures/opaque-image/server.py`, then from the client
`python3 -B gallium/server/opaque_test.py HOST BUILD_ID`. The server binds
loopback only; the test releases its gate over the same strict SSH route.

- `/page` requires assets for directly painted cross-origin `<img>` elements
  (whole, cropped, translucent, CORS-granted and replaced), a placeholder for
  the cross-origin CSS background and none for the CORS-denied image. The page
  must still get `SecurityError` reading a canvas painted from such an image.
- `/masked` shows an `<img>` through a gradient mask. `/tainted` turns lime in
  the frame that paints a tainted canvas, which must not emit an asset.
- `/new` commits while a stylesheet blocks its first paint. Every event is
  checked: `waiting`, never `unsupported`, until release gives a full base.
  With the optional KILL command, a renderer crash must still report `unsupported`.
