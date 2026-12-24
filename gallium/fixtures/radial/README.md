# Radial paint smoke check

Serve this directory on the browser host with `python3 -u -m http.server
38794 --bind 127.0.0.1`. Open `http://127.0.0.1:38794/` in a sandboxed
Gallium session at 100% zoom, with a viewport at least 368×560. Wait for
**Gallium radial gradients**, a supported wire update and matching presentation.
Check the client screenshot in viewport coordinates (not window coordinates):

* At y=104, x=133 is red and x=134 is blue. The stop at 50% is sharp.
* The ellipse is red at (184,280). At (244,280) and (184,310), expect
  approximately (255,128,128), not purple. At (304,280) and (184,340),
  expect white. The transparent blue stop tests premultiplied interpolation.
* At y=456, x=104,134,154 must be lime, blue, lime respectively.

A baseline should contain three `radial` commands, no image assets. The
ellipse uses radius 120 and local matrix `[1,0,0,0.5,24,240]`. Stop the
loopback server after testing. Use the [M3](../m3/README.md) `unsupported`
and [partial child](../embedded-frame/README.md) **Block left** cases to
check that translucent and embedded conic backgrounds still fail visibly
and recover on restore. For isolated opaque draws see [sweep](../sweep/README.md).
