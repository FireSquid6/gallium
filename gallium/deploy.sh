#!/usr/bin/env bash
# Install one public Linux release on both hosts, without provisioning a service.
set -euo pipefail
export LC_ALL=C
umask 077

die() { echo "deploy: $*" >&2; exit 1; }
usage='Usage: gallium/deploy.sh --server HOST --client HOST [--connect SSH_DESTINATION]
HOST is local or [user@]host. Starts a fresh server and opens the desktop picker.
Stop any existing server first; see GALLIUM_RELEASE.md for migration.'
server='' client='' connect=''
while (($#)); do
  case $1 in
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
[[ -n $server && -n $client ]] || die "$usage"
[[ $connect != local ]] || die '--connect requires an SSH destination'
if [[ -z $connect ]]; then
  if [[ $server == "$client" ]]; then connect=local; else connect=$server; fi
fi
((EUID != 0)) || die 'run as a normal user'

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fetch=(curl -q -fsSL --proto '=https' --proto-redir '=https')
"${fetch[@]}" https://api.github.com/repos/FireSquid6/gallium/releases/latest >"$tmp/latest" ||
  die 'cannot fetch latest public FireSquid6/gallium release (none published yet or network/API failure)'
tag=$(jq -er '.tag_name | select(type == "string" and test("^v[0-9]+\\.[0-9]+\\.[0-9]+\\z"))' "$tmp/latest") || die 'expected a vX.Y.Z release'
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || die 'expected one release'
name=gallium-$tag-linux-x86_64
url=https://github.com/FireSquid6/gallium/releases/download/$tag
"${fetch[@]}" "$url/SHA256SUMS" >"$tmp/sums"
sha=$(awk -v file="$name.tar.gz" '$2 == file {if (NF != 2 || seen++) exit 1; print $1}' "$tmp/sums") || die 'invalid SHA256SUMS'
[[ $sha =~ ^[0-9a-f]{64}$ ]] || die "missing SHA256 for $name.tar.gz"
"${fetch[@]}" "$url/$name.tar.gz" >"$tmp/archive"
printf '%s  %s\n' "$sha" "$tmp/archive" | sha256sum -c - || die 'release checksum mismatch'

ssh_args=(-T -oBatchMode=yes -oStrictHostKeyChecking=yes -oUpdateHostKeys=no
  -oVerifyHostKeyDNS=no -oPermitLocalCommand=no -oStdinNull=no -oClearAllForwardings=yes
  -oControlPath=none -oForwardAgent=no -oForwardX11=no -oForkAfterAuthentication=no
  -oEscapeChar=none -oConnectTimeout=15 -oServerAliveInterval=5 -oServerAliveCountMax=3 --)
on() {
  # Only fixed commands and the validated release directory cross SSH.
  # shellcheck disable=SC2029
  if [[ $1 == local ]]; then bash -c "$2"; else ssh "${ssh_args[@]}" "$1" "$2"; fi
}

# Only regular files from package.sh, never archive-provided links or paths.
unpack() {
  python3 -I - "$name" <<'PY'
import pathlib, shutil, sys, tarfile
expected = set('''gallium gallium_client gallium_server VERSION LICENSE LICENSES.txt
GALLIUM_RELEASE.md args.gn chrome_crashpad_handler icudtl.dat snapshot_blob.bin
v8_context_snapshot.bin libEGL.so libGLESv2.so libvk_swiftshader.so libvulkan.so.1
vk_swiftshader_icd.json content_shell.pak headless_command_resources.pak
headless_lib_data.pak headless_lib_strings.pak gen/gallium/protocol/buildflags.h
provision/provision.sh provision/server/gallium.service provision/server/gallium_bridge.py
provision/protocol/session.cc'''.split())
with tarfile.open('archive', 'r|gz') as archive:
    for entry in archive:
        if entry.isdir():
            continue
        root, _, path = entry.name.partition('/')
        if root != sys.argv[1] or path not in expected or not entry.isfile():
            sys.exit('unexpected archive member: ' + repr(entry.name))
        expected.remove(path)
        dest = pathlib.Path(path)
        dest.parent.mkdir(parents=True, exist_ok=True)
        with dest.open('xb') as output:
            shutil.copyfileobj(archive.extractfile(entry), output)
        dest.chmod(0o700 if entry.mode & 0o100 else 0o600)
if expected:
    sys.exit('incomplete Gallium archive: ' + str(expected))
PY
}

worker() {
  set -euo pipefail
  export LC_ALL=C
  umask 077
  ((EUID != 0)) || die 'use an unprivileged destination account'
  local base=$HOME/.local/opt/gallium-releases bin=$HOME/.local/bin home=$HOME/gallium
  local dir=$base/$work cli=$bin/gallium bridge=$home/gallium_bridge
  local role=$2 build protocol state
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
      echo "$sha  archive" | sha256sum -c -
      unpack
      rm archive
      build=$(<VERSION)
      [[ $build == "$tag"-?* && $build =~ ^[a-zA-Z0-9._-]{10,128}$ && $(./gallium --version) == "Gallium $build" ]] || die 'wrong CLI version'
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
      cd "$dir"
      build=$(<VERSION)
      protocol=$(sed -nE 's@^  return base::StrCat\(\{"(gallium/[0-9]+)\\t", build_id\}\);$@\1@p' provision/protocol/session.cc)
      [[ $protocol =~ ^gallium/[1-9][0-9]*$ ]] || die 'unknown handshake protocol'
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
    [[ $release =~ ^gallium-v[0-9]+\.[0-9]+\.[0-9]+-linux-x86_64\.[a-zA-Z0-9]+$ &&
       $target == "$base/$release/$2" ]] || die "move existing $1 aside first"
  fi
}
link() {
  check_link "$@"
  ln -sT "$dir/$2" "$1.$work"
  mv -Tf "$1.$work" "$1"
}
work=$name.${tmp##*.}
[[ $work =~ ^[a-zA-Z0-9._-]+$ ]] || die 'invalid staging directory'
run() {
  {
    declare -f die unpack check_link link worker
    declare -p work sha tag name connect ssh_args
    echo "worker $2 $3"
  } | on "$1" 'bash -s'
}
stage() {
  run "$1" prepare "$2"
  on "$1" "cat > ~/.local/opt/gallium-releases/$work/archive" <"$tmp/archive"
  run "$1" check "$2"
}
if [[ $server == "$client" ]]; then
  stage "$server" both
else
  stage "$server" server
  stage "$client" client
  run "$client" install client
fi
run "$server" install server
run "$server" server server
if [[ $connect == local ]]; then run "$server" probe server; else run "$client" probe client; fi
run "$client" desktop client
echo "Gallium $tag ready; stop with systemctl --user stop gallium.service on $server"
