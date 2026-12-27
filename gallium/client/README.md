# Linux session picker and browser work window (milestone 7)

`gallium_client` uses Chromium Content Shell's process, sandbox and Aura/Ozone
startup, but opens a native Views window instead of a local WebContents or a
DevTools listener. The GN executable is `testonly` because the upstream shell
libraries require it. `picker.cc` runs one `SessionClient` on a dedicated
blocking worker per connection. Selecting a session keeps that connection open
and switches the window to the server-confirmed session and tab strip. Enter a
full HTTP(S) URL in the address bar (**Ctrl+L**, then Enter). Navigation and
link-opened tabs run remotely; the desktop makes no page HTTP requests.

Launch one client instance per independent window. Closing a window only
detaches it. **New tab** opens `about:blank` even for observers and empty
sessions. **Close tab** requires control; closing the last tab leaves the
session available. **Destroy session…** offers **Cancel** or **Destroy for
everyone**. Destruction returns attached windows to the disconnected picker
with the SSH destination intact.

Opening a claimed tab shows **Observer** and replaces **Close tab** with
**Take control**. Takeover needs no prompt. On a new claim or tab change the
client drops pending commands, held input and clipboard intents. Only the
controller sends its content size, capped at 2048 DIPs per axis. Observers
scale the frame locally, preserving its aspect ratio. See the [M6 fixture](../fixtures/m6/README.md).

`browser.cc` decodes state, switches render baselines, maps image coordinates
and encodes bounded, view-scoped commands. `input.cc` translates Chromium UI
events using Blink helpers. The Views shell handles focus, tab selection and
explicit **Ctrl+C/X/V** via the desktop text clipboard. It does not mirror the
clipboard. Only the focused, controlled page can exchange text, up to 64 KiB.
The command writer runs independently of the reader with one outstanding send,
up to 128 queued commands, adjacent move coalescing and disconnect on overflow.

`snapshot.cc` validates the [render stream](../protocol/README.md), retains
layer state and decoded assets, and replays each update locally into a fresh
bitmap at the captured viewport size. The displayed bitmap determines input
coordinates. Only a complete immutable bitmap reaches Views. There is one
read/raster reply in flight. Press **Ctrl+Shift+R** to clear the view and
request a fresh baseline (**Ctrl+R** reloads). A lost baseline also requests a
reset. Unsupported content clears the page but keeps reading, while invalid
data and connection loss clear the page and terminate the stream.
See the [M4 fixture](../fixtures/m4/README.md) for browsing checks.

### Native DevTools

On a controlled, rendered HTTP(S) tab, click **DevTools** or press **F12**.
A nonmodal Views widget opens without resizing the page. Scroll the indented
main-document element list and select a row to see its snapshot position,
tag, ID and classes. Click **Refresh DOM and console** after changing the
page; this replaces the snapshot and clears selection. Console capture starts
at open, not page load. Filter locally by level or substring (ASCII
case-insensitive). Close the window to stop capture. Navigation, reset,
control loss, disconnection or an inspection budget overrun can close it;
reopen explicitly. Console strings and DOM labels are untrusted page data
and may contain sensitive information.

