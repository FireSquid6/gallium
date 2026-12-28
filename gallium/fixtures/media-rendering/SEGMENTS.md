# Segmented playback checkpoint — 00eb55aff2

**Blocked.** No existing route combines player-selected media segments with
independent authorization of the bytes consumed and the frames and PCM returned.
Keep `MediaExport.DirectClearOnly` in `gallium/server/compose_unittest.cc`:
even untainted, unredirected Chunk and Manifest inputs must fail. This is a
source review, not a playback result or a change to the acceptance criterion.

## Which player would actually run?

* **Direct URL.** Blink `platform/media/web_media_player_impl.cc:995` creates
  a `MultiBufferDataSource` for an ordinary HTTP(S) URL. `serve-video.ts`
  can answer 206, but the admitted FFmpeg path sees one seekable byte stream.
  `media/filters/ffmpeg_glue.cc:88–141` uses custom AVIO and allows Matroska,
  not DASH or HLS. Neither fetch restarts, a seek into another WebM Cluster,
  nor a server concatenating files gives this player a segment selection
  policy. Even authenticated ranges would establish only byte coverage.
* **Native playlist.** `media/filters/demuxer_manager.cc:300,454,533` routes
  `.m3u8` or HLS fallback to `ManifestDemuxer` when compiled. Blink skips the
  initial progressive fetch for a recognized playlist; `GetHlsDataSourceProvider`
  supplies a `MultiBufferDataSource::Factory`. `HlsRenditionImpl` actually
  requests media segments and `ManifestDemuxer::AppendAndParseData` feeds
  `ChunkDemuxer`. But `media/media_options.gni:124,187–192` requires proprietary
  codecs and the TS parser; `CheckBitstreamForContainerMagic` in
  `media/filters/hls_manifest_demuxer_engine.cc` has no WebM route. Even a
  supported container would still use renderer-controlled input and output.
  `content/renderer/media/media_factory.cc:469` offers `OverrideDemuxerForUrl`,
  not a trusted player; Gallium/headless supplies no such override. `file:`
  itself fails the HTTP(S) gate. Serving files over HTTPS doesn't fix lineage.
* **MSE.** Blink `modules/mediasource/source_buffer.cc:592,600,1966,2101`
  passes a JS byte span, stages it, then schedules parsing. `WebSourceBufferImpl`
  passes an ID and bytes to `ChunkDemuxer::AppendToParseBuffer`, not a response
  handle. One append can split or combine segments. In
  `media/formats/webm/webm_stream_parser.cc:204–224,314–334`, Cues are skipped,
  Cluster starts a media segment, and buffers can be delivered **before** its
  end callback. Neither `updateend` nor a parser callback proves a complete
  authorized network unit. Even comparing an append to an approved body would
  not bind renderer-returned output to that append.

`WebMediaPlayerImpl::CanExportMedia` and `media/base/clear_media_export.h`
require a direct nonstreaming same-origin URL, unredirected data source and
FFmpeg among other vetoes. `DemuxerManager::IsStreaming()` being false is
not sufficient. `gallium/server/export.mojom` still accepts snapshot JSON and
sample arrays from the renderer. A valid load A and unrelated output B could
carry the same player and layer. Neither a browser fetch receipt nor moving
only a decoder behind Mojo resolves [that split](DIRECT-CORS.md).

## Smallest meaningful next experiment (not implemented)

First test **segment suitability**, without export, using only the existing
[authorized clear.webm](DIRECT-CORS.md#evidence-limits). In a sandbox, check
whether it admits one initialization section and at least two complete,
independently addressable WebM Clusters with distinct times. Require stable
clear VP8/Opus configuration, bounded extents and a real video random-access
start: decode the second from fresh state with initialization but no preceding
video packets, and compare to sequential playback at that timestamp. Account
for Opus preroll separately; video success does not qualify PCM. Reject a
truncated unit, a non-keyframe start and inconsistent timing. If the file
cannot satisfy this, stop. No cluster count or seekability is inferred here.
This would establish fixture suitability only, not segmented playback.

The narrow candidate beyond that test is a finite single-rendition indexed
WebM presentation, **not adaptive bitrate**. It needs the following coupled
path, not a parallel validation player:

1. Bind the original element load to a browser-owned document/player/load
   endpoint before `DoLoad` starts progressive reads. Preserve web fetch
   policy. Accept only the fixed same-origin presentation and bounded indexed
   units; no renderer-specified proxy targets, redirects, SW substitutions,
   unproven cache reuse or second fetch for export. For ranges, require exact
   completed extents, consistent total and strong representation identity.
2. The actual sandboxed player must select units by timeline, fetch through
   that endpoint and consume only its immutable completed bodies. Parse and
   decode there, never in the browser. Reject encrypted configs or packets,
   CDM paths, reconfiguration and protected output. Keep renderer bytes out
   of the decode path. Drive the element from this player's clock, buffering,
   seek and end state; `media/base/renderer.h` describes playback controls,
   but its caller-supplied `MediaResource` is not the trusted input channel.
3. Send bounded owned frames and PCM directly to the browser from that same
   session, using the renderer for placement only. Flush on seek/replacement
   and reject stale epochs, wrong players and renderer-supplied substitutes.
   Retain [controller, observer, mute and backpressure checks](CLEAR.md).

Require a trace of actual segment selection and matching decoded output across
an ordinary boundary and a seek, plus denial on a failed later unit or changed
representation. A 206 log, a parser test or a standalone service cannot pass
that check. No GN, build, media inspection, SSH or runtime work was performed.
