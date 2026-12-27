#!/usr/bin/env bash
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
set -euo pipefail
script=$(cd "$(dirname "$0")" && pwd)/provision.sh
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export root HOME=$root/desktop PATH=$root/bin:$PATH
out="$root/build output"
server=$root/box/gallium
client=$HOME/.local/opt/gallium
unit=$root/box/.config/systemd/user/gallium.service
mkdir -p "$root/bin" "$server/profile" "$client" "$out/gen/gallium/protocol"
echo 'gallium_build_id = "release-001"' >"$out/args.gn"
echo '#define BUILDFLAG_INTERNAL_GALLIUM_BUILD_ID() ("release-001")' >"$out/gen/gallium/protocol/buildflags.h"
for file in gallium_{server,client} chrome_crashpad_handler icudtl.dat snapshot_blob.bin \
  v8_context_snapshot.bin libEGL.so libGLESv2.so libvk_swiftshader.so libvulkan.so.1 \
  vk_swiftshader_icd.json gallium_extensions.pak headless_{command_resources,lib_data,lib_strings}.pak content_shell.pak; do
  echo "release-001 $file" >"$out/$file"
done
chmod +x "$out"/gallium_{server,client} "$out/chrome_crashpad_handler"

cat >"$root/bin/ssh" <<'SH'
#!/usr/bin/env bash
set -eu
[[ $* == *'-oBatchMode=yes -oStrictHostKeyChecking=yes -oUpdateHostKeys=no'* ]]
while [[ $1 != -- ]]; do shift; done
case $2 in
  me@box) export HOME=$root/box ;;
  desktop) export HOME=$root/desktop ;;
  *) exit 1 ;;
esac
if [[ $3 == '~/gallium/gallium_bridge' ]]; then
  [[ -x $HOME/gallium/gallium_bridge ]]
  printf '\0\034hello\tgallium/13\trelease-001' >"$root/hello"
  cmp -n 30 "$root/hello" -
  if [[ -e $root/mismatch ]]; then exit 1; fi
  printf '\0\034ready\tgallium/13\trelease-001'
  exit
fi
exec bash -c "$3"
SH
cat >"$root/bin/systemctl" <<'SH'
#!/usr/bin/env bash
set -eu
echo "$*" >>"$root/events"
case $2 in
  show-environment) echo WAYLAND_DISPLAY=wayland-0 ;;
  show)
    if [[ $3 == --property=LoadState ]]; then
      if [[ -f $HOME/.config/systemd/user/gallium.service ]]; then echo loaded; else echo not-found; fi
    elif [[ -e $root/active ]]; then echo active; else echo inactive; fi ;;
  daemon-reload) ;;
  stop) rm -f "$root/active" ;;
  start)
    if [[ -e $root/fail && $(<"$HOME/gallium/gallium_server") != old ]]; then exit 1; fi
    touch "$root/active" ;;
  is-active) test -e "$root/active" ;;
  *) exit 1 ;;
esac
SH
cat >"$root/bin/stat" <<'SH'
#!/usr/bin/env bash
if [[ $3 == */server.sock ]]; then echo "$UID:600:socket"; else echo "$UID:700:directory"; fi
SH
cat >"$root/bin/ldd" <<'SH'
#!/usr/bin/env bash
if [[ $1 == new/gallium_client && -e $root/missing ]]; then echo 'libmissing.so => not found'; fi
SH
cat >"$root/bin/mv" <<'SH'
#!/usr/bin/env bash
if [[ $2 == new/headless_lib_data.pak && -e $root/partial ]]; then exit 1; fi
PATH=${PATH#*:} exec mv "$@"
SH
cat >"$root/bin/systemd-run" <<'SH'
#!/usr/bin/env bash
[[ $* == *"$HOME/.local/opt/gallium/gallium_client --ozone-platform=wayland" ]] && touch "$root/launched"
SH
chmod +x "$root/bin/"*

reject() {
  if "$@" >"$root/log" 2>&1; then echo "unexpected success: $*" >&2; exit 1; fi
}
deploy=("$script" --out "$out" --server me@box --client local)
reject "${deploy[@]}"
reject "${deploy[@]}" --restart --client 'bad;host'
touch "$root/missing"
reject "${deploy[@]}" --restart
grep -q 'libmissing' "$root/log"
[[ ! -e $unit && ! -e $root/active ]]
rm "$root/missing"

echo keep >"$server/profile/data"
touch "$root/fail"
reject "${deploy[@]}" --restart
[[ ! -e $unit && ! -e $server/gallium_server && ! -e $client/gallium_client ]]
rm "$root/fail"
"${deploy[@]}" --restart --client desktop --launch
[[ -e $root/active && -e $root/launched && -e $unit ]]
[[ -e $client/content_shell.pak && ! -e $server/content_shell.pak ]]
[[ -e $server/headless_lib_data.pak && ! -e $client/headless_lib_data.pak ]]
[[ -f $server/gallium_extensions.pak && ! -e $client/gallium_extensions.pak ]]
for file in "$server/gallium_server" "$server/gallium_bridge" "$client/gallium_client" "$unit"; do
  echo old >"$file"
done
for failure in partial fail mismatch; do
  touch "$root/$failure"
  reject "${deploy[@]}" --restart
  grep -q 'Rolling back server' "$root/log"
  [[ -e $root/active && $(<"$server/profile/data") == keep ]]
  for file in "$server/gallium_server" "$server/gallium_bridge" "$client/gallium_client" "$unit"; do
    [[ $(<"$file") == old ]]
  done
  rm "$root/$failure"
done
echo 'Deployment tests passed'
