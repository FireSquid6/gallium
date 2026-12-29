# Gallium Linux service (M6)

After the [baseline](../../GALLIUM_BUILD.md) passes, include
`//gallium/server:gallium_server` in the reachable GN graph and run
`autoninja -C out/Gallium -j 2 gallium_server` in the build environment. Build the
picker with the same `gallium_build_id`. This executable uses Chromium's
`headless_shell_lib` directly: Content runs its normal sandboxed subprocesses,
and the first selection in a named session opens a 960×540 `about:blank`
tab in the account's shared browser context. Navigate using the address bar
([browsing smoke](../../GALLIUM_M4_SMOKE.md)).
Blocking accept and per-client protocol loops run on separate pool tasks;
up to 32 clients share one in-memory directory. No session survives a stop.
The service requires a normal (not off-the-record) context. Headless maps
`--user-data-dir` to its `Default` profile and Chromium applies normal origin
and persistence rules there. All sessions share this one profile; destroying
a session closes its pages, not its site storage.

A directory generation identifies the selected session even if its name is
later reused. The first attachment initializes a tab; closing the last tab
leaves a live, empty session. New tab selects it only for the requester unless
the session was empty, in which case the other viewers observe it. Close tab
requires control. Any attachment can destroy its session; the final event
replaces pending updates and each attached stream then ends. Detaching never
closes a tab. See the [M5 smoke check](../../GALLIUM_M5_SMOKE.md).

Each connection gets its own attachment object. Chromium UI owns the tab
map, WebContents observers and controller assignments. It validates the
connection, selected tab, controller and claim generation at dispatch.
The first selection of an unclaimed tab controls it; other selections observe.
Switching away cancels held input but retains the claim. Returning renews its
generation. Explicit takeover or detected disconnect cancels held input and
releases the displaced claim or all disconnected claims respectively; no
observer is promoted. Wheel commands begin and end in one dispatch. Only the
controller can resize (1–2048 CSS pixels per axis); each supported render
carries the captured size, with a new baseline on size change.
See the [M6 smoke check](../../GALLIUM_M6_SMOKE.md). A resumed connection
supersedes the old attachment on the UI sequence, releasing all its claims.
It observes the saved view with a new render baseline or receives view zero
and the current list if that tab closed. Only a fresh selection can open the
initial blank page. See the [M7 smoke check](../../GALLIUM_M7_SMOKE.md).

Mouse, wheel, key and clipboard commands include the client's last painted
`presented` commit, never a target or surface ID. Older presentations stop
qualifying when the tab's document, surface or composed slot placement changes.
Because the export path never submits a Viz frame, the browser asks Blink's
`InputTargetClient::FrameSinkIdAt` for stacking, pointer events and local
coordinates at each widget hop. Each answer must match the browser's live
widget, document and viewport and an approved direct slot, clip and inverse
transform. Pending and omitted slots block input. No query result, invalid
geometry or a changed claim cancels input rather than retrying on the parent.
One query chain runs per tab (64 commands including the active one, two-second
fail-closed timeout). Keys and explicit clipboard actions use Chromium focus.
A held press is cancelled rather than dragged across widgets.

A renderer-opened child joins its opener's session (32 tabs
maximum); its own Chromium history, focus and DOM stay on the server.
Copy/cut arms one bounded reply for the requesting controller, cleared on
navigation, release or use; paste writes only the supplied plain text to the
headless clipboard before invoking Chromium's normal paste action. No desktop
clipboard polling or primary selection synchronization.

Only the server renderer installs the `cc` export hook. At pending-tree paint
completion it retains the current layer geometry and immutable display lists.
A worker encodes explicit drawing commands, positioned glyph outlines from
Skia's shaped runs and image-generator assets, not rendered page data.
Active-tree draws also sample the computed properties after scrolling and
animation, unless superseded by a pending tree. The renderer skips tile
updates, tile preparation, render passes and frame submission; the regular
scheduler finishes the BeginFrame via its no-damage path.

