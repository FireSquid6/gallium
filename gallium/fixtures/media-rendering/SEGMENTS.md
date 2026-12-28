# Segmented WebM — sealed clear batches

`segments.html` uses Chromium MSE, **not** a direct URL or a Range seek. It
plays a finite two-Cluster batch, then the Seek button selects another pair
by timestamp. It refuses a target already in the first buffered range. The
old element is paused, unloaded and replaced; a new `MediaSource` receives
its own init and media units and seeks to 3.3 s. Only `endOfStream()` batches
are used. This is not an adaptive player. All three original responses per
batch are anonymous CORS GETs, not a second export fetch. Page status shows
`requestVideoFrameCallback` times, not authority to export.

## Reproduce

Use the isolated HTTPS, private trust and null sink in [CLEAR.md](CLEAR.md).
Copy `segments.html` and `serve-video.ts` alongside the **existing** authorized
nonmusical `clear.webm` in the disposable fixture directory. The unit route
requires SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf`;
this pins the test mux layout, not product permission. Start the fixture with
`TEST_TLS=1 bun serve-video.ts` from its private certificate directory. Open
`https://clear.gallium.test:38787/segments.html`. Wait for Ready, Play across
1 s, Seek 3.3 s, Play, Stop. Expect `localhost:38787/segments/{init,0,1}`
then `{init,2,3}`; no `/clear.webm`, 206, or progressive fallback. Stock
Chromium and an authorized Gallium controller should show a moving white
marker on blue then red, and play noise only through the isolated sink.
Play toggles Pause. Mute carries across replacement. Observer and rejected
media must remain gray and silent even when the page clock advances.
Run `python3 -B gallium/server/segments_test.py HOST BUILD_ID URL` against
the disposable server for observer, credit, takeover, reset and Stop checks.

The 34,187-byte file has init `[0,686)`, Cluster boundaries 686, 9554,
17774, 25834, 34110, and trailing Cues excluded from MSE. FFmpeg decodes
the original Clusters but MSE rejected the first: an audio block at 381 ms
precedes video at 375 ms. `WebMClusterParser::OnBlock` rejects decreasing
block times. The fixture stable-sorts intact SimpleBlocks by signed relative
time within each pinned Cluster. No changes to timestamps, elementary packets,
initialization, or final Opus BlockGroup with DiscardPadding.

## Evidence at dc04abbce8 plus fixture only

Private desktop evidence: `/data/gallium/segments.3i6PN9bz/`. `src.sha`,
`bin.sha`, `client.verify`, `argsb`, `evidence.sha` identify the inputs and
results. Reused the verified [direct build](DIRECT-CORS.md); no C++/GN changes
or rebuild. This is prerequisite and denial evidence, not an export pass.

* `compare.py`, `compare.log`, `*.unit`: isolated FFmpeg, identical multiset
  of encoded blocks per Cluster. Fresh init + each Cluster decoded exactly
  the corresponding eight sequential VP8 frames (691,200 bytes I420). All
  units together decoded identical 48 kHz mono PCM. **80 ms is not a
  bit-exact reset guarantee**: decoding from Cluster 2 through 3 differed
  from sequential PCM for up to 442 ms, but agreed at 3.3 s and thereafter.
  Chromium seeks back by the configured Opus preroll within the range
  (`SourceBufferStream::Seek`), not necessarily to the beginning of Cluster
  2. The monitor proves audible output, not sample equality after that seek.
* Stock Chromium 159.0.8154.112, desktop `adm` `s-t8A93G`, private bwrap,
  disposable NSS and Pulse `clear.monitor`: `stockgrid.png` shows 0.125 →
  1.125 s and replacement 3.250 s. `silent`, `play.sink`, `seek.sink`,
  `stopped`: 96,000 signed stereo values per observation, peaks 0, 4892,
  5119, 0. `fixture.log` includes the initial failed unsorted experiment
  and local unit inspection (null Origin), then the two-origin requests.
* Matched Gallium client on minibox-one `adm` `s-CGLdTi`, strict SSH to
  private desktop bwrap server/runtime, isolated Pulse monitor. `ggrid.png`,
  `clocks.png`, `redclock.png`: 0.250 → 1.000 and 3.375 → 3.875, gray, then
  Stop. `server.log`: all 146 export records had `images=0`. `denial.sink`:
  five observations of 96,000 values each, all zero. `pair.log`, `cleanup`:
  server stopped, both workspaces destroyed, private profiles, TLS keys,
  runtime and remote staging removed. No protected playback or real device.

## Native ingress evidence (still no export)

