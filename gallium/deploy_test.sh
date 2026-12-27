#!/usr/bin/env bash
# Reuse the GN output fixture, not the tagged release archive.
set -euo pipefail
script=$(cd "$(dirname "$0")" && pwd)/deploy.sh
if (($# == 0)); then exec "${script%/*}/release/test.sh"; fi
fixture=$1/out
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export root HOME="$root/server" PATH=$root/bin:$PATH XDG_RUNTIME_DIR=$root/run
client="$root/client home"
mkdir "$root/bin" "$HOME" "$client"
out="$root/local output"
cp -r "$fixture" "$out"
rm "$out/LICENSES.txt"
flags=$out/gen/gallium/protocol/buildflags.h
sed -i 's/v1.2.3-fixture/local-123456/g' "$out"/{args.gn,gallium_client,gallium_server} "$flags"
cat >"$root/bin/ssh" <<'SH'
#!/usr/bin/env bash
set -eu
[[ $* == *'-oBatchMode=yes -oStrictHostKeyChecking=yes'* ]]
while [[ $1 != -- ]]; do shift; done
[[ $2 == deisslaptop || $2 == firesquid@desktop ]]
if [[ $2 == deisslaptop ]]; then export HOME="$root/client home"; else export HOME=$root/server; fi
case $3 in
  '~/gallium/gallium_bridge')
    [[ $2 == firesquid@desktop && -x $HOME/gallium/gallium_bridge ]]
    [[ ${FAIL-} != handshake ]] || exit 1
    exec python3 -c 'import sys
stream = sys.stdin.buffer
size = stream.read(2)
hello = stream.read(int.from_bytes(size, "big"))
assert hello == b"hello\tgallium/12\tlocal-123456"
sys.stdout.buffer.write(size + b"ready" + hello[5:])' ;;
  'tar '*) bash -c "$3"
    if [[ ${FAIL-} == checksum ]]; then echo corrupt >"$HOME"/.local/opt/gallium-releases/*/VERSION; fi ;;
  *) exec bash -c "$3" ;;
esac
SH
cat >"$root/bin/ldd" <<'SH'
#!/usr/bin/env bash
if [[ ${FAIL-} == deps && $HOME != "$root/server" ]]; then echo 'libtest => not found'; fi
SH
cat >"$root/bin/systemctl" <<'SH'
#!/usr/bin/env bash
case $* in
  *LoadState*) if [[ -e $root/active ]]; then echo loaded; else echo not-found; fi ;;
  *Type*) echo notify ;;
  *show-environment*) echo WAYLAND_DISPLAY=wayland-1 ;;
  *is-active*) [[ -e $root/active ]] ;;
  *) exit 1 ;;
esac
SH
cat >"$root/bin/systemd-run" <<'SH'
#!/usr/bin/env bash
set -eu
if [[ $* == *--unit=gallium.service* ]]; then
  [[ $* == *--service-type=notify* && $HOME == "$root/server" ]]
  if [[ ${FAIL-} != notify ]]; then touch "$root/active"; fi
  exit
fi
while [[ $1 != -- ]]; do shift; done
shift
[[ $1 == "$HOME/.local/bin/gallium" ]]
echo "$2" >>"$root/launched"
exec "$@"
SH
chmod +x "$root/bin"/*
deploy=("$script" --out "$out" --server local --client deisslaptop --connect firesquid@desktop)
reject() { if "$@" >"$root/error" 2>&1; then echo 'unexpected success' >&2; exit 1; fi; }
reject "${deploy[@]}" --server bad
reject "$script" --server '-oProxyCommand=x' --client local
reject "$script" --server local --client local
sed -i 's/local-123456/short/' "$out/args.gn"
reject "${deploy[@]}"
grep -q gallium_build_id "$root/error"
sed -i 's/short/local-123456/' "$out/args.gn"
sed -i 's/local-123456/stale/' "$flags"
reject "${deploy[@]}"
grep -q 'stale GN buildflags' "$root/error"
sed -i 's/stale/local-123456/' "$flags"
for binary in gallium_client gallium_server; do
  sed -i 's/local-123456/stale/' "$out/$binary"
  reject "${deploy[@]}"
  grep -q "stale $binary" "$root/error"
  sed -i 's/stale/local-123456/' "$out/$binary"
done
[[ ! -e $client/.local && ! -e $HOME/.local ]]
FAIL=checksum reject "${deploy[@]}"
grep -q 'VERSION: FAILED' "$root/error"
mkdir -p "$root/server/gallium"
echo keep >"$root/server/gallium/gallium_bridge"
reject "${deploy[@]}"
grep -q 'move existing' "$root/error"
[[ $(<"$root/server/gallium/gallium_bridge") == keep ]]
rm "$root/server/gallium/gallium_bridge"
FAIL=deps reject "${deploy[@]}"
grep -q 'missing runtime libraries' "$root/error"
"${deploy[@]}" --check
[[ ! -e $client/.local/bin/gallium && ! -e $HOME/.local/bin/gallium && ! -e $root/launched ]]
FAIL=notify reject "${deploy[@]}"
grep -q 'server not ready' "$root/error"
FAIL=handshake reject "${deploy[@]}"
grep -q 'handshake failed' "$root/error"
[[ $(<"$root/launched") == $'server\nserver' ]]
rm "$root/active" "$root/launched"
touch "$root/server/gallium/profile/keep"
"${deploy[@]}"
[[ $(<"$root/launched") == $'server\ndesktop' ]]
for home in "$HOME" "$client"; do
  [[ -L $home/.local/bin/gallium && $("$home/.local/bin/gallium" --version) == 'Gallium local-123456' ]]
  [[ $("$home/.local/bin/gallium") == gallium_client:0 ]]
  [[ -f $(dirname "$(realpath "$home/.local/bin/gallium")")/gallium_extensions.pak ]]
done
[[ -f $root/server/gallium/profile/keep ]]
cmp "$root/server/gallium/gallium_bridge" "${script%/*}/server/gallium_bridge.py"
reject "${deploy[@]}"
grep -q 'existing gallium.service' "$root/error"