For [animated images](../fixtures/animated-image/README.md), capture copies
at most 8192 stable image IDs and their pending- or active-tree frame indices
from Chromium's animation controller. Only the selected complete frame of an
authorized generator is decoded, under the same size and byte limits as a
static image. It uses the existing content-addressed RGBA asset path. There
is no separate animation clock; a fresh attachment gets the current frame.
Missing animation state, incomplete frames and protected animations fail
visibly rather than silently exporting frame zero or stale content.

For [software Canvas2D](../fixtures/media-rendering/CANVAS.md), the owning
HTML canvas supplies an immutable, origin-clean CPU snapshot with its exact
texture layer during resource preparation. The worker converts only directly
accessible raster pixels to an ordinary RGBA image asset. No texture mailbox
is read. A commit retains at most 1 MiB of canvas pixels; conversion shares
the 1 MiB image budget. Canvas-bearing commits are encoded at most 30 times
per second per renderer, with the latest pending draw replacing older work.
Tainted, missing and unrecognized texture contributions fail visibly.

For [clear VP8](../fixtures/media-rendering/CLEAR.md),
the player supplies an immutable image only to its own surface layer. An
independent one-shot frame notification coalesces updates; the main sequence
samples at most once per 1/30 second during playback and requests a commit
without a page repaint. Eligible inputs are unredirected same-origin HTTPS
(or loopback HTTP) and the [single-response anonymous HTTPS CORS case](../fixtures/media-rendering/DIRECT-CORS.md).
Both require non-streaming URLs, explicit clear libvpx decoding and unprotected
owned I420 CPU frames. The coded size is limited to 1024 per axis and 262144
pixels. These images share the canvas budgets above. Each video image can use
one independent fast zlib stream, never a page or cross-frame dictionary.
Missing or revoked bridge images fail visibly, never as child-frame slots or
Viz readback.

The browser matches the stamped current main document, live surface and
process with one `WebContentsObserver` media player. For video, its first
accepted layer is pinned to that player. No subframe media, multiple candidates,
unknown player or pending main navigation qualifies. More than 16 simultaneous media
registrations disables export for that document. Destruction removes the
registration; document replacement and renderer loss clear the table. A
paused player can provide a still frame, but PCM additionally needs a native
playing notification and audio track. Before wire deltas, the browser replaces
an observer's player draw with gray and removes its body unless a separate
ordinary draw references the same raw asset. Loss of control forces a fresh
baseline. The worker rechecks the current publication before writing and the
connection and audio epoch before PCM. Already handed-off bytes cannot be
recalled.

Both direct paths require a browser receipt for the original `video` GET
in this frame and page. Same-origin `<video>` without `crossorigin` uses
Chromium's normal `no-cors`/`include` request and a Basic `video/webm`
response; this is not anonymous. Cross-origin still requires anonymous CORS.
Only a completed network 200 or full 206 of at most 4 MiB qualifies. The
player watches its selected MultiBuffer load from byte zero through EOF;
the native request ID must join the browser receipt. Only a controller render
can bind that receipt to a player and layer. Layered PCM must match the same
request, including on probes. A duplicate ID or lost ledger vetoes pending
worker output and schedules a fresh redacted baseline. The browser checks
the whole draw at native resolution against the viewport,
clip and later paint. The native player attests the single source, decode and
output, **not** page JS. A compromised renderer is outside this model. No
second range, cache reuse, SW substitution, redirect or opaque media qualifies.
MSE `appendBuffer` supplies mutable JS bytes, not a network identity; a blob
URL cannot certify the segments. Chunk, manifest and unknown demuxers stay
denied.

[Standalone audio](../fixtures/media-rendering/audio.html) uses a different
pin: one playing main-frame `<audio>` with **no video track**, on HTTPS,
explicit anonymous CORS to a different HTTPS origin. The browser requires a
fresh `audio` destination and exact `audio/webm` response, one complete GET
(200 or entire 206, up to 4 MiB), under the same direct receipt restrictions.
The native clear decoder, not JS, identifies Opus. An empty probe binds the
request to the player; a controller-only `audioPlayer` baseline authorizes no
pixels. No image demand, video layer, layout box or synthetic surface is needed.
Losing playback, document, player uniqueness or control revokes delivery.
No same-origin, opaque, MSE, Web Audio mix or generic output capture is admitted
by this path. Normal Chromium loading, autoplay, mute and taint remain in force.

