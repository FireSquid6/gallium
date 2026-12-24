#!/usr/bin/env bash
# Run via release/test.sh to use its real packaged fixture.
set -euo pipefail
script=$(cd "$(dirname "$0")" && pwd)/deploy.sh
if (($# == 0)); then exec "${script%/*}/release/test.sh"; fi
export fixture=$1
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export root HOME="$root/client home" PATH=$root/bin:$PATH XDG_RUNTIME_DIR=$root/run
mkdir "$root/bin" "$HOME" "$root/server"
cat >"$root/bin/curl" <<'SH'
#!/usr/bin/env bash
set -eu
url=${!#}
echo "$url" >>"$root/urls"
case $url in
  https://api.github.com/repos/FireSquid6/gallium/releases/latest)
    [[ ${FAIL-} != missing ]] || exit 22
    echo '{"tag_name":"v1.2.3"}' ;;
  https://github.com/FireSquid6/gallium/releases/download/v1.2.3/SHA256SUMS) cat "$fixture/SHA256SUMS" ;;
  https://github.com/FireSquid6/gallium/releases/download/v1.2.3/gallium-v1.2.3-linux-x86_64.tar.gz)
    if [[ ${FAIL-} == checksum ]]; then echo corrupt; else cat "$fixture/${url##*/}"; fi ;;
  *) exit 1 ;;
esac
SH
cat >"$root/bin/ssh" <<'SH'
#!/usr/bin/env bash
set -eu
[[ $* == *'-oBatchMode=yes -oStrictHostKeyChecking=yes'* ]]
while [[ $1 != -- ]]; do shift; done
[[ $2 == me@box || $2 == lan ]]
export HOME=$root/server
case $3 in
  '~/gallium/gallium_bridge')
    [[ $2 == lan && -x $HOME/gallium/gallium_bridge ]]
    [[ ${FAIL-} != handshake ]] || exit 1
    exec python3 -c 'import sys
stream = sys.stdin.buffer
size = stream.read(2)
hello = stream.read(int.from_bytes(size, "big"))
assert hello.startswith(b"hello\tgallium/") and hello.endswith(b"\tv1.2.3-fixture")
sys.stdout.buffer.write(size + b"ready" + hello[5:])' ;;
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
deploy=("$script" --server me@box --client local --connect lan)
reject() { if "$@" >"$root/error" 2>&1; then echo 'unexpected success' >&2; exit 1; fi; }
reject "${deploy[@]}" --server bad
reject "$script" --server '-oProxyCommand=x' --client local
[[ ! -e $root/urls ]]
FAIL=missing reject "${deploy[@]}"
grep -q 'latest public' "$root/error"
FAIL=checksum reject "${deploy[@]}"
grep -q 'checksum mismatch' "$root/error"
[[ ! -e $root/server/.local && ! -e $HOME/.local ]]
bad=$root/bad
mkdir "$bad"
archive=gallium-v1.2.3-linux-x86_64.tar.gz
(cd "$bad" && tar czf "$archive" -C "$fixture" SHA256SUMS && sha256sum "$archive" >SHA256SUMS)
fixture=$bad reject "${deploy[@]}"
grep -q 'unexpected archive member' "$root/error"
mkdir -p "$root/server/gallium"
echo keep >"$root/server/gallium/gallium_bridge"
reject "${deploy[@]}"
grep -q 'move existing' "$root/error"
[[ $(<"$root/server/gallium/gallium_bridge") == keep ]]
rm "$root/server/gallium/gallium_bridge"
FAIL=deps reject "${deploy[@]}"
grep -q 'missing runtime libraries' "$root/error"
[[ ! -e $root/server/.local/bin/gallium && ! -e $HOME/.local/bin/gallium ]]
FAIL=notify reject "${deploy[@]}"
grep -q 'server not ready' "$root/error"
FAIL=handshake reject "${deploy[@]}"
grep -q 'handshake failed' "$root/error"
[[ $(<"$root/launched") == $'server\nserver' ]]
rm "$root/active" "$root/launched" "$root/urls"
touch "$root/server/gallium/profile/keep"
"${deploy[@]}"
[[ $(wc -l <"$root/urls") == 3 && $(<"$root/launched") == $'server\ndesktop' ]]
for home in "$HOME" "$root/server"; do
  [[ -L $home/.local/bin/gallium && $("$home/.local/bin/gallium" --version) == 'Gallium v1.2.3-fixture' ]]
done
[[ -f $root/server/gallium/profile/keep ]]
cmp "$root/server/gallium/gallium_bridge" "$fixture/gallium-v1.2.3-linux-x86_64/provision/server/gallium_bridge.py"
reject "${deploy[@]}"
grep -q 'existing gallium.service' "$root/error"
