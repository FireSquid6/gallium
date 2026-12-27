#!/usr/bin/env bash
# Install one trusted local GN build on both hosts without provisioning a service.
set -euo pipefail
export LC_ALL=C
umask 077

die() { echo "deploy: $*" >&2; exit 1; }
usage='Usage: gallium/deploy.sh --out DIR --server HOST --client HOST [--connect SSH_DESTINATION] [--check]
DIR is a trusted completed GN build. --check stages and checks without switching links or launching.
HOST is local or [user@]host. Starts a fresh server and opens the desktop picker.
Stop any existing server first; see GALLIUM_RELEASE.md for migration.'
server='' client='' connect='' out='' check=no
while (($#)); do
  case $1 in
    --check) check=yes; shift ;;
    --out)
      [[ -z $out && -n ${2-} ]] || die 'expected one --out DIR'
      out=$2
      shift 2 ;;
    --server|--client|--connect)
      [[ ${2-} =~ ^([a-zA-Z0-9_][a-zA-Z0-9._-]*@)?[a-zA-Z0-9_][a-zA-Z0-9._-]*$ ]] || die "invalid destination for $1"
      key=${1#--}
      [[ -z ${!key} ]] || die "duplicate $1"
      printf -v "$key" '%s' "$2"
      shift 2 ;;
    -h|--help) echo "$usage"; exit ;;
    *) die "$usage" ;;
  esac
done
[[ -n $out && -n $server && -n $client ]] || die "$usage"
[[ $connect != local ]] || die '--connect requires an SSH destination'
if [[ -z $connect ]]; then
  if [[ $server == "$client" ]]; then connect=local; else connect=$server; fi
fi
((EUID != 0)) || die 'run as a normal user'

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
here=$(cd "$(dirname "$0")" && pwd)
protocol=$(sed -nE 's@^  return base::StrCat\(\{"(gallium/[0-9]+)\\t", build_id\}\);$@\1@p' "$here/protocol/session.cc")
[[ $protocol =~ ^gallium/[1-9][0-9]*$ ]] || die 'unknown handshake protocol'
build=$(sed -nE 's/^[[:space:]]*gallium_build_id[[:space:]]*=[[:space:]]*"([a-zA-Z0-9._-]+)"[[:space:]]*$/\1/p' "$out/args.gn")
[[ $build =~ ^[a-zA-Z0-9][a-zA-Z0-9._-]{9,127}$ ]] || die 'set a unique 10-128 character gallium_build_id'
grep -Fxq "#define BUILDFLAG_INTERNAL_GALLIUM_BUILD_ID() (\"$build\")" \
  "$out/gen/gallium/protocol/buildflags.h" || die 'stale GN buildflags'
for binary in gallium_server gallium_client; do
  if [[ ! -x $out/$binary ]] || ! grep -aFq "$build" "$out/$binary"; then
    die "missing or stale $binary ($build)"
  fi
done

mkdir -p "$tmp/provision/server"
cp "$here/server/gallium_bridge.py" "$tmp/provision/server/"
cp "$here/release/gallium" "$tmp/"
printf '%s\n' "$build" >"$tmp/VERSION"
runtime=(gallium_client gallium_server chrome_crashpad_handler
  icudtl.dat snapshot_blob.bin v8_context_snapshot.bin
  libEGL.so libGLESv2.so libvk_swiftshader.so libvulkan.so.1 vk_swiftshader_icd.json
  {content_shell,gallium_extensions,headless_command_resources,headless_lib_data,headless_lib_strings}.pak)
cp -L -- "${runtime[@]/#/"$out"/}" "$tmp/"
(cd "$tmp" && sha256sum VERSION gallium provision/server/gallium_bridge.py "${runtime[@]}" >SHA256SUMS)

ssh_args=(-T -oBatchMode=yes -oStrictHostKeyChecking=yes -oUpdateHostKeys=no
  -oVerifyHostKeyDNS=no -oPermitLocalCommand=no -oStdinNull=no -oClearAllForwardings=yes
  -oControlPath=none -oForwardAgent=no -oForwardX11=no -oForkAfterAuthentication=no
  -oEscapeChar=none -oConnectTimeout=15 -oServerAliveInterval=5 -oServerAliveCountMax=3 --)
on() {
  # Only fixed commands and the validated staging directory cross SSH.
  # shellcheck disable=SC2029
  if [[ $1 == local ]]; then bash -c "$2"; else ssh "${ssh_args[@]}" "$1" "$2"; fi
}

