# M2: one remote commit, drawn locally

Historical `gallium/2` recipe, **not a pass report**. For current builds and isolated staging on `deisslaptop` use [GALLIUM_BUILD.md](GALLIUM_BUILD.md). This check assumes matching sandboxed M2 binaries staged as in [M1](GALLIUM_M1_SMOKE.md), a disposable stopped unit/profile on an unused test server and Bash on the client. Do not stop a live user's service. Keep the M1 `host`, `remote`, `out`, `picker`, `snap` and `finish_picker` definitions; don't run the M1 gate. Require no SSH port forwards (including configured forwards). Record build ID, revision, args, commands and results.

## Serve before starting Gallium

From the checkout root, stage only these four files. The font is the unmodified Google Fonts Tinos Bold 1.230 static outline face from [Chromium's test data](third_party/blink/web_tests/third_party/Tinos/README.chromium) at `403c7a6d1e95965897f43af8fd83f51db11316a7`, Apache-2.0; include its LICENSE.txt. Do not install it. `signal.png` is an original opaque RGB flag, not a page capture.

```bash
umask 077
evidence=$(mktemp -d "$HOME/m2.XXXXXXXX") || exit 1
pair=${evidence##*/}
font=third_party/blink/web_tests/third_party/Tinos
files=(gallium/fixtures/m2/{index.html,signal.png} "$font"/{tinos-bold.ttf,LICENSE.txt})
sha256sum "${files[@]}" >"$evidence/assets" || exit 1
fc-scan --format '%{family} %{style} outline=%{outline} variable=%{variable}\n' "$font/tinos-bold.ttf"
fc-list : family >"$evidence/fonts" || exit 1
grep -i Tinos "$evidence/fonts"  # require no matches (exit 1)
remote "mkdir -m 700 ~/gallium/$pair" || exit 1
scp -o ClearAllForwardings=yes -o StrictHostKeyChecking=yes -o ControlPath=none \
  "${files[@]}" "$host:gallium/$pair/" || exit 1
remote "cd ~/gallium/$pair && sha256sum index.html signal.png tinos-bold.ttf LICENSE.txt" >"$evidence/staged" || exit 1
diff <(cut -d' ' -f1 "$evidence/assets") <(cut -d' ' -f1 "$evidence/staged") || exit 1
echo "$pair"
```

Expect `Tinos Bold outline=True variable=False`. In a separate interactive SSH terminal on the server, `cd ~/gallium/<printed-pair>` and run `python3 -u -m http.server 38762 --bind 127.0.0.1 2>&1 | tee ../<printed-pair>.http.log` (substitute the printed basename). Wait for the bind announcement. Leave it running. On the client:

```bash
url=http://127.0.0.1:38762/
probe() {
  remote "curl -q --noproxy '*' -fsS '$url'" >"$evidence/$1.remote.html" || return 1
  cmp gallium/fixtures/m2/index.html "$evidence/$1.remote.html" || return 1
  local rc=0
  curl -q --noproxy '*' -sS -o /dev/null "$url" 2>"$evidence/$1.local.err" || rc=$?
  test "$rc" = 7
}
probe before || exit 1
```

Require a desktop connection refusal, not an HTTP error, timeout or proxy response. The same literal URL must succeed on the server. No URL substitution, tunnels or client-side fixture server.

## Inspect the real work window

1. Enable `--enable-logging=stderr` on the disposable server invocation, preserving the other unit arguments. Start `gallium.service` explicitly as in M1 (the M2 tab opens at startup). Record its `InvocationID`. Check the HTTP log for successful `/`, `/signal.png` and `/tinos-bold.ttf` requests from loopback. A successful GET isn't proof of decode or presentation.
2. Run `picker work` on the client. Inspect `initial.png`; use the M1 `adm` interactions to connect to `$host`, create `$pair` and select it. Check Tinos is absent in the private workspace too: `adm exec "$id" sh -c 'fc-list : family > "$1" && echo complete >> "$1"' sh "$shots/fonts"`; require the completion marker and no Tinos. While connected, `probe attached || exit 1` and inspect both local error logs.
3. Wait for `gallium present commit=N` in `apps.log` for a commit containing both glyphs and image, not just a window, blank initial commit or fixed delay. Run `snap work`. **Open and inspect** `$shots/work.png` at native scale. Verify the actual work window, minimal tab strip and unchanged `http://127.0.0.1:38762/` (cross-check the navigation record). `Gallium M2 ready` is set only after the font loads and the image decodes; `Gallium M2 failed` or a blank page is a failure.

Expected 960×540 page, coordinates relative to the page, excluding browser UI:

- Navy background. At (80,60), a 96×96 flag with a red wedge pointing right over white and blue halves. To its right, white bold serif **Gallium M2** on one line, no missing glyphs.
- Teal 520×200 rectangle at (80,204). Amber translated by (360,96) starts at (440,300), **in front** over the lower-right 160×104 of teal. Its 520×200 source loses 80 px on the right and 24 px below to the 800×272 overflow clip. Visible amber is 440×176, ending at x=880 and y=476 (exclusive); navy continues to the page edges.

## Follow one commit

Save the server journal filtered by the recorded invocation (`journalctl --user _SYSTEMD_INVOCATION_ID=… -o cat`), HTTP log, client `apps.log`, compositor log and inspected PNG under `$evidence`. Correlate within that run by **the same commit number**, not timestamps:

1. Locate `gallium export commit=N layers=… glyphs=… images=… bytes=…` with separate overlapping layers, nonzero glyphs and the flag. Check capture in the build's commit path after layerization and before raster; inspect transforms, clip and referenced font/image assets. `gallium no-damage commit=N` is not an export.
2. After the `gallium/2` handshake, match `gallium wire snapshot commit=N bytes=…` and the client's decoded message (snapshot tag, big-endian uint32 JSON length, JSON body). Record actual message types, payload sizes and asset references. Inspect encoder and decoder: the flag may carry image data; no page pixels, tiles, frame/video, native handles or fallback. Check the commit path queues asynchronously without waiting for client acknowledgement.
3. Match client `gallium raster commit=N bytes=…` then `gallium present commit=N` (Views paint submission, not proof of display); verify the visible result in the `adm` screenshot and retain both trace lines with it. A socket write, decode, queued repaint or raster alone is insufficient. If a later commit supplants N, correlate the one actually shown.
4. Check the build's renderer guards for `CreateTile`, `CreateRasterTask`, `CalculateRenderPasses` and `GenerateCompositorFrame` apply to the exported page. Verify the renderer remains healthy, no guard fires and no other page raster/readback path runs. Log silence alone is not proof. Missing evidence at any boundary leaves the gate unverified.

Run `finish_picker` to save workspace logs and destroy only this `adm` session. Stop the disposable Gallium unit explicitly, interrupt the fixture server with Ctrl-C, retain the evidence and remove only this run's staging files and temporary unit overrides.