Both paths require clear mono/stereo 48 kHz Opus for PCM, normal speed only.
Chromium drives the media clock through a fake
server output device. Before enabling the individual player's pre-mixer tap,
the renderer probes for a controller grant. It expires after 100 ms and is
checked again on every packet. The browser requires a matching live process,
surface, document, selected view, controller claim and player pin (including
its live root layer for video);
observers and detached clients do not receive PCM. The tap honors player gain
and origin taint and does not replace the captureStream callback. It never
reads system output. The renderer retains at most 100 ms per active tap, one
in-flight packet and a stop slot per renderer. The attachment mailbox replaces
PCM, never queues behind an image credit. See [wire limits](../protocol/README.md)
and the fixture for playback, teardown and residual limitations.

## Read-only DevTools policy

An explicit [controller request](../protocol/README.md#read-only-inspection)
starts inspection only for a live, stamped, nonopaque primary HTTP(S)
document. The fixed isolated-world traversal uses the first embedder world;
extensions start one higher. It reads only light-DOM element names, IDs and
classes, with depth/count/field limits before serialization. It never enters
an iframe, evaluates client-provided code or requests a screenshot.

For console messages, Gallium uses content's default null DevTools manager
delegate instead of Headless's trusted-only command handlers. The internal
untrusted page client denies worker, WebUI, local file, unsafe and other frame
attachment. Its sole fixed command is `Runtime.enable`. It accepts only string
arguments of log/info/debug/warning/error calls in the exact main frame's
default execution context after the enable acknowledgement. It drops replay,
objects, locations, stack traces, child and isolated contexts. The session
closes on events over 32 KiB, more than 256 events in a one-second window,
or more than 4 MiB total internal protocol traffic. These are post-delivery
limits; they don't prevent Chromium from constructing an expensive event.
There is no listening port, debugger switch, command tunnel or remote REPL.

On a **disposable** server serve `gallium/fixtures` at `127.0.0.1:38762`
(with `localhost` also reaching that listener). Run
`python3 gallium/server/devtools_test.py HOST BUILD_ID` from the client.
For the native check open `http://127.0.0.1:38762/devtools/`, press F12,
select `section#initial.sample`, click **Mutate and log**, refresh, then
select `section#changed.sample`. Filter for `Yellow` to leave just the
warning. Reload or take control from another client to dismiss the inspector.

## Browser permission policy

The only interactive permission is **Window management** (`getScreenDetails()`),
for the headless virtual display, not screen capture or desktop access. Only a
live, focused primary document on trustworthy HTTP(S), selected by its current
controller, can ask. Chromium's secure-context and Permissions Policy checks
still apply. The browser requires a recent controller gesture and consumes
transient activation. Subframes and workers cannot receive this grant.

The native client replaces its toolbar with the committed origin, permission,
and Dismiss / Deny / Allow. Allow and Deny apply only to this document and
controller. Dismiss or 30 seconds without an answer leaves it undecided. A
navigation, changing tabs, losing control, connection loss, reset, or page
teardown cancels pending requests and clears the decision. No profile or OS
permission is written. This cannot recall details already returned to script.
Other prompts are denied, including camera, microphone, geolocation, clipboard,
notifications and capture. Existing headless GPU behavior and explicit native
copy/paste commands are separate from site permissions.

Serve `gallium/fixtures/permissions` on the disposable server with
`python3 -m http.server 38805 --bind 127.0.0.1` from that directory. Run
`python3 gallium/server/permissions_test.py HOST BUILD_ID` over strict SSH.
In an isolated adm client visit `http://127.0.0.1:38805/`, wait for “No
activation: NotAllowedError / prompt”, then click Get screen details. Dismiss
must show `NotAllowedError / prompt`; repeat and Deny for `NotAllowedError /
denied`. Reload and Allow for `Screens: 1 / granted`. Next document must
return to the ungranted initial state. Results use the real API and a fresh
Permissions query; the fixture also requires the device and clipboard queries
to be denied before enabling the button.

## Small-file policy

Only the controlled primary HTTP(S) document may request a transfer within
five seconds of forwarded mouse/key down. Ordinary `kOpen` inputs go through
`FileSelectListener`; Chromium grants access to that one random file, never a
chosen directory. Chromium's normal renderer read grant is process-scoped,
not a new per-document sandbox. The server checks the weak document, active
frame, controller and attachment before handing off. Up to eight committed
uploads remain per live document for subsequent form submission; navigating
to a different document, renderer loss or tab close removes them.

For `<a download>`, the browser binds a GUID before the HTTP request. The
Gallium-only `DownloadManagerImpl` gate precedes Chromium's initial temporary
write (`DetermineDownloadTarget` alone is too late). It requires a user
activation, same-origin GET, one HTTP(S) URL, status 200, no service worker,
no transfer/content encoding and a fixed positive length up to 64 KiB.
Cross-origin redirects are denied; same-origin redirects may be fetched but
cannot be saved. Navigation downloads, blob/data URLs and retries are not
supported. Approval requires an explicit desktop save. Chromium writes to a
server-created file with a hard byte limit and no automatic resumption.
Only a complete, non-dangerous, non-insecure item of the declared size may
return bytes. No auto-open or server-supplied destination. Staging directories
are private and unique under the service's checked `RuntimeDirectory`;
failed, cancelled and read-back transfers are removed on the download
sequence, with systemd cleanup on service exit. See the [fixture](../fixtures/file-transfer/README.md).

## Root paint prefetch (protocol 11)

`scroll/index.html` is the intended simple case: scrollbar hidden, root
vertical wheel scrolling only. A normal Blink paint supplies the intersection
of viewport contents and document-layer culls. cc also checks the scrolling
transform ancestry, listeners, hit regions, scale, actual offset, every
potential contributor and the one flat moving picture. No placeholders,
images, groups, fixed/sticky content, visible scrollbars, nested scrolling
or frame trees qualify. Failed optional work restarts visible-only encoding.
The one window of commands slides at one quarter remaining margin, using
the actual pose. Coverage misses withdraw permission instead of requesting
more layout or changing the viewport. See `../protocol/README.md`.

A sequenced wheel follows normal hit testing and began/ended dispatch once.
After the generated gesture, the same widget input pipe drains the compositor
queue and then the main-thread queue. Only then does browser control request
a tagged cc commit (not Viz presentation). Receipt of that pose advances
`ack`; consumption revokes. An uncertain result withdraws the lease, reports
unsupported and quarantines prediction for that document, never re-labels
pre-input pixels. Only the current controller can receive a grant; all
attachments continue ordinary authoritative replay. See `prefetch_test.py`
for the isolated matched-server probe (serve `scroll/index.html` and
`scroll/holds.html` on loopback port 38762). The client can preview a wheel
from its last painted grant, not from the latest received command stream.

A change to the pose, window or scene outside a fenced wheel retires the
old grant. Otherwise unsequenced updates could evict the painted baseline
without advancing `ack`. Same-document history changes outside a drain also
withdraw the grant, but preserve ordinary input, including a pending release.
Document replacement and ambiguous drains still cancel input. See
[the integrated checks](../../GALLIUM_RENDERING_SCROLL_R5.md) for the exact
runtime, delayed-reply method, fixtures and limits.

## Retention and backpressure

- One replacing pending capture per surface (32 pending per renderer), plus
  one encoding or in Mojo.
  A capture retains at most 128 contributing layers and 8 MiB of display-list
  storage (not a byte limit on Blink's underlying resources). The asynchronous
  Mojo reply frees the encoder slot on browser receipt, independent of SSH.
- Browser publication deduplicates identical state and replaces one immutable
  latest frame per tab. Each attachment has one pending state, clipboard reply
  and render target. A worker posts at most 128 outstanding UI commands before
  disconnecting an overflowing sender. Internal capture JSON is at most 4 MiB,
  including at most 2 MiB minus 64 bytes outside unique deferred static base64
  bodies. It never contains page pixels. One nonblocking eventfd counter per subscriber, **not** a task or
  payload per publish. A blocked writer retains its last successful state,
  one target state and at most one serialized update; it holds no shared lock.
  On wake, it diffs the newest state directly against its own sent baseline.
  Intermediate commits need not be observed. This bounds retained versions,
  not total process RSS or bytes already accepted by SSH and kernel buffers.
- Layer 1 is the backdrop; other IDs are cc layer IDs plus one. Assets are
  content-addressed. Removal, error or reset releases unreferenced assets;
  reintroduction after eviction sends the asset again. Selection/reattachment,
  a tab switch, a requested reset (`reset`) or recovery after unsupported
  content starts from base zero. See the [protocol](../protocol/README.md).

### Demand-only static image sender (protocol 14)

Both display roles request referenced misses by attachment-local token.
There is no push fallback or client-directed network fetch.

`Update` stages random delivery IDs for new static references. Only a
successful, still-current paint write installs them. `need` runs on the socket
worker against that attachment's surviving sources. Each turn admits at most
one input, drains one coalesced outbox and can write one 64 KiB / 128-entry
batch; unfinished IDs rotate behind survivors. A reset drops requests but
retains the single outstanding receipt and its original 30-second deadline.
Demand mode also caps a turn's partial socket I/O at 30 seconds. A bad ACK,
timeout or failed write closes the stream, never retries a partial frame.
Revocation suppresses work before transport handoff; a call already handed to
`SendSnapshot` may disclose bytes even if it subsequently fails.

## Contribution inventory

This is a fixture subset. Picture, solid-color and themed painted scrollbar
contributions support rectangular clips, affine transforms (including realized
scroll offsets) and per-layer opacity. A rounded-corner mask on a root-target
solid or picture is a target-space path clip, before the local transform and
bounds. Multiple sibling, unfiltered SrcOver opacity surfaces directly under
the root can each group one contiguous run of unmasked children. Their content
clips and child transforms stay in surface space. Paint groups support exact RGB inversion
and [SVG luminance masks](../fixtures/m8/luma.html) (a unit-opacity SrcOver
luma layer inside DstIn), not arbitrary filters. Plain SrcOver paths outside
masks can use the same bounded linear and single-center radial gradients as
ovals. A gradient whose matrix is only out of range by a common scale, such as
SVG bounding-box units on a large shape, is sent with that scale moved into its
points and radius. Gradient strokes on paths and ovals are sent as their filled
outline; hairlines are refused. A static image over the 1 MiB per-draw cap is
scaled down to fit it, not dropped; the 2 MiB total still yields placeholders.
Text shadows reuse the bounded `shadow` command: each blurred layer merges one
text blob's outlines, while sharp layers stay ordinary glyphs. A glyph without an
outline, such as a color emoji, gets a `missing-glyph` marker for its shadow.
Rectangular fills preserve local affine, draw alpha and antialiasing;
[opaque full-turn sweeps](../fixtures/sweep/README.md) are limited to plain,
isolated root pictures. A readback-denied static image with no generator
header can be marked without decoding only with a complete non-lazy,
non-texture backing, never a record or multipart source.

`is_read_back_disallowed` also covers ordinary no-CORS cross-origin `<img>`
draws. The exporter never decodes these for display, even for a crop: a static
asset would transfer the backing, not just the visible pixels. Safe draws get
only a gray `protected-image` rectangle; unsafe draws fail closed. Same-origin
and CORS-authorized images retain the normal bounded asset path. See the
[two-origin check](../fixtures/opaque-image/README.md). Other compositor
masks or surfaces, unsupported paint/shaders, GPU-backed images and generic
video paint fail visibly, not via a readback. An
[out-of-process frame](../fixtures/embedded-frame/README.md) can occupy an
empty flat `kSurface` slot up to two widget hops below the
primary frame. The browser matches the exporting process and exact live
LocalSurfaceId to one widget. Each slot must name a current direct widget
child in that tab by full SurfaceId, with matching dimensions at DSF 1.
Only paint and assets enter the wire state. If an authenticated widget's
capture is pending or explicitly unsupported, the browser can mark just
its empty slot gray after checking the live compositor viewport. The same
applies to validated leaf captures containing `missing-media`, `budget-image`
or `missing-glyph`, which cannot be nested in the child isolation group. Charge
the full tree first; an unavailable slot contributes neither assets nor input.
Missing
edges, invalid captures or geometry, deeper nesting and aggregate budget
overflow still fail the entire composition. Per tab, at most 129 captures and 4 MiB of
capture JSON are retained; the final 129-layer, internal capture and 2 MiB
wire snapshot limits apply to the whole tree. Deferred static draws have a
separate 2 MiB RGBA allowance, at most 1 MiB per draw before cropping. The browser bounds group and shadow work by the enclosing root
layer clips. All captures and the flattened result pass the client's command
and asset decoder on a pixel-free SkNoDrawCanvas. The client independently
charges actual device clips. An oversized delta retries a full baseline before
sending explicit unsupported output.
Accelerated canvas/WebGL can contribute
`kTexture` or texture-backed paint; `kVideo`, UI resources, other scrollbars,
mirrors and view transitions also need separate representations. No Viz
aggregation or remote resource handles are implemented.
Changes solely inside such external resources have no supported paint update.

## Deploy a matching Linux pair

For a local GN build with a CLI and transient server, use [deploy.sh](../../GALLIUM_RELEASE.md#deploy-a-local-gn-build).
For persistent service provisioning, run [provision.sh](../provision.sh) from your **normal login**, not the isolated
build HOME. It accepts a trusted, completed, non-component `--out`, not a
source checkout. Follow the [full fork build and tests](../../GALLIUM_BUILD.md)
with an exclusively owned workspace and fresh ID. Don't change the output
until deployment finishes. This installation procedure is **not** for isolated
fixture testing; never deploy over the occupied minibox-one UID 1000 runtime.
The script checks the explicit ID (10–128 ASCII letters, digits, `._-`,
starting alphanumeric) in `args.gn`, generated buildflags and both binaries.
This catches stale builds, not falsified provenance or reused IDs.

```sh
out=${GALLIUM_ROOT:-$HOME/gallium-build}/workspace/src/out/Gallium
gallium/provision.sh --out "$out" --server me@browser --client local --restart
# From a third machine, using the workstation's own SSH alias for the server:
gallium/provision.sh --out "$out" --server me@browser --client workstation \
  --connect browser-from-workstation --restart --launch
```

- Both roles are required. `local` means this account, otherwise use an
  OpenSSH alias or `user@host` (use aliases for ports/IPv6). Set up strict
  noninteractive SSH trust and authentication first, including **client to
  server**. No forwarding, key installation, sudo or sandbox changes.
  `--connect` defaults to `--server`; set it explicitly for a local server
  and remote client. Two local roles without `--connect` probe the bridge
  directly; the picker still needs a working SSH destination.
- Use unprivileged Linux accounts, Bash, GNU tar/coreutils, `ldd`, Python 3,
  a working systemd user manager on the server and the sandbox/persistence
  prerequisites below. Use the standard user unit path, a local home with
  hard links and private install directories. Existing units must use the
  documented paths and notify contract. Close old clients first.
- Both `~/gallium` (server) and `~/.local/opt/gallium` (client) are staged,
  SHA-256 checked and checked for missing libraries before interruption.
  `--restart` **loses all live sessions**. Only runtime files are replaced;
  profile, cache, existing unit and drop-ins stay in place. A missing unit
  is installed, not enabled. The server is started even on first install.
  The script verifies service state, socket ownership/modes and a `gallium/15`
  hello from the client host. No session is selected or created.
- `--launch` requests the native picker through the client's existing
  Wayland systemd user environment. It neither injects display credentials
  nor types a destination. A launch error after readiness does not undo
  deployment. Process start isn't proof of a visible window.

Install/start/probe failures attempt to restore both sets of files and the
previous service activity. This isn't a distributed transaction or a profile
backup. After a disconnect, power loss or failed rollback, confirm no deploy
is running. On each host inspect the printed `.deploy.*` directory, its
`SHA256SUMS`, `old/` and markers. Stop the service before restoring. For a
completed upgrade, from each nonempty backup run
`cp -a --remove-destination old/* ../` to restore previous files. Remove new runtime files
with no backup (not the profile or cache). Remove the unit only if
`created-unit` exists, then `systemctl --user daemon-reload`. Restart if
`was-active` exists. Remove a stale `.deploy-lock` symlink only after checking
its target. Prune backups manually once verified. Run `gallium/provision_test.sh`
for an isolated fake-host check, not a live smoke test.

## Stage manually (not part of connecting)

Use the baseline's SSH account, library checks and runtime file list, replacing
`headless_shell` with `gallium_server`. Stage that runtime directly under
`~/gallium/` with the service stopped. Also copy `gallium_bridge.py` and
`gallium.service` there. On the remote host (systemd user manager and
`/usr/bin/python3` >= 3.8):

```sh
cd ~/gallium
umask 077
mkdir -p tmp cache profile ~/.config/systemd/user
install -m 700 gallium_bridge.py gallium_bridge
install -m 600 gallium.service ~/.config/systemd/user/gallium.service
loginctl show-user "$(id -un)" -p Linger
```

Require `Linger=yes` or equivalent administrator-provided user-manager
persistence for last-logout survival. On the baseline host only, if the
verified existing sandbox helper is required, set it for this unit:

```sh
test "$(stat -c '%u:%a' /opt/google/chrome/chrome-sandbox)" = 0:4755 &&
  mkdir -p ~/.config/systemd/user/gallium.service.d &&
  printf '%s\n' '[Service]' 'Environment=CHROME_DEVEL_SANDBOX=/opt/google/chrome/chrome-sandbox' > ~/.config/systemd/user/gallium.service.d/sandbox.conf
```

Stop on sandbox or dependency errors. Do not disable the sandbox. Then:

```sh
systemctl --user daemon-reload
systemd-analyze --user verify gallium.service
systemctl --user start gallium.service
stat -c '%u:%a %n' /run/user/$(id -u)/gallium{,/server.sock}
```

Start waits for the listening socket (`Type=notify`); expect your UID and
modes 700/600. There is no socket activation, enable step or automatic restart.
Use `journalctl --user -u gallium.service` for startup errors. Stop explicitly
with `systemctl --user stop gallium.service`; systemd removes the runtime directory.

## Bridge and checks

`python3 gallium/server/bridge_test.py -v` uses temporary sockets and pipes only.
For the picker, use individual argv entries, with the final remote command a
literal string (do not expand `~` on the client). Example from the desktop:

```sh
ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes -- user@free-test-server '~/gallium/gallium_bridge' </dev/null
echo "$?"
```

Expect 0 on clean EOF when running, **42 only for absent/refused endpoint**
(show `systemctl --user start gallium.service` remotely), 1 on bridge error.
SSH failure (255), shell/installation errors (typically 126/127), and protocol
mismatch are not missing-service errors. Keep stderr separate from binary stdout.
Do not override known-hosts files, keys or agent configuration.

For the M1 gate, close the starting SSH session. Leave a bridge connected with
stdin open and no bytes sent (e.g. the above command without `</dev/null`);
use a separate picker to create/select a session and a fresh picker to list it.
Verify a mismatched build is rejected. Stop the unit; the idle bridge should
exit. Repeat the EOF command and picker connection; expect 42 and the start
instruction respectively, with `systemctl --user is-active gallium.service`
still reporting inactive.
