# M3: incremental rendering over OpenSSH

**Historical M3 recipe** at Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`. The overlay and build settings below apply only to that milestone. For the current full fork build and isolated client staging on `deisslaptop`, use [GALLIUM_BUILD.md](GALLIUM_BUILD.md). Use an **unused** service socket; do not interrupt an existing server or replace its installation. These checks still use one fixed 960×540 tab shared by all selections. No browser input protocol, remote debugging port, application forwarding or page-pixel capture on the server.

## Build and stage

After the exclusive [build workspace](GALLIUM_BUILD.md) handoff, follow [M1](GALLIUM_M1_SMOKE.md) with a fresh `m3.XXXXXXXX` evidence directory, matching unique build ID and **original baseline** GN arguments (don't append duplicate overrides). In addition to syncing `gallium/`, mirror these files from the checkout, preserving paths:

```bash
rsync -acR cc/BUILD.gn cc/tiles/tile_manager.cc \
  cc/trees/{layer_tree_export.h,client_layer_tree_host_impl.cc,layer_tree_impl.cc,layer_tree_host_impl.cc} "$src/"
```

In the build environment run `gn gen out/Gallium --fail-on-unused-args`, `autoninja -C out/Gallium -j 8 gallium`, `gn check out/Gallium '//gallium/*'`, both Gallium unit-test binaries and `python3 -B gallium/server/bridge_test.py -v`. Retain hashes, arguments and results. Outside the build environment use M1's `remote` and rsync settings **plus `-o ClearAllForwardings=yes`**. Require the verified M1 bridge already installed and unchanged, `gallium.service` inactive, `/run/user/$(id -u)/gallium` absent, the approved sandbox helper and no display on the server.

Stage only `gallium_server` and M1's runtime allowlist in a new private `~/gallium/$pair` sibling (0700); run the same `ldd` checks there. Stage the six [fixture files](gallium/fixtures/m3/README.md) flat in its private `fixture/` directory, not the executable directory. Run `python3 -u serve.py` there and await `listening`. Repeat the [M2 probe](GALLIUM_M2_SMOKE.md) against the M3 `index.html` before and during attachment: identical server response, desktop curl exit 7. In another SSH shell, from the sibling root:

```bash
set -eu
pair=${PWD##*/}
umask 077
mkdir cache tmp
unit=$pair-server
test ! -e /run/user/$(id -u)/gallium
test "$(stat -c '%u:%a' /opt/google/chrome/chrome-sandbox)" = 0:4755
systemd-run --user --collect --unit="$unit" --working-directory="$PWD" \
  -p Type=notify -p RuntimeDirectory=gallium -p RuntimeDirectoryMode=0700 \
  -p UMask=0077 -p KillMode=mixed -p SuccessExitStatus=143 \
  -p 'UnsetEnvironment=DISPLAY WAYLAND_DISPLAY' -E HOME="$PWD" \
  -E XDG_CACHE_HOME="$PWD/cache" -E TMPDIR="$PWD/tmp" \
  -E CHROME_DEVEL_SANDBOX=/opt/google/chrome/chrome-sandbox \
  "$PWD/gallium_server" --user-data-dir="$PWD/profile" --enable-logging=stderr --log-level=0
python3 fixture/serve.py ready
systemctl --user show "$unit" -p InvocationID -p MainPID
ps -u "$USER" -o pid,args | grep -F "$PWD/gallium_server --type=renderer"
```

Require `ok ready`; check the renderer's `/proc/PID/status` for nested NSpid, NoNewPrivs 1 and Seccomp 2. While live, save `journalctl --user -o cat _PID="$browser" _PID="$renderer"` using those exact PIDs. Unit/invocation filters alone may omit INFO messages. Verify the M2 guards remain enabled: no tile creation, raster task, render pass or compositor frame. No-damage draws now capture active-tree property changes as well as the pending-tree paint-complete hook. Multiple exports can share one cc source frame.

## Observe a changing page

Use M1's `picker`, `snap`, `finish_picker` and private `adm` session; inspect the picker, connect to the alias, create and select `$pair`. Confirm the literal URL and fixture. For each [fixture command](gallium/fixtures/m3/README.md) run `python3 fixture/serve.py STEP` on the server, await `ok STEP`, then independently wait for the matching wire and client present or visible error. Save and inspect a screenshot before proceeding. Do not use elapsed time or the page acknowledgement as a presentation check.

Correlate `export commit=S` → `publish commit=N source=S` → `update commit=N source=S base=B` → `wire commit=N` → client `raster commit=N` and `present commit=N`. `S` is a cc source frame; `N` is an ordered stream version. Reset requests can issue a fresh version of the same source. Check the [protocol](gallium/protocol/README.md) and [retention rules](gallium/server/README.md):

- Baseline has `base=0`, full order, geometry, paint and assets. `paint` changes one paint list. `transform`, `clip`, `opacity` and `scroll` should send geometry only, no assets. Confirm the clip edge, overlap color and strip positions visually.
- `add` introduces one asset, `reuse` none; `remove` changes order and the client cache shrinks. `animate` must produce intermediate geometry updates with repeated source frame numbers and reach the endpoint. With the settled window focused, `adm key "$id" r`; require `gallium request snapshot`, a complete base-zero update and identical visual content.
- For `burst`, identify the **one** `ssh` child of this disposable work window's PID via `adm windows "$id"` and `pgrep -aP "$client_pid" -x ssh`. Verify its exact bridge command. In a Bash subshell install `trap 'kill -CONT "$ssh_pid"' EXIT` then `kill -STOP "$ssh_pid"`; verify stopped state. Run the burst using a **separate** management SSH connection. Before resuming, save the PID-filtered journal and client log. Require an unfinished `update` (no matching `wire`) while later distinct publications continue, not merely JS frames or unchanged commits. Repeat the burst if needed. Check the single-slot queues in the server code and the accumulated eventfd counter, not a fixed RSS threshold. Resume only that child. Require `updates>1`, a gap bridged against the last successfully sent version, and client presentation of the final lavender state with no grid. Force another reset and compare. No acknowledgements are sent by the client.
- `unsupported` must replace the page with **Unsupported rendering**, not stale content or an offline message. Check the shader rejection. `restore` must deliver a fresh baseline. Reattach via a second fresh picker, selecting the existing session; require base zero and the same supported view. Stop only the transient unit, verify a distinct offline message, save logs and screenshots, then destroy both disposable workspaces. Stop the fixture, verify the socket is gone and clean up only the test sibling.
