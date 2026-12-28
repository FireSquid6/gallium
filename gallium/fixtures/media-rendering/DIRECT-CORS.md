# Direct anonymous CORS media: design checkpoint at 7dddcf16fb

**Blocked; same-origin export remains required.** A successful anonymous CORS
network response is readable to its requesting page. It is not opaque media,
and no second fetch is needed to obtain permission. But the browser cannot
establish that the *particular frame and PCM* it receives came from that
response. Permission for readable A cannot authorize output from denied B.
CORS also says nothing about encryption, CDM use or protected surfaces.

## What Chromium checks

* `HTMLMediaElement::CorsMode` reads the attribute at load: absent means
  unspecified, `use-credentials` selects credentials, other present values
  (including empty) select anonymous per HTML. `WebMediaPlayerImpl::DoLoad`
  passes that mode and security origin to `UrlIndex::GetByUrl` for the direct
  `MultiBufferDataSource`. Do not infer author intent from a later DOM value
  or `GetUrlData`, which can upgrade unspecified for a required-CORS request.
* In Blink `platform/media/resource_multi_buffer_data_provider.cc`, `Start`
  creates a right-unbounded Range request from the current byte position,
  including on restart. Defaults (`platform/loader/fetch/resource_request.cc`)
  are no-CORS/include/follow. Anonymous sets **cors/same-origin** (no
  credentials cross-origin); use-credentials sets cors but retains include.
  The associated loader's expose-all-headers and prevent-preflight options
  are not CORS grants. Service workers are skipped only in skip mode.
* For ordinary network requests `services/network/cors/cors_url_loader_factory.cc`
  checks the renderer initiator lock. `CorsURLLoader::OnReceiveResponse`
  checks access when the CORS flag is set, using initiator and credentials,
  before forwarding the typed response and body; `OnReceiveRedirect` also
  checks applicable hops. A revalidating 304 is specially exempted, not new
  proof for a cached body. `FetchResponseType::kCors` from the trusted loader
  matters, not a renderer report of that enum. `has_access_control` in the
  provider is explicitly a metrics heuristic, not even an origin match.
* `WillFollowRedirect` tracks hops and service-worker mode. `DidReceiveResponse`
  distinguishes SW URL lists, synthetic responses and opaque substitutions,
  checks compatibility with old and destination entries and validates HTTP
  206/200/416 before `SetDataOrigin`. Redirects can retarget requests or keep
  the original URL in an unindexed entry. `UrlIndex::TryInsert`, `MergeFrom`
  and `RedirectTo` can reuse or combine blocks. The key includes URL, origin,
  CORS, encoding and SW mode, **not player or load generation**. Cached reads
  need not produce a new network callback. `SetDataOrigin` latches negative
  flags, not a positive direct-network receipt per byte range. Nonopaque SW
  replies are not ruled out by absence of opaque flags.
* `MultiBufferDataSource::OnRedirected` marks a data-source transfer (also
  possible on cache replacement) or failure. `DidRedirect` and final URL
  equality are not a per-block hop history. `WouldTaintOrigin` returns
  `is_cors_cross_origin`; the underlying network helper returns false for
  basic, default and cors alike. None of these renderer checks authenticates
  the bytes to the browser.

## Why the existing services do not close the gap

1. **Request ownership.** `content::DocumentService` can scope a receiver to
   a document. `ContentBrowserClient::WillCreateURLLoaderFactory` can wrap a
   document subresource factory via `URLLoaderFactoryBuilder`. This is not a
   per-player channel: `network::ResourceRequest` has no authenticated
   `MediaPlayerId`, nor does observing network traffic cover Blink cache hits
   or SW substitutions. `RenderFrameHost::CreateNetworkServiceDefaultFactory`
   creates a frame-based factory, not a handle to an existing load. Issuing
   another request through it would neither preserve that load nor prove it.
2. **Decoder input.** `DemuxerManager::CreateFFmpegDemuxer` consumes the
   renderer data source. Even via `MediaInterfaceProxy::CreateDefaultRenderer`,
   `media/mojo/mojom/renderer.mojom` takes demuxer stream remotes, not a
   trusted URL response. `MojoRenderer::Initialize` binds those streams in
   the caller via `MojoDemuxerStreamImpl`. Standalone Mojo audio/video
   decoders likewise accept caller-supplied encoded buffers. Changing process
   placement would not authenticate them. `media/media_options.gni` does not
   default Linux to a remote playback renderer. The sandboxed gallery
   `MediaParser` accepts random reads but provides metadata, not playback;
   its single-keyframe extraction is Android-only.
3. **Output and controls.** `MediaPlayerHostImpl::OnMediaPlayerAdded` pairs
   a frame with a renderer-provided integer and control remote. `MediaPlayer`
   has play, pause, seek and mute requests, but its observer notifications
   are not a decoder clock or proof of input. `gallium/server/export.mojom`
   takes renderer snapshot JSON and sample arrays. `MediaPlayers::Allows`
   pins one layer and requires playing audio for PCM. That and controller
   checks establish lifetime, not content. A token for an allowed fetch
   attached to these same payloads would leave the missing link unchanged.

## Smallest credible replacement, not implemented

This needs three coupled changes, not a new eligibility predicate:

* Bind the **original** player load to a browser-owned document/player/load
  channel before any reads. Preserve normal web fetch policy and reject SW,
  redirects, credentials cross-origin, opaque or unproven cache reuse. For a
  narrow first case require one bounded complete network body (200 or a
  validated 206 covering the whole representation), successful completion
  and no gaps. Otherwise deny; do not retry for export. Supporting sparse
  reads later requires trusted range coverage and representation consistency
  across every seek/retry, not just matching URLs.
* Make that body the sole input of the actual playback pipeline in a scoped
  sandboxed service, not a parallel player. `ServiceProcessHost`,
  `MemoryDataSource`, `FFmpegDemuxer`, `VpxVideoDecoder` and `OpusAudioDecoder`
  are building blocks, not that integration. Require clear configs and
  packets throughout, no CDM/decryptor path, bounded owned I420 and PCM, and
  fail closed on stream/config changes. Do not parse media in the browser.
* Drive that pipeline with the element's controls and return its clock and
  state to the element. Deliver output directly to the browser, with only
  placement from the renderer. Revalidate current player, surface, document,
  controller and epoch; flush on seek, replacement, revocation or teardown.
  Keep observer redaction, mute, timing and bounded queues. A standalone
  loader observer or unused service stub cannot enforce any of this alone.

## Evidence limits

Source inspection only. `/data/gallium/media-authority.fIOvt6FW/probe2.log`
records earlier same-origin authority tests, not CORS playback. Its fixture
matches `/data/gallium/accept.c3Qzzaqv/server/gallium/fixtures/media-rendering/clear.webm`
(SHA-256 `7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf`).
No build or native run for this checkpoint. Before enabling, test authorized
HTTPS playback against wrong/missing CORS, no attribute, credentialed mode,
redirects, SW/cache substitution, failed later ranges, mismatched output and
protected inputs. Repeat [the private sink and lifecycle checks](CLEAR.md)
including paused seek, mute, reset under withheld credit and takeover.
