# Gallium Linux build

Build both x86-64 binaries and the three native suites on `minibox-one`. Use a dedicated executable SSD directory outside the source tree, **not** `/archive` or the installed service directory. The default is `$HOME/gallium-build`; to override, export `GALLIUM_ROOT` as an absolute path without whitespace or colons **before** sourcing the script. `workspace/` holds the checkout and tools, `cache/` the isolated build HOME and caches, and `tmp/` temporary files. Source only in build subshells, not login/SSH shells.

See [Chromium prerequisites](docs/linux/build_instructions.md). Use Bash, Git, Python 3, curl and Linux build tools. Supply missing project tools via the locked local Nix development shell; use pinned Chromium GN, compiler, sysroot and builders, not system replacements. No global installs, policy changes or mounts. Check `df -h`, `df -i`, `free -h` and `du -sh "$GALLIUM_ROOT"` throughout sync and build. Start with 1–2 jobs, reduce to one under pressure and stop before exhausting disk or memory. [Release runner estimates](GALLIUM_RELEASE.md#publishing-prerequisites) aren't local minimums.

## Bootstrap once

From the trusted fork root, use a fresh workspace with exclusive ownership. This builds **committed HEAD**, not uncommitted work or a `gallium/` overlay on upstream. `git fetch` copies the snapshot without shared objects. The unmanaged solution's origin is for resolving Chromium DEPS, not selecting the source revision. Stop on failure; don't reinitialize a partial checkout blindly.

```bash
(
set -euo pipefail
repo=$PWD
rev=$(git rev-parse HEAD)
tools=$(git rev-parse "$rev:third_party/depot_tools")
source gallium/build-env.sh
export GIT_TERMINAL_PROMPT=0 GOMAXPROCS=2
cd "$GALLIUM_ROOT/workspace"
test ! -e src && test ! -e depot_tools && test ! -e .gclient || exit 1
upstream=https://chromium.googlesource.com/chromium/src.git
git init -q src
git -c pack.threads=2 -C src fetch --no-tags --depth=1 "$repo" "$rev"
git -C src checkout -q --detach "$rev"
git -C src remote add origin "$upstream"
git init -q depot_tools
git -C depot_tools fetch --depth=1 https://chromium.googlesource.com/chromium/tools/depot_tools.git "$tools"
git -C depot_tools checkout --detach "$tools"
ensure_bootstrap
gclient config --name src --unmanaged --cache-dir none --custom-var 'checkout_configuration="small"' "$upstream"
printf '%s\n' 'target_os = ["linux"]' 'target_os_only = True' 'target_cpu = ["x64"]' 'target_cpu_only = True' >> .gclient
)
```

## Sync and build

From the same fork root, with the workspace still at the matching revision. Keep build logs outside `out/`. On subsequent builds review any differences first; never overwrite another user's edits. If changing revision, update the independent snapshot and its gitlink pin together, resync and rerun hooks. Preserve prior evidence and choose a new build ID for every pair.

```bash
(
set -euo pipefail
rev=$(git rev-parse HEAD)
source gallium/build-env.sh
export GIT_TERMINAL_PROMPT=0 GOMAXPROCS=2
cd "$GALLIUM_ROOT/workspace"
test "$(git -C src rev-parse HEAD)" = "$rev"
test "$(git -C depot_tools rev-parse HEAD)" = "$(git -C src rev-parse HEAD:third_party/depot_tools)"
gclient sync --no-history --nohooks -j2
gclient runhooks -j2
cd src
test "$(git rev-parse HEAD)" = "$rev"
# Default hooks filter for upstream Change-Id and can leave a zero commit
# time in a shallow fork. That produces a negative DevTools timestamp.
python3 build/util/lastchange.py --filter=. -o build/util/LASTCHANGE
python3 build/util/lastchange.py --filter=. -m GPU_LISTS_VERSION --revision-id-only --header gpu/config/gpu_lists_version.h
grep -Fx "LASTCHANGE=$rev" build/util/LASTCHANGE
test "$(<build/util/LASTCHANGE.committime)" = "$(git log -1 --format=%ct)"
out=out/Gallium
mkdir -p "$out"
evidence=$(mktemp -d "$GALLIUM_ROOT/build.XXXXXXXX")
build=${rev:0:12}-${evidence##*/}
cat > "$out/args.gn" <<EOF
is_debug = false
is_component_build = false
symbol_level = 0
target_cpu = "x64"
ozone_platform_wayland = true
ozone_platform_headless = true
use_remoteexec = false
concurrent_links = 1
root_extra_deps = [ "//gallium" ]
gallium_build_id = "$build"
EOF
cp "$out/args.gn" "$evidence/"
gn gen "$out" --threads=2 --fail-on-unused-args
gn check "$out" '//gallium/*' --threads=2
grep -A1 '^pool build_toolchain_link_pool$' "$out/build.ninja" | grep -Fx '  depth = 1'
autoninja -C "$out" -j 2 gallium
for suite in client server protocol; do
  "$out/gallium_${suite}_unittests" --test-launcher-jobs=2
done
python3 -B gallium/server/bridge_test.py -v
sha256sum "$out"/gallium_{server,client,*_unittests} > "$evidence/SHA256SUMS"
)
```

## Isolated two-machine checks

Native builds do not need a running server. **Never reuse, connect to, replace or stop the occupied UID 1000 socket or installed bridge on minibox-one.** Before any runtime transfer require an approved private namespace for **both** owned server and SSH bridge, or a dedicated free test host/account. Verify the socket path, disposable profile and bridge destination; changing HOME, XDG or using `adm` alone does not isolate `/run/user/<uid>/gallium/server.sock`. Preserve Chromium's sandbox and site isolation. Don't use deployment or provisioning scripts for this staging.

From a normal login, verify the ID in `args.gn`, generated buildflags and both binaries as in [deploy.sh](gallium/deploy.sh). Keep the output unchanged. With trusted strict noninteractive SSH and no agent forwarding, send only the matching client and required runtime files (see [provision.sh](gallium/provision.sh)) to a new private directory on `deisslaptop`. Verify SHA-256 and `ldd` at destination; don't switch installed links or copy credentials. Run the matching server headlessly with fresh private state; require explicit readiness and matching bridge hello. Use a fresh [client adm session](gallium/client/README.md#checks), inspect screenshots and logs, and clean up only owned sessions and processes.

Historical milestone 0 used upstream `headless_shell` and `content_shell` at Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7`. Those [smoke results and paths](GALLIUM_PLAN.md#0-get-a-reproducible-linux-build-on-both-machines) do not validate a current fork build. Neither upstream shell nor a full Chrome/release build is required above.
