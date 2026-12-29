# Clear VP8 + Opus playback

Use a private disposable fixture directory. The visual input is the existing
[silent motion clip](README.md); the only audio input is Chromium's first-party
`chrome/test/data/media/pink_noise_140ms.wav` (also used by `audio_autoplay.html`,
[Chromium BSD license](../../../LICENSE), SHA-256
`ce205902276543d2e55a1ed4609c54e06101af7f8fa79dd6266442998cd0435d`).
This repeats and transcodes existing nonmusical noise, not synthesized audio.
From the checkout root:

```sh
umask 077
fixture=$(mktemp -d)
cp gallium/fixtures/media-rendering/{clear.html,serve-video.ts,video.html,motion.webm} "$fixture/"
ffmpeg -nostdin -i "$fixture/motion.webm" -stream_loop -1 \
  -i chrome/test/data/media/pink_noise_140ms.wav -map 0:v -map 1:a \
  -c:v copy -c:a libopus -ar 48000 -t 4 -shortest "$fixture/clear.webm"
ffprobe -hide_banner "$fixture/clear.webm"
```

Serve on the disposable server host with `bun serve-video.ts` in that directory.
Open `http://127.0.0.1:38787/clear.html`. For HTTPS, set `TEST_TLS=1` with
`server.key` and `server.pem` issued by a disposable CA for `clear.gallium.test`
and `localhost`. Trust the CA only in the test server's private HOME NSS DB.
Resolve `clear.gallium.test` to the fixture listener just in that browser
(`--host-resolver-rules=MAP clear.gallium.test 127.0.0.1`). Do not disable TLS,
sandboxing, site isolation or SSH host-key checks. Confirm HTTP 206 range replies.

Use an isolated `adm` client with its own PulseAudio server started without
hardware modules (`-n`, native Unix socket and one `module-null-sink` named
`clear`). Set `PULSE_SERVER`, `PULSE_COOKIE` and `PULSE_SINK=clear` explicitly.
Verify `clear.monitor` is the only source before sampling it. Do not record
system or session audio. For each state inspect the actual page and monitor;
a title change alone is not evidence that the next frame has arrived.

* Load paused: blue with a white square, silent. Play: the square moves and
  wraps through red and blue, with nonzero sink samples. Pause must freeze
  motion and drain sound. Seek paused to 3 s: red, silent. Resume, mute,
  unmute, then stop: empty element, no retained frame or sound.
* Reload, play, switch to Cross or Redirect. Expect the gray player placeholder
  and silence even if the browser reports playing. Check `video.html` as well:
  its overlapping label must now suppress the video even on the original origin.
* Check Ctrl+Shift+R (new base, no old queue), takeover from a second attachment,
  new tab and disconnect. Observers may still see their selected page, never
  hear it. Run `python3 -B gallium/server/media_test.py HOST BUILD_ID CLEAR_URL`
  for reset under withheld PCM credit, observer/takeover and destruction.

## Recorded evidence

`5c9e377e18cb21fc70b1dd53df19237254c67bdc` plus this change, matched build
`clear.Irvcreuxj`, desktop → minibox-one over strict SSH, isolated HTTPS origin
`https://clear.gallium.test:38787`. `ffprobe`: 320×180 VP8 I420, 8 fps, mono
Opus 48 kHz, 4.01 s. Renderer `Seccomp: 2`, `NoNewPrivs: 1`, zero CapEff.
`/data/gallium/clear.Irvcreux/` contains the following evidence, not a release:

* `j.sha`, `j.args.gn`, `j.pair`, `j.runtime`, `j.ldd`, `j.log`: checksum sync,
  GN gen/build/check, 17 protocol, 51 client, 12 server, 5 bridge tests passed.
  Client SHA-256 `44e5218ca64d082d312c8990c090310de8d002876f54ca516a4228e93d05dc78`;
  server `414fe05bae63426b0616f9b1615ff2d34f477d5a6e83de2c33bb541ab83f6ab3`.
* `j.grid.png`, `j.denial.png`, `j.lifecycle.png`, `j.silent*.png`, `j.sink`,
  `audio.jsonl`: visible motion, pause at 3.72 s, separate blue-to-red 3 s
  seek, empty stop and cleared offline page. Private monitor, signed 16-bit,
  48 kHz stereo, one second per observation. `gallium_client` sink: steady
  95,976/96,000 nonzero, peak 5165, RMS 1410.4, 100/100 active 10 ms blocks.
  Pause, paused seek, mute, stop, cross-origin, redirect, silent VP8,
  takeover, new tab and disconnect each measured zero. Reclaim: 92,834
  nonzero. Reset commit 358 base 0, continuing playback 95,982 nonzero.
* `j.media`, `j.input`, `j.images`: withheld-credit takeover and teardown,
  nested frame input including stale ownership, heavy delayed-image reset,
  click bypass and exact 2,097,152 bytes. `cleanup`: disposable services,
  profile, TLS keys and isolated desktop removed.

## Limits

This is the normal URL media pipeline, **not** a general audio relay. Only
same-origin unredirected non-streaming HTTPS or loopback HTTP, clear libvpx
VP8, bounded owned I420, and optional main-frame clear Opus mono/stereo 48 kHz
at 1×. No standalone audio, subframe audio, mixed players, MSE, EME, DRM,
tainted/CORS sources, WebAudio routing, GPU readback or page raster fallback.
One authorized player per renderer; missing content fails silent. Server
monotonic packet ticks pace freshness, not sample-accurate A/V sync. Decoded
frames follow Chromium's media clock. This is not gapless: startup, loop seeks
and backpressure can discard PCM. `j.apps.log` includes 149 ms peak buffering,
startup drops, and a loop with 186,880 frames delivered / 7,040 underrun frames.
A device may still drain its own queue. Fast per-video zlib reduced this flat
fixture's moving updates from ~307,525 to ~2,140 bytes; high-entropy clips can
still require full RGBA bandwidth. Not measured on public sites or speakers.
