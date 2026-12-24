# Filled SVG gradient ovals

Serve this directory on the browser host with `python3 -u -m http.server 38794 --bind 127.0.0.1`.
Open `http://127.0.0.1:38794/` at 100% zoom in a sandboxed Gallium session
with a viewport at least 528×208. Wait for **Gallium gradient ovals** and a
matching supported presentation. Check the client screenshot in viewport
coordinates, excluding the window chrome:

* (44,64) is white, (104,64) is partially red from antialiasing, and
  (104,103) and (104,105) are red and blue across the rotated hard stop.
* The center at (264,104) is approximately (127,255,127) from half-opacity
  green on white. (294,104) and (264,124) both read about (127,191,191).
* The 20.984-wide circle is red at (384,99) and blue at (384,109).
  The following rectangle stays red at (444,104).

A baseline should contain `linearOval`, `radialOval`, `linearOval` in that
order and no image assets. The small circle exercises the 65-degree rotation
and scale observed on Wikipedia; the public page does not always include it.
Stop the loopback server after testing.