This is a read-only snapshot viewer, not Chromium's full frontend, a console
REPL, raw CDP access or automation. It doesn't inspect frames, shadow DOM,
form values, text nodes, arbitrary attributes, workers or extension worlds.
See the [wire limits](../protocol/README.md#read-only-inspection).

### Controller scroll preview

For a [certified root picture](../protocol/README.md) the reader also paints
one immutable local strip (up to 24 MiB) and reuses it across position-only
updates. A queued unmodified vertical wheel on the idle focused page may
immediately show a viewport subset. The client signals low margin in the
direction of travel. Chromium still receives the original wheel once and
determines the actual offset, coverage and refill. There is no scroll command
replay. Observers, nested, sticky, fixed, handler-driven or otherwise
uncertified pages stay authoritative. A miss, unsafe hard-edge rounding,
allocation pressure or exhausted command/baseline budget uses ordinary wheel
routing. Ordinary wheels have no settlement ACK, so each reserves one
baseline slot until the next lease. After 16, that lease stays ordinary.
No wheel is sent before the first authoritative paint of a new viewport.

`gallium preview presented=N y=Y` logs a Views preview submission against
an earlier real paint, not a new server commit. New content actions wait for
outstanding wheel acknowledgements and exact authoritative paint; ignored
clicks are not replayed. The reader always rasterizes the normal viewport
independently. During preview only, antialias rounding can differ at clipped
path edges. See [R4 evidence](../../GALLIUM_SCROLL_R4.md) for bounds and tests.

After selection, the window retains an opaque reconnect ID in memory only.
On link loss it shows **Offline**, drops queued commands, held input, clipboard
intents and the render baseline, and retries the same SSH destination after
1, 2, 4, 8, 16 and then 30 seconds per attempt. **Return to sessions** cancels
retries and forgets the ID. A successful resume returns as an observer with a
fresh baseline. If the selected tab disappeared, choose a remaining tab or
open a new one. A missing session, restarted server, expired ID, missing
service, protocol error or SSH problem requiring attention stops retries.
The client never creates a replacement session.

`gallium raster commit=N bytes=N base=N changes=N layers=N new_assets=N cached=N`
on stderr records worker completion, changed and total layers, and introduced
and retained assets. `gallium present commit=N` records Views paint submission,
not physical scanout. After `gallium request snapshot`, expect a `base=0`
update (or a visible unsupported-rendering error).

`ssh_stream.cc` launches system `ssh` via argv, with binary stdin/stdout and
a separate stderr socket. Only an 8 KiB tail is kept for classification; raw
SSH diagnostics are not logged or displayed. This connection uses 5-second
server-alive probes with a count limit of 3. On redial only recognized SSH
link failures retry. Use an SSH alias or `[user@]host`; configure ports,
keys and jump hosts in SSH config, not the picker. It requires noninteractive
authentication and an already trusted host key. No multiplex reuse, agent or
port forwarding, or service startup. Session names are protocol data, never
command arguments.

## Small files

A click or key on the controlled HTTP(S) page can open Chromium's native
Linux chooser. Check the site shown before selecting a file. A single ordinary
HTML file input accepts a local regular file up to 64 KiB. Gallium sends the
contents and a restricted display name (otherwise `upload.bin`), not its path.
No directory, multiple selection, symlink traversal or File System Access API.

For a supported same-origin `<a download>` (1–65,536 bytes), choose a **new**
local filename. Gallium ignores site-suggested names, never overwrites or
opens files, and publishes only complete mode-0600 files. This requires a
local filesystem supporting `O_TMPFILE` and `linkat`, and `/proc/self/fd`.
Unsupported destinations and unavailable dialogs fail closed. Downloads are
untrusted; this headless embedder does not provide Chrome Safe Browsing.
See [the fixture](../fixtures/file-transfer/README.md) for checks and limits.

## Checks

Once the targets are reachable from GN, use the [baseline](../../GALLIUM_BUILD.md)
build environment and the same build ID as the [server](../server/README.md):

```sh
autoninja -C out/Gallium -j 2 gallium_client gallium_client_unittests
out/Gallium/gallium_client_unittests
```

Outside the build environment, after [isolated staging](../../GALLIUM_BUILD.md)
and explicitly starting your disposable server, use a fresh `adm` workspace.
On `deisslaptop` set `out` to the absolute directory of the verified staged client;
only on the builder use the default below. Keep this shell open for interaction:

```bash
out=${out:-${GALLIUM_ROOT:-$HOME/gallium-build}/workspace/src/out/Gallium}
evidence=$(mktemp -d "$HOME/picker.XXXXXXXX")
session=$(adm create)
id=$(jq -er .id <<<"$session")
trap 'adm destroy "$id"' EXIT
dir=$(jq -er .directory <<<"$session")
adm exec "$id" "$out/gallium_client" --ozone-platform=wayland
adm wait-window "$id" --title 'Gallium — Sessions'
adm screenshot "$id" "$evidence/picker.png"
```

Inspect the screenshot before using `adm click`, `adm type` and `adm key`.
`adm` has a private HOME; ensure system SSH can use the configured alias, agent
and verified known-hosts entry from the workspace. Do not copy private keys or
disable host-key checks. Use `adm screenshot` after each action and wait for the
visible result, not a fixed delay. Keep `apps.log` and `compositor.log` from
`$dir` with the evidence before exiting the shell to destroy the workspace.

1. Enter the isolated test SSH destination, connect, create a unique session, then select
   it. Expect `Created:` and then `Selected:` with its name. Close the original
   service-start terminal and the picker. Launch again and select the same name.
2. Stop the service explicitly on the remote machine. Connect again and verify
   the exact instruction `systemctl --user start gallium.service` and that the
   service remains inactive. Restart it explicitly for the remaining checks.
3. A disposable SSH alias with an untrusted or changed host key must show an SSH
   failure without accepting the key or suggesting service startup. A destination
   beginning with `-` must fail locally. Check that `apps.log` does not expose
   SSH diagnostics or a reconnect ID.
4. With a separately built client using a different `gallium_build_id`, expect
   `Incompatible Gallium builds` before any session operations are enabled.
