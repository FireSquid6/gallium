#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export HOME=$root/login GIT_CACHE_PATH=$root/mirror
unset GALLIUM_ROOT

check_env() (
  source ./build-env.sh
  [[ $GALLIUM_ROOT == "$1" && $HOME == "$1/cache/home" ]]
  [[ $TMPDIR == "$1/tmp" && $CIPD_CACHE_DIR == "$1/cache/cipd" ]]
  [[ ! -v GIT_CACHE_PATH && $DEPOT_TOOLS_UPDATE == 0 ]]
  [[ -d $HOME && -d $TMPDIR && -d $CIPD_CACHE_DIR && -d $1/workspace ]]
  mkdir "$1/workspace/depot_tools"
  touch "$1/workspace/depot_tools/gclient"
  chmod +x "$1/workspace/depot_tools/gclient"
  [[ $(command -v gclient) == "$1/workspace/depot_tools/gclient" ]]
)
check_env "$root/login/gallium-build"
GALLIUM_ROOT=$root/custom check_env "$root/custom"
for invalid in relative "$root/no space" "$root/a:b"; do
  if (GALLIUM_ROOT=$invalid; source ./build-env.sh) 2>/dev/null; then
    echo "accepted invalid build root: $invalid" >&2
    exit 1
  fi
done
