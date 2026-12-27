#!/usr/bin/env bash
# Run in a fresh Actions workspace containing the tagged fork in src/.
set -euo pipefail
[[ $GITHUB_REF_NAME =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]
[[ $(git -C src rev-parse HEAD) == "$GITHUB_SHA" ]]
build=$GITHUB_REF_NAME-$GITHUB_SHA-$GITHUB_RUN_ID.$GITHUB_RUN_ATTEMPT
[[ ${#build} -le 128 ]]
export DEPOT_TOOLS_UPDATE=0 PATH="$PWD/depot_tools:$PATH"
export HOME=$PWD/home TMPDIR=$PWD/tmp
mkdir "$HOME" "$TMPDIR"
revision=$(git -C src rev-parse HEAD:third_party/depot_tools)
git init -q depot_tools
git -C depot_tools fetch --depth=1 https://chromium.googlesource.com/chromium/tools/depot_tools.git "$revision"
git -C depot_tools checkout --detach "$revision"
ensure_bootstrap
# Unmanaged src stays at the fork commit; DEPS URLs resolve against Chromium.
upstream=https://chromium.googlesource.com/chromium/src.git
git -C src remote set-url origin "$upstream"
gclient config --name src --unmanaged --cache-dir none "$upstream"
gclient sync --no-history --nohooks -j8
gclient runhooks
cd src
[[ $(git rev-parse HEAD) == "$GITHUB_SHA" ]]
out=out/Gallium
mkdir -p "$out"
cat > "$out/args.gn" <<EOF
is_debug = false
is_component_build = false
symbol_level = 0
target_cpu = "x64"
ozone_platform_wayland = true
ozone_platform_headless = true
use_remoteexec = false
root_extra_deps = [ "//gallium" ]
gallium_build_id = "$build"
EOF
gn gen "$out" --fail-on-unused-args
autoninja -C "$out" -j 32 gallium
for suite in client server protocol extension; do "$out/gallium_${suite}_unittests"; done
python3 gallium/server/bridge_test.py
gallium/provision_test.sh
gallium/release/test.sh
python3 tools/licenses/licenses.py license_file --gn-out-dir "$out" --gn-target //gallium:gallium "$out/LICENSES.txt"
gallium/release/package.sh "$out" "$GITHUB_REF_NAME" "$build" ../dist
cd ../dist
sha256sum -c SHA256SUMS
# Preload the exact fixed-output source before its release URL exists.
nix-store --add-fixed sha256 ./*-linux-x86_64.tar.gz
mkdir ../check
tar -xzf ./*-flake.tar.gz -C ../check --strip-components=1
nix flake check "path:$PWD/../check"
[[ $(nix run "path:$PWD/../check" -- --version) == "Gallium $build" ]]
