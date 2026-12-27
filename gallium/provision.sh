#!/usr/bin/env bash
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
set -euo pipefail
umask 077
export LC_ALL=C

usage() {
  echo 'Usage: gallium/provision.sh --out DIR --server HOST --client HOST --restart
                         [--connect SSH_DESTINATION] [--launch]
HOST is local or an OpenSSH alias/user@host. DIR is a trusted matching GN build.
--restart consents to stopping the server (all in-memory sessions are lost).
--connect is the server as seen from the client (required for a local server
and remote client). --launch requests the picker via the Wayland user manager.
See gallium/server/README.md for build, staging and recovery.'
}

die() { echo "deploy: $*" >&2; exit 1; }
server='' client='' out='' connect='' restart=no launch=no
while (($#)); do
  case $1 in
    --out|--server|--client|--connect)
      [[ -n ${2-} ]] || die "missing value for $1"
      printf -v "${1#--}" '%s' "$2"
      shift ;;
    --restart) restart=yes ;;
    --launch) launch=yes ;;
    -h|--help) usage; exit ;;
    *) die "unknown argument: $1" ;;
  esac
  shift
done
[[ $restart == yes && -n $out && -n $server && -n $client ]] || { usage >&2; exit 1; }
if [[ -z $connect ]]; then
  [[ $server != local || $client == local ]] || die 'provide --connect for the remote client'
  connect=$server
else
  [[ $connect != local ]] || die '--connect requires an SSH destination'
fi
for host in "$server" "$client" "$connect"; do
  [[ $host =~ ^([a-zA-Z0-9_][a-zA-Z0-9._-]*@)?[a-zA-Z0-9_][a-zA-Z0-9._-]*$ ]] || die "invalid host: $host"
done
ssh_args=(-T -oBatchMode=yes -oStrictHostKeyChecking=yes -oUpdateHostKeys=no
  -oVerifyHostKeyDNS=no -oPermitLocalCommand=no -oStdinNull=no -oClearAllForwardings=yes
  -oControlPath=none -oForwardAgent=no -oForwardX11=no -oForkAfterAuthentication=no
  -oEscapeChar=none -oConnectTimeout=15 -oServerAliveInterval=5 -oServerAliveCountMax=3 --)

here=$(cd "$(dirname "$0")" && pwd)
out=$(cd -- "$out" && pwd)
# Use the Identity prefix from the source paired with this bridge.
protocol=$(sed -nE 's@^  return base::StrCat\(\{"(gallium/[0-9]+)\\t", build_id\}\);$@\1@p' \
  "$here/protocol/session.cc")
[[ $protocol =~ ^gallium/[1-9][0-9]*$ ]] || die 'cannot identify the Gallium handshake version'
build=$(sed -nE 's/^[[:space:]]*gallium_build_id[[:space:]]*=[[:space:]]*"([a-zA-Z0-9._-]+)"[[:space:]]*$/\1/p' "$out/args.gn")
[[ $build =~ ^[a-zA-Z0-9][a-zA-Z0-9._-]{9,127}$ ]] || die 'set a unique 10-128 character gallium_build_id'
grep -Fxq "#define BUILDFLAG_INTERNAL_GALLIUM_BUILD_ID() (\"$build\")" \
  "$out/gen/gallium/protocol/buildflags.h" || die 'stale GN buildflags'
for binary in gallium_server gallium_client; do
  if [[ ! -x $out/$binary ]] || ! grep -aFq "$build" "$out/$binary"; then
    die "missing or stale $binary ($build)"
  fi
done
common=(chrome_crashpad_handler icudtl.dat snapshot_blob.bin v8_context_snapshot.bin
  libEGL.so libGLESv2.so libvk_swiftshader.so libvulkan.so.1 vk_swiftshader_icd.json)
server_files=(gallium_server gallium_extensions.pak headless_{command_resources,lib_data,lib_strings}.pak "${common[@]}")
client_files=(gallium_client content_shell.pak "${common[@]}")

