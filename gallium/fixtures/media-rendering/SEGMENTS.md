# Segmented WebM — playback probe, export still blocked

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
Chromium should show a moving white marker on blue then red, and play noise
only through the isolated sink. Gallium must currently show gray and silence
while the page clock advances.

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

## What still prevents export

Native Chromium input, decode and draw attestations are trusted against
hostile JS, **not** a compromised renderer. The browser still owns permission.
Keep `MediaExport.DirectClearOnly`. Native HLS is not a WebM shortcut:
`media/filters/BUILD.gn` gates even `ManifestDemuxer` on `enable_hls_demuxer`;
`AddRole` uses `RelaxedParserSupportedType` (MP2T, MP4, AAC). Direct FFmpeg
AVIO over one seekable byte stream does not select timeline units.

A pristine, closed, fully approved batch can avoid assigning each retimed
sample to exactly one Cluster: every possible dependency must belong to the
same approved set. **Fresh player alone does not establish this.** Two
independent contracts remain:

1. **Live permission.** The ingress observations above cannot authorize
   output. Recheck poison and revoke on cancellation, trim, seek or
   replacement. Atomically pin **all** distinct
   receipts to one live document/player/layer before any frame or PCM grant;
   `Tab::CurrentVideo` currently checks only one. Bound receipts, staging,
   unit sizes/count, parser work and lifetime even on failed attempts.
2. **Current presentation only.** Even a fresh player can prerender a frame
   from the new batch before its initial seek. `OnPipelineSeeked` does not
   clear `VideoFrameCompositor::current_frame_`; `UpdateVideoExport` samples
   it. Require a verified first target-covering frame from the post-flush
   decode generation, not a new callback for a held frame. Never rearm an
   in-place seek. `WebAudioSourceProviderImpl` calls `Render` before locking
   in `CopyExport`: capture an epoch before render, discard if changed after,
   and prove the upstream decoder/algorithm queue crossed the start barrier.
   Test with a held render, delayed frame, muted seek, unknown clock, failed
   later unit and replacement under withheld credit. Fence pending browser
   sends and stale snapshots through reset, recheck full visibility, current
   role/scope, protection and playback on delivery, and repeat observer and
   takeover tests. A tee epoch alone cannot identify stale queued samples.

None of these authorizations follows from matching the fixture hash, URL,
length, `updateend`, EOS, page clock, or an isolated successful decode.