worker() {
  set -euo pipefail
  export LC_ALL=C
  umask 077
  ((EUID != 0)) || die 'use an unprivileged destination account'
  local base=$HOME/.local/opt/gallium-releases bin=$HOME/.local/bin home=$HOME/gallium
  local dir=$base/$work cli=$bin/gallium bridge=$home/gallium_bridge
  local role=$2 state
  local -a ctl=(systemctl --user)
  case $1 in
    prepare)
      [[ $(uname -sm) == 'Linux x86_64' ]] || die 'need Linux x86_64'
      command -v systemd-run >/dev/null
      python3 -I -c 'import sys; sys.exit(sys.version_info < (3,8))'
      if [[ $role != client ]]; then
        /usr/bin/python3 -I -c 'import sys; sys.exit(sys.version_info < (3,8))'
        state=$("${ctl[@]}" show --property=LoadState --value gallium.service)
        [[ $state == not-found && ! -e ${XDG_RUNTIME_DIR:-/run/user/$UID}/gallium/server.sock ]] ||
          die 'existing gallium.service or socket; stop or migrate first (GALLIUM_RELEASE.md)'
        mkdir -p "$home"
        [[ -O $home && ! -L $home && -z $(find "$home" -maxdepth 0 -perm /022) ]] || die "unsafe $home"
        check_link "$bridge" provision/server/gallium_bridge.py
      fi
      if [[ $role != server ]]; then
        "${ctl[@]}" show-environment | grep -E '^(WAYLAND_DISPLAY|DISPLAY)=.' >/dev/null || die 'no graphical user manager session'
        if [[ $connect != local ]]; then ssh "${ssh_args[@]}" "$connect" true </dev/null; fi
      fi
      mkdir -p "$base" "$bin"
      [[ -O $base && ! -L $base && -z $(find "$base" -maxdepth 0 -perm /022) ]] || die "unsafe $base"
      check_link "$cli" gallium
      mkdir "$dir"
      echo "Staging $role: $dir" ;;
    check)
      cd "$dir"
      sha256sum --check --quiet SHA256SUMS
      [[ $(./gallium --version) == "Gallium $build" ]] || die 'wrong CLI version'
      for file in gallium_server gallium_client; do
        if [[ ! -x $file ]] || ! grep -aFq "$build" "$file"; then die "wrong $file build"; fi
      done
      [[ -x chrome_crashpad_handler ]] || die 'missing crashpad handler'
      ldd ./gallium_{client,server} ./chrome_crashpad_handler ./*.so* >ldd.log
      if grep 'not found' ldd.log; then die 'missing runtime libraries'; fi
      rm ldd.log
      chmod 700 provision/server/gallium_bridge.py ;;
    install)
      link "$cli" gallium
      if [[ $role != client ]]; then link "$bridge" provision/server/gallium_bridge.py; fi ;;
    server)
      systemd-run --user --collect --service-type=exec --expand-environment=no \
        --unit=gallium-deploy.service -- "$cli" server
      for ((attempt=0; attempt<120; attempt++)); do
        if "${ctl[@]}" is-active --quiet gallium.service; then
          [[ $("${ctl[@]}" show --property=Type --value gallium.service) == notify ]] || die 'expected notify server'
          return
        fi
        "${ctl[@]}" is-active --quiet gallium-deploy.service || break
        sleep 1
      done
      die 'server not ready; check journalctl --user -u gallium-deploy -u gallium' ;;
    probe)
      local -a peer=("$bridge")
      # shellcheck disable=SC2088
      if [[ $connect != local ]]; then peer=(ssh "${ssh_args[@]}" "$connect" '~/gallium/gallium_bridge'); fi
      timeout 45 python3 -I - "$protocol" "$build" "${peer[@]}" <<'PY'
import subprocess, sys
identity = '\t'.join(sys.argv[1:3]).encode('ascii')
hello = b'hello\t' + identity
size = len(hello).to_bytes(2, 'big')
with subprocess.Popen(sys.argv[3:], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as peer:
    peer.stdin.write(size + hello)
    peer.stdin.flush()
    if peer.stdout.read(len(hello) + 2) != size + b'ready\t' + identity:
        sys.exit('Gallium handshake failed')
    peer.stdin.close()
    if peer.wait():
        sys.exit('Gallium bridge failed')
PY
      ;;
    desktop) systemd-run --user --collect --service-type=exec --expand-environment=no -- "$cli" desktop ;;
  esac
}

check_link() {
  if [[ -e $1 || -L $1 ]]; then
    local target release
    target=$(readlink "$1") || die "move existing $1 aside first"
    release=${target#"$base/"}
    release=${release%%/*}
    [[ $release =~ ^gallium-(local|v[0-9]+\.[0-9]+\.[0-9]+-linux-x86_64)\.[a-zA-Z0-9]+$ &&
       $target == "$base/$release/$2" ]] || die "move existing $1 aside first"
  fi
}
link() {
  check_link "$@"
  ln -sT "$dir/$2" "$1.$work"
  mv -Tf "$1.$work" "$1"
}
work=gallium-local.${tmp##*.}
[[ $work =~ ^[a-zA-Z0-9._-]+$ ]] || die 'invalid staging directory'
run() {
  {
    declare -f die check_link link worker
    declare -p work build protocol connect ssh_args
    echo "worker $2 $3"
  } | on "$1" 'bash -s'
}
stage() {
  run "$1" prepare "$2"
  tar -C "$tmp" -cf - . | on "$1" "tar -xf - -C ~/.local/opt/gallium-releases/$work"
  run "$1" check "$2"
}
if [[ $server == "$client" ]]; then
  stage "$server" both
else
  stage "$server" server
  stage "$client" client
fi
if [[ $check == yes ]]; then echo "Gallium $build staged; links unchanged"; exit; fi
if [[ $server != "$client" ]]; then run "$client" install client; fi
run "$server" install server
run "$server" server server
if [[ $connect == local ]]; then run "$server" probe server; else run "$client" probe client; fi
run "$client" desktop client
echo "Gallium $build ready; stop with systemctl --user stop gallium.service on $server"