# Run the same worker under Bash locally and over SSH. The transport carries
# only fixed commands and validated words; paths expand on the destination.
on() {
  local host=$1 command=$2
  # shellcheck disable=SC2029
  if [[ $host == local ]]; then bash -c "$command"; else ssh "${ssh_args[@]}" "$host" "$command"; fi
}

worker() {
  set -euo pipefail
  export LC_ALL=C
  umask 077
  ((EUID != 0)) || die 'use an unprivileged destination account'
  local action=$1 role=$2 work=$3 live=$HOME/gallium
  local unit=$HOME/.config/systemd/user/gallium.service
  local runtime=/run/user/$UID/gallium
  local -a service=(systemctl --user) files=("${server_files[@]}" gallium_bridge)
  if [[ $role == client ]]; then
    live=$HOME/.local/opt/gallium
    files=("${client_files[@]}")
  fi
  if [[ $action == prepare ]]; then
    mkdir -p "$live"
    [[ -O $live && ! -L $live ]] || die "unsafe install directory: $live"
    [[ -z $(find "$live" -maxdepth 0 -perm /022) ]] || die "group/world writable: $live"
    mkdir "$live/$work"
    cd "$live/$work"
    mkdir new old
    ln -sT "$work" ../.deploy-lock || die "deployment locked: $live/.deploy-lock"
    echo "$role staging and backup: $PWD"
    return
  fi
  cd "$live/$work"
  [[ $(readlink ../.deploy-lock) == "$work" ]] || die "lost lock: $PWD"
  case $action in
    check)
      (cd new && sha256sum --check --quiet SHA256SUMS)
      mv new/SHA256SUMS .
      [[ -x new/gallium_$role && -x new/chrome_crashpad_handler ]] || die "missing executable: $role"
      ldd "new/gallium_$role" new/chrome_crashpad_handler new/*.so* >ldd.log
      if grep 'not found' ldd.log; then die "missing $role libraries"; fi
      for file in "${files[@]}"; do
        [[ ! -L ../$file && ( ! -e ../$file || -f ../$file ) ]] || die "unexpected existing $file"
      done
      if [[ $role == client ]]; then
        command -v python3 >/dev/null || die 'client probe requires python3'
        command -v timeout >/dev/null || die 'client probe requires timeout'
        if [[ $connect != local ]]; then ssh "${ssh_args[@]}" "$connect" true; fi
        if [[ $launch == yes ]]; then
          command -v systemd-run >/dev/null || die 'need systemd-run'
          "${service[@]}" show-environment | grep '^WAYLAND_DISPLAY=.' >/dev/null || die 'no Wayland user session'
        fi
        return
      fi
      /usr/bin/python3 -I -c 'import sys; sys.exit(sys.version_info < (3,8))' || die 'need /usr/bin/python3 >= 3.8'
      chmod 700 new/gallium_bridge
      mkdir -p ../profile ../cache ../tmp
      load=$("${service[@]}" show --property=LoadState --value gallium.service)
      case $load in
        loaded) ;;
        not-found)
          [[ ! -e $unit && ! -L $unit ]] || die "cannot load existing $unit"
          mkdir -p "${unit%/*}"
          touch need-unit ;;
        *) die "gallium.service: $load" ;;
      esac ;;
    install)
      for file in "${files[@]}"; do
        if [[ -e ../$file ]]; then ln "../$file" old/; fi
      done
      if [[ $role == server ]]; then
        if [[ -e need-unit ]]; then
          ln -T new/gallium.service "$unit"
          touch created-unit
          "${service[@]}" daemon-reload
        fi
        state=$("${service[@]}" show --property=ActiveState --value gallium.service)
        case $state in
          active) touch was-active; "${service[@]}" stop gallium.service ;;
          inactive|failed) ;;
          *) die "unexpected service state: $state" ;;
        esac
      fi
      touch replacing
      for file in "${files[@]}"; do mv -T "new/$file" "../$file"; done
      if [[ $role == server ]]; then
        "${service[@]}" start gallium.service
        "${service[@]}" is-active --quiet gallium.service
        [[ $(stat -c '%u:%a:%F' "$runtime") == "$UID:700:directory" &&
           $(stat -c '%u:%a:%F' "$runtime/server.sock") == "$UID:600:socket" ]] || die 'unsafe or missing service socket'
      fi ;;
    probe)
      local -a bridge=("$HOME/gallium/gallium_bridge")
      # The remote shell expands the bridge path, never the client shell.
      # shellcheck disable=SC2088
      if [[ $connect != local ]]; then bridge=(ssh "${ssh_args[@]}" "$connect" '~/gallium/gallium_bridge'); fi
      timeout 45 python3 -I - "$protocol" "$build" "${bridge[@]}" <<'PY'
import subprocess, sys
identity = '\t'.join(sys.argv[1:3]).encode('ascii')
hello = b'hello\t' + identity
with subprocess.Popen(sys.argv[3:], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as peer:
    peer.stdin.write(len(hello).to_bytes(2, 'big') + hello)
    peer.stdin.flush()
    if peer.stdout.read(len(hello) + 2) != len(hello).to_bytes(2, 'big') + b'ready\t' + identity:
        sys.exit('Gallium handshake failed')
    peer.stdin.close()
    if peer.wait():
        sys.exit('Gallium bridge failed')
PY
      ;;
    rollback)
      if [[ -e replacing ]]; then
        if [[ $role == server ]]; then "${service[@]}" stop gallium.service; fi
        for file in "${files[@]}"; do
          if [[ -e new/$file ]]; then continue; fi
          if [[ -e old/$file ]]; then mv -T "old/$file" "../$file"; else rm -f "../$file"; fi
        done
      fi
      if [[ -e created-unit ]]; then rm "$unit"; "${service[@]}" daemon-reload; fi
      if [[ -e was-active ]]; then "${service[@]}" start gallium.service; fi ;;
    unlock) rm -rf new; rm ../.deploy-lock ;;
    launch) systemd-run --user --collect --property=Type=exec "$live/gallium_client" --ozone-platform=wayland ;;
  esac
}

tmp=$(mktemp -d)
work=.deploy.${tmp##*.}
run() {
  local action=$1 role=$2
  {
    declare -f die worker
    declare -p build protocol connect launch ssh_args server_files client_files
    echo "worker $action $role $work"
  } | on "${!role}" 'bash -s'
}

prepared=()
rollback=no
finish() {
  local status=$? role
  trap - EXIT
  set +e
  for role in "${prepared[@]}"; do
    if [[ $rollback == yes ]]; then
      echo "Rolling back $role" >&2
      run rollback "$role" || { echo "ROLLBACK FAILED: $role $work (lock retained)" >&2; continue; }
    fi
    run unlock "$role" || echo "Check $role lock for $work" >&2
  done
  rm -rf "$tmp"
  exit "$status"
}
trap finish EXIT
trap 'exit 1' INT TERM HUP

stage() {
  local role=$1 dir=gallium
  local -a files=("${server_files[@]}") extras=(gallium_bridge gallium.service)
  if [[ $role == client ]]; then
    dir=.local/opt/gallium
    files=("${client_files[@]}")
    extras=()
  fi
  (cd "$out" && sha256sum "${files[@]}") >"$tmp/SHA256SUMS"
  if [[ $role == server ]]; then
    cp "$here/server/gallium_bridge.py" "$tmp/gallium_bridge"
    cp "$here/server/gallium.service" "$tmp/"
    (cd "$tmp" && sha256sum "${extras[@]}") >>"$tmp/SHA256SUMS"
  fi
  run prepare "$role"
  prepared=("$role" "${prepared[@]}")
  tar -chf - -C "$out" "${files[@]}" -C "$tmp" SHA256SUMS "${extras[@]}" |
    on "${!role}" "tar -xf - -C ~/$dir/$work/new"
  run check "$role"
}

echo "$protocol $build: server=$server client=$client probe=$connect"
stage server
stage client
rollback=yes
run install client
run install server
run probe client
rollback=no
echo "Gallium $build ready"
if [[ $launch == yes ]]; then run launch client; fi