At `5135af762c` plus the scoped changes listed in
`/data/gallium/append.FG0n9Mp1/sourcee`, build `5135af762c-append.FG0n9Mp1-e`
(`argse`, `bin.sha`, `client.verify`), the existing factory observes only
eligible anonymous HTTPS CORS Fetch requests with no-store and redirect
error. It forwards the untouched pipe, recording successful, exact 200 WebM
completion before forwarding `OnComplete`. The main-thread weak table in
`core/fetch/segment_body.cc` follows the original stream, reader and fixed
buffer, never a JS token. Stream exposure spends the handle; clone replaces
both streams. The digest precedes JS resolution. Append consumes the handle
and hashes a private snapshot, which alone is used on a match. A miss still
feeds ordinary page data but poisons `ChunkDemuxer` ingress before parsing.
The table and per-document browser ledger each allow 64 entries; handles
and terminal receipts expire after one minute, each input is at most 4 MiB,
and there are at most three observations per demuxer. The browser joins
process, frame, active document, attachment nonce, ordinal, request ID and
length. This is historical evidence, not a live grant or parser seal.

* `mse.log`, `grid.png`, `grid2.png`, `denial.sink`: strict SSH, minibox-one
  adm `s-4RGXgo`, six distinct matched appends, gray and silent, including
  fresh attachment on seek. No export gate or client protocol change.
* `negative.py`, `negative.html`, `negative.log`: ten replacement batches
  with the same remux. Clone, stream exposure, synthetic response, copy,
  view, transfer, a changed muxer-name byte and replay suppressed **all**
  three observations each. Both untouched controls matched all three.
* `directgrid.png`, `direct.sink`: `clear.html?direct=ok` still moved blue
  to red and the isolated null sink peaked at 5185. `tests`: 64/64 server
  tests passed. `cleanup`, `pair.log`: disposable resources removed.

## Native presentation proof (still no export)

`ChunkDemuxer::GetSealedPresentation()` returns an optional **snapshot**:
attachment nonce (join the three original observations), half-open common
coverage and required Opus preroll. It is neither a browser grant nor a
post-seek decode epoch. Re-query the live demuxer; never cache a positive
result across operations. Only the first same-window attachment with one
segments-mode `video/webm` SourceBuffer can qualify. The parser must finish
init and exactly two finite Clusters in three separately proven appends,
within one minute of init, with successful EOS. A mismatch only disqualifies
the proof. It does not replace or reject the normal MSE operation.

* `media/filters/segment_seal.cc` limits proof work to one parser quantum
  (128 KiB) per unit and 256 blocks per Cluster. It checks a deliberately
  narrow WebM v4 mux layout with Chromium element headers, not a second
  demuxer. The finite outer Segment may extend past the selected units.
  SeekHead, Void and Tags are inert. No lacing, transforms, encryption,
  additions or extra tracks. Only the final audio block may have padding;
  it must fit one packet and agree with the rounded block duration.
* Native configuration, start/buffer/end events, full queue consumption and
  the retained single range of each track must all agree. The proof holds
  bounded original buffer references and independent timing/key/padding
  snapshots until EOS or failure. Comparing them **after** frame processing
  catches drops, splices and retiming even when buffered ranges look right.
  Reopen, alternate append paths, mutation, potential GC and teardown spend
  eligibility permanently. There is no retry on the same attachment.
* Shown VP8 at fixed dimensions up to 1920×1080, constant integral-ms frame
  duration, `Vp8Parser` key at each Cluster start, no other keys. Mono Opus
  at 48 kHz, one 20 ms frame per packet, matching OpusHead and sample-exact
  pre-skip below one packet, 80 ms preroll. The 1 ms mux grid allows at most
  one tick of track start skew and a single 0→21 ms origin rounding step;
  otherwise adjacent timestamps must be exact. Audio coverage counts samples
  after delay and padding, not the MSE duration. End skew is at most one
  packet. The remux gives `[0, 1.9935)` and `[2.001, 4)` seconds. For a seek
  require the full 80 ms lookback inside coverage, plus a separately proven
  decode generation. Packet/header validation does not certify entropy decode
  success, exact reset PCM or the frame actually displayed.

### Presentation evidence

`75db1dc510052c0a2d6db759ba8c3a4516a52f9b` plus the files in
`/data/gallium/seal.JCXbZVpM/sourcef`, build `75db1dc510-seal.JCXbZVpM-f`.
`argsf`, `bin.sha`, `verifyf`, `client.verify` pin the scoped build and client.

* `gncheck`, `testf`: five focused GN checks and 82 server tests passed.
  Run `out/Gallium/gallium_server_unittests --single-process-tests
  --segment-units=/data/gallium/segments.3i6PN9bz` to include the opt-in
  real-parser tests. The directory supplies `init.unit` and `0.unit` through
  `3.unit` from the authorized remux. No fixture hashes feed the proof.
  Also passed: 94 client, 23 protocol, 2 extension and 5 bridge tests.
* `mse.log`, `play-grid.png`, `seekplay-grid.png`, `denial.sink`: strict SSH
  from minibox-one adm `s-JEehqH` to the private desktop server. All six
  appends matched. The two different attachments sealed at EOS with the
  coverage above. Gray at 0.000→0.375 and 3.375→3.500 seconds, 71/71 export
  records with zero images, five silent 96,000-value null sink observations.
