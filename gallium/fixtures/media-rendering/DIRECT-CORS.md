# Direct anonymous CORS video

One original HTTPS WebM response, at most 4 MiB, clear VP8 with optional
Opus, no second request. This extends [clear playback](CLEAR.md); it does
not change page fetch policy. The threat is hostile page JS, **not a
compromised Chromium renderer**. The browser checks network permission and
ownership. Native Chromium attests which input it actually decoded and which
output it selected. Neither URL equality, a DOM attribute, nor a renderer
report of CORS success alone grants access.

## Join and revocation

* `gallium/server/image_load.cc` observes only matching requests on the
  existing main-document subresource factory. Video and image ledgers are
  separate. For cross-origin video require the factory origin as initiator,
  GET, HTTPS without userinfo or Authorization, `video`, `cors`,
  `same-origin` credentials and `Range: bytes=0-`. Chromium checks the
  initiator lock and enforces CORS in `CorsURLLoader`. Only its typed `kCors`
  response without credentials qualifies. No redirect, revalidation, cache,
  prefetch, SW response, inner bundle, encoded or unknown-length body.
  Require `video/webm`, 200 without Content-Range or 206 with exactly
  `bytes 0-(N-1)/N`, Content-Length N, successful completion and both body
  counts N. The pipe goes to the original loader untouched. The browser
  records completion **before** forwarding it; it never reads the body.
* `WebMediaPlayerImpl::DoLoad` uses the original anonymous mode, not a later
  DOM read or upgraded CORS mode. It watches the actual `UrlData` passed to
  `MultiBufferDataSource`. `ResourceMultiBufferDataProvider` requires an
  empty start at zero, native CORS response without SW or credentials, and
  `DidFinishLoading` at exactly the expected length. A second start, failure,
  redirect, indexed reuse or merge invalidates the watch. A paused first frame
  can precede completion: one notification resamples it, not a retry loop.
  Playback itself keeps Chromium's ordinary cache and range behavior.
* `WebURLResponse::RequestId()` comes from Blink's process-local request
  sequence, **not** a globally unique token. The browser joins it to the
  observed request under the frame token and page ID, committed origin,
  active stamped document, process and current surface. Duplicate IDs poison
  the entry; missing lineage, exhausted ledger (256 video entries per page)
  or absent live player fails closed. The request accompanies the image via
  `SurfaceLayer` and `PageExport.Snapshot`, not the client wire. The browser
  pins receipt → player and player → layer/request. PCM can only use that
  pin, never establish or move it.
* The normal FFmpeg, untainted direct source, clear decoder/config, CPU I420,
  size, transform, protection and CDM vetoes remain. `ParseCapture` checks
  the entire cross-origin image at 1:1, no child slots, using `Visible` in
  replay order. Partial clips, nonintegral placement, unsupported transforms,
  opacity or possible later overlap deny rather than send hidden source
  pixels. `Tab::CurrentVideo`, `Render` and `PublishAudio` check current
  player, document, selected attachment and controller. PCM additionally
  requires playing audio, current claim, freshness and unmuted output.
  Existing reset, stop, audio epoch, credit and observer redaction apply.
  Already transmitted bytes cannot be recalled.

## Reproduction and evidence

Use the [private HTTPS and sink setup](CLEAR.md) with `clear.gallium.test`
for the page and `localhost` for the clip. Set `crossOrigin` before `src`.
Open `https://clear.gallium.test:38787/clear.html?direct=ok` (206) or
`?direct=full` (200). `wrong`, `missing`, `absent`, `credentials`, `redirect`,
`small` and `split` are negative variants. The unparameterized page retains
its same-origin behavior. Never use a real sound device or a music fixture.

Tested on `bdadb7f3b0` plus this change, build
`bdadb7f3b0-direct.PlL6rXUa-b`. Private evidence under
`/data/gallium/direct.PlL6rXUa/` (`sourceb`, `syncb`, `verifyb`, `argsb`,
`bin.sha`, `client.verify`, `after`, `sandbox`, `cleanup`). SHA-256:

```
ed164ed4e645d93960acedf84b81bd1dff9300c91bb7d45cc85d7731e3dec1c2  gallium_client
70e15f739cf926caf930ffe4564b94ccfb1e3b17fd65dd85a75df78614a77609  gallium_server
a86abad76ad5bea5b777c3a1d42897ff8a7dfee54140a3a248d25e0d4fb3c676  gallium_bridge.py
7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf  clear.webm
```

* `buildb`, `focusb`, `*.tests`: GN gen/check Gallium, Blink platform and cc;
  6 focused, 62 server, 94 client, 23 protocol, 2 extension tests. Protection
  vetoes tested as typed model inputs only. No protected playback.
* Minibox-one `adm` `s-FQtjSp`, strict SSH to a private desktop `bwrap`
  runtime and profile, disposable NSS trust only, private `clear.monitor`.
  `fixture.log`, `server.log`: original `bytes=0-`, 34,187 bytes; UI request
  284747. `motiongrid.png`, `controls.png`, `samples`: blue paused, motion,
  identical paused screenshots, paused red 3 s seek without another request,
  mute and Stop silent, Play peak 5154, resume 5155, unmute 5165, warm reset
  5091. Samples are 96,000 signed 16-bit stereo values per observation, not
  latency bounds. `teardown.png`: playing → disconnected, cleared and silent.
* `pressureb`, `full.log`, `old.log`: real peers on 206, 200 and same-origin
  input; observer redaction, takeover, withheld PCM credit, reset, Stop and
  destroy. `input.log`: nested and stale input, competing attachments and
  session lifecycle. `neg.log`, `split.log`: rejected variants above. A split
  response caused a second request at **16384**; Chromium played and sought
  to 3 s but export remained gray and silent (`denial.png`). Any later seek
  or cue requiring another network start is unsupported, not a new grant.
* `cache.py`, `cache.log`, `cachegrid.png`: supplemental private TLS fixture
  on 38789. Cold 200 played, warm cached load (no second clip GET) and
  SW `respondWith(fetch(...))` showed playing but gray and silent. No
  public sites, sparse playback support, MSE or physical speakers tested.
