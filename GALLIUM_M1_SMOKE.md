# Milestone 1: Linux session picker over real SSH

This is a milestone recipe, not a passing test report. No page or tab is expected. The service lifecycle steps below require a dedicated, unused test account and an explicitly authorized disposable installation. **Do not run them on the occupied minibox-one UID 1000 runtime.**

## Mirror and build

Follow the [full fork build](GALLIUM_BUILD.md) under exclusive workspace ownership on `minibox-one`. Do not mirror only `gallium/`: the build needs changes elsewhere in Chromium too. The root `gn_all` consumes `root_extra_deps`; `//gallium` is Linux-only and test-only because of Content Shell. Check both binaries and all three native suites, including `SessionProtocolTest.RequiresMatchingHandshakeBeforeTraffic`; the Python bridge tests run separately. None proves a desktop connection. From the matching source checkout, outside the build environment:

```bash
root=${GALLIUM_ROOT:-$HOME/gallium-build}
src=$root/workspace/src
out=$src/out/Gallium
test "$(git -C "$src" rev-parse HEAD)" = "$(git rev-parse HEAD)" || exit 1
umask 077
evidence=$(mktemp -d "$root/m1.XXXXXXXX") || exit 1
pair=${evidence##*/}
cp "$out/args.gn" "$evidence/" || exit 1
```

Keep previous gate 0 records and staging intact. The following historical staging method assumes a verified gate 0 runtime list and dedicated server alias (substitute it everywhere below). For current two-machine checks, transfer the matched client runtime to `deisslaptop` as described in the build guide. In the client shell set `out` to that absolute staging directory, `host` to the isolated SSH destination, `pair` to the session name above and `evidence` to a fresh private local directory.

## Stage only the server

Use the normal login shell, outside the build environment. Require permission and an unused test installation: **stop loses live sessions**. Check for existing runtime files, profiles, unit and drop-ins before copying; don't replace anyone's work. Use the configured alias with verified keys and noninteractive authentication. Don't forward an agent or reuse a master connection for the lifecycle check.

```bash
host=user@free-test-server
remote() { ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes -o ControlPath=none -o ForwardAgent=no -- "$host" "$@"; }
remote 'loginctl show-user "$(id -un)" -p Linger; ls -la ~/gallium; systemctl --user status gallium.service'
```

A new unit may be absent. Require persistent user management (`Linger=yes` or administrator-provided equivalent). If updating your own test unit, explicitly `remote 'systemctl --user stop gallium.service'` first. With service stopped, use the **successful gate 0 stage** as the runtime allowlist. Set `baseline` to its recorded directory basename, not a wildcard. Compare the manifest below with the successful transfer log; stop on discrepancies. Only the verified snapshot name(s) are used, never a guess based on stale local outputs. The M1 unit runs from `~/gallium/`, not the baseline subdirectory.

```bash
(
  set -eu
  read -rp 'Gate 0 directory basename (baseline.XXXXXXXX): ' baseline
  [[ $baseline =~ ^baseline\.[a-zA-Z0-9]+$ ]]
  remote "cd ~/gallium/$baseline && test -x headless_shell && find . -maxdepth 1 -type f \
    \\( -name chrome_crashpad_handler -o -name 'headless_*.pak' -o -name icudtl.dat \
    -o -name '*snapshot*.bin' -o -name 'lib*.so*' -o -name vk_swiftshader_icd.json \\) -printf '%f\\n'" >"$evidence/runtime.list"
  mapfile -t runtime <"$evidence/runtime.list"
  ((${#runtime[@]} > 0))
  printf '%s\n' "${runtime[@]}"
  read -rp 'Matches verified gate 0 runtime files excluding headless_shell? (yes): ' ok
  [[ $ok == yes ]]
  cd "$out"
  for file in "${runtime[@]}"; do [[ $file =~ ^[a-zA-Z0-9_.-]+$ && -f $file ]]; done
  rsync -rtp -e 'ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes -o ControlPath=none -o ForwardAgent=no' \
    gallium_server "${runtime[@]}" \
    "$src"/gallium/server/{gallium_bridge.py,gallium.service} "$host:gallium/"
  remote 'cd ~/gallium && ldd ./gallium_server ./chrome_crashpad_handler ./*.so*' >"$evidence/ldd.log"
  if grep 'not found' "$evidence/ldd.log"; then exit 1; fi
)
```