* `negative.py`, `negative.log`, `negative-sm.png`: eight fresh batches, all
  24 appends matched. Mode, append window, offset, duration, abort and trim
  each prevented sealing. A pristine EOS sealed once; reopen and a second
  EOS did not rearm it. The final untouched control sealed. `cleanup` and
  `pair.log` record removal of the disposable test resources.

## Live presentation and output

Native Chromium input, decode and draw attestations are trusted against
hostile JS, **not** a compromised renderer. Browser permission is separate.
`MediaExport.DirectClearOnly` still rejects MSE through the direct URL path.
The segmented path is limited to the closed set above; no HLS, adaptation,
progressive fallback, second fetch, new decoder, or per-Cluster output tags.

* Only the first player on a fresh element and first same-window attachment
  qualify. A zero-origin seal requires a paused native start at zero. A
  nonzero seal requires one paused initial seek after sealing with a full
  preroll inside the range. The fixture proves the old range excludes 3.3 s;
  the replacement gets no authority from that old element. Play before a
  proven start, subsequent seeks, source changes, suspension, fallback and
  mutation spend eligibility. Denial changes export, not page playback.
* `media/filters/segment_decode.cc` follows the real local DecoderStream and
  renderer. After a seek, both decoders must reset, both renderer queues must
  flush, and both must start at the chosen target. The Opus input must actually
  precede it by at least 80 ms. AudioRendererImpl resets its converter and
  algorithm and trims PCM at the start. VP8 reset alone does not clear the
  codec context: the first decoder input must be the **same retained buffer**
  as the applicable parser-verified key. At most 512 consecutive decoded
  frame IDs are recorded per start, not pixels. The first selected compositor
  ID must belong to that start and its sealed half-open frame interval must
  cover the target. A held frame, equal timestamp or late callback cannot
  establish this. The live seal, selected frame and native clock are rechecked
  at publication and PCM drain. Decoder or frame protection still vetoes both.
* `PageExport.SegmentOutput` joins process, frame and stamped document to
  the active tab. `SegmentReceipts::Bind` checks all three ordered original
  receipts before pinning them together to one player and surface layer.
  An approval reply is required before publishing the first image; PCM can
  never establish the pin. `ParseCapture` requires fully visible 1:1 output,
  no child slots and no possible later occlusion. Rendering and audio require
  the current controller; the worker rechecks the live publication and
  revocable pin. A duplicate or the earliest receipt expiry retires it.
* Mutation posts revocation independently of paint. Reset, displacement and
  retirement invalidate queued output without replenishing withheld credit.
  The tee checks its gain generation on both sides of Render and timestamps
  PCM at the oldest render start, not drain. Pause and mute disable the tap;
  the client stops on layer change, reset and ownership loss. Already sent
  data cannot be recalled. These are not bit-exact Opus reset guarantees.

A fixture hash, URL, byte count, `updateend`, EOS, JS clock or isolated
successful decode is never enough.

## Matched output evidence

`/data/gallium/present.YYBiclZl`, uncommitted changes on `67a5e9aa12`,
build `67a5e9aa12-present.YYBiclZl-h`. `native.sha` matches the checkout
and build workspace. `fixture-final.sha` records the separately synced HTML
and Python probe. `artifactsh` SHA-256:

* server `6b03a5bdc41da9b1c85bbf214466014d8bdcfca3fe82acd1840a8286af3fa8fa`
* client `51127191eda64310a5eda4b16af665022a493360b265fda74702b4ae6da09960`

`gncheckh`: eight dependency checks. `verify-h-tests`: server 87 (including
real units), client 94, protocol 23, extension 2, focused Blink 30, bridge 5.
Strict SSH from minibox-one to the desktop private bwrap server, disposable
trust/profile, Wayland adm `s-oadh4W`, only `clear.monitor` on a null sink:

* `motion-h.png`, `mse-h.log`: moving blue, player/layer 1/15 at zero,
  retirement, moving red on 2/17 at 3.3 s (first frame 3.250), then Stop.
  `controls-h.sink`: peaks 4724 and 5330. `controls-h.png`: identical paused
  and held screenshots, resume peak 5269. Idle, paused, replacement-ready,
  muted before and across replacement, and stopped windows all zero.
* `segments-h.log` and concurrent `input-h.log`: observer redaction, withheld
  credits, replacement, reset, takeover, Stop/destruction and embedded input.
  `direct-h.log`: direct anonymous CORS regression passed.
* `negative-h.log`: incomplete batch, copied final unit, cover, in-place
  seek, reopen and reused element denied through reset. `negative-grid.png`
  and `negative.sink`: in-place seek retired blue to gray, page reached
  ended, no sink signal. `cleanup` records teardown. No physical output or
  claim of sample-identical audio.
