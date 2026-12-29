# Static image crop

Serve the directory, not just the HTML, from a fresh disposable server:

```sh
python3 -m http.server 38783 --bind 127.0.0.1 --directory gallium/fixtures
```

Open `http://127.0.0.1:38783/image-crop/` in a fresh session. The four draws share one original same-origin image GET for `sprite.png` (200 basic, `image/png`, 77 bytes, no encoding or redirect). It is the previous embedded 4×1 PNG unchanged, SHA-256 `f55a150f89428c115943ebadd528bc7327e6351abc7f4fa4cab477db96964324`.

Expect nearest and smooth 240×120 center crops (green and blue, no outer red/yellow), a protected half-opacity row, and a 480×120 whole sprite. A separate fresh navigation with the old HTML from `2259acf605` as `data.html` must show four protected rows and send no image body: the embedded PNG has no network receipt. Do not fall back to the data URL on HTTP failure.