Follow [service installation](gallium/server/README.md#stage-manually-not-part-of-connecting) on the host through `systemd-analyze --user verify gallium.service`, **pausing before start**. Use the verified baseline sandbox helper on this host; stop on sandbox or library errors. Never copy the client, test binaries, caches, toolchain or build tree. Do not enable socket activation or automatic startup.

## Live gate

1. In a separate terminal, `ssh -o StrictHostKeyChecking=yes -o ControlPath=none "$host"`. Run `systemctl --user start gallium.service`, then `systemctl --user show gallium.service -p ActiveState -p MainPID -p InvocationID` and `stat -c '%u:%a %n' /run/user/$(id -u)/gallium{,/server.sock}`. Require active, your UID and 700/600. Record the invocation and leave this terminal open.
2. In the desktop shell, launch a fresh workspace for each picker run:

```bash
finish_picker() {
  cp "$dir/apps.log" "$dir/compositor.log" "$shots/"
  adm destroy "$id" && trap - EXIT
}
snap() { adm screenshot "$id" "$shots/$1.png"; }
picker() {
  shots=$evidence/$1
  mkdir "$shots" || return 1
  session=$(adm create) || return 1
  id=$(jq -er .id <<<"$session") || return 1
  trap finish_picker EXIT
  dir=$(jq -er .directory <<<"$session") || return 1
  adm exec "$id" "$out/gallium_client" --ozone-platform=wayland &&
    adm wait-window "$id" --title 'Gallium — Sessions' >"$shots/window.json" && snap initial
}
picker first
```

Inspect each PNG. Use `adm click "$id" X Y` at the observed control center, `adm key "$id" ctrl+a` to replace text and `adm type "$id" "$host"` in **SSH destination**. Click **Connect**. Wait for each visible outcome using `snap connected` etc.; a launch PID, window, click or elapsed time is not success. Check `apps.log` for SSH diagnostics. `adm` has private HOME/XDG state: require access to the configured alias, trusted host keys and existing agent as needed; don't copy private keys, bypass verification or switch to the human desktop. Keep evidence private and redact sensitive logs.

3. Expect **Connected**. Click **New session name**, `adm type "$id" "$pair"`, click **Create session**, verify `Created: <pair>` and `snap created`. Click **Select session**, verify `Selected: <pair>` and `snap selected`. Disconnect and `finish_picker`. Exit the starting SSH shell and close its terminal. Run `remote 'systemctl --user show gallium.service -p ActiveState -p MainPID -p InvocationID'`; require the same active invocation. `picker second`, connect again, **Refresh list**, choose that exact name in **Remote sessions**, select without recreating and `snap reattached`. Verify the selected name, then `finish_picker`.
4. With no client running and the staged server unchanged, use a separately staged client built with a different ID and run `picker mismatch`. Connect to the same host. Require **Incompatible Gallium builds** with no list or enabled session actions; `snap incompatible`, `finish_picker`. Correlate with the handshake test above. Restore `out` to the original matched client directory before proceeding.
5. `picker attention`. Try `gallium-m1.invalid` (unresolvable; check that no local wildcard alias redirects it). Also exercise approved disposable SSH aliases for the same server configured with an unknown `HostKeyAlias` and one with a deliberately nonmatching test key, respectively. Preflight each with `ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes -o ControlPath=none -- ALIAS true`: require 255 and the intended diagnostic. Never edit real trust entries or accept a key. In the picker require **SSH failed**, not a service-start suggestion, and matching stderr for each (`snap dns`, `snap unknown`, `snap changed`). If fixtures aren't available mark those cases unverified. Reconnect to the good alias and confirm the original session is still listed. `finish_picker`.
6. Stop explicitly and prove a new connection cannot start the unit:

```bash
remote 'systemctl --user stop gallium.service'
state='systemctl --user show gallium.service -p ActiveState -p MainPID -p ExecMainStartTimestampMonotonic; test ! -S /run/user/$(id -u)/gallium/server.sock'
remote "$state" >"$evidence/stopped-before"
rc=0
remote '~/gallium/gallium_bridge' </dev/null || rc=$?
test "$rc" = 42 || exit 1
picker stopped
```

Connect to the **good** alias again. Require **Gallium is not running** and `systemctl --user start gallium.service`; `snap stopped`, then `finish_picker`. Run `remote "$state" >"$evidence/stopped-after"` and `diff -u "$evidence"/stopped-{before,after}`. Require inactive, PID 0, absent socket and no new start. Leave the unit stopped. Check the saved screenshots and logs, record any failures or skipped checks, and verify every workspace you created was destroyed.
