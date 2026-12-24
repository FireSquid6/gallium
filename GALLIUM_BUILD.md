# Linux baseline (milestone 0)

Build upstream `//headless:headless_shell` and `//content/shell:content_shell` together on x86-64 `desktop`. These are independent Chromium smoke tests, not a Gallium connection. See [upstream Linux setup](docs/linux/build_instructions.md). Use Bash, Git, Python 3, curl, rsync, jq, OpenSSH and `adm`. Use the Chromium-provided compiler, sysroot, GN and build tools; no global installation or changes to sandbox policy.

## Build

Run from the existing Gallium checkout containing Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7` (main position 1781841). The second checkout is independent; no hardlinks, alternates or sync in the original. Use a fresh workspace for initial setup. The depot_tools revision is the gitlink in this Chromium revision.

```bash
(
set -eu
repo=$PWD
source gallium/build-env.sh
cd "$GALLIUM_ROOT/workspace"
git clone --no-local --depth 1 "$repo" src
rev=403c7a6d1e95965897f43af8fd83f51db11316a7
git -C src remote set-url origin https://chromium.googlesource.com/chromium/src.git
git -C src cat-file -e "$rev" || git -C src fetch --depth 1 origin "$rev"
git -C src checkout --detach "$rev"
git clone --depth 1 https://chromium.googlesource.com/chromium/tools/depot_tools.git
git -C depot_tools fetch --depth 1 origin f16280dcfa3b87960a46ddd57f019f0f6a66c683
git -C depot_tools checkout --detach f16280dcfa3b87960a46ddd57f019f0f6a66c683
gclient config --name src --unmanaged --cache-dir none https://chromium.googlesource.com/chromium/src.git
)
```

Repeatable sync and build (disable full-history mirrors for shallow sync; keep the build HOME separate from the login HOME):

```bash
(
set -eu
source gallium/build-env.sh
cd "$GALLIUM_ROOT/workspace"
gclient sync --no-history --nohooks -j8
gclient runhooks
cd src
ensure_bootstrap
gn gen out/Gallium --fail-on-unused-args --args='is_debug=false is_component_build=false symbol_level=0 target_cpu="x64" ozone_platform_wayland=true ozone_platform_headless=true use_remoteexec=false'
autoninja -C out/Gallium -j 8 headless_shell content_shell
for dir in . third_party/llvm-build out/Gallium "$XDG_CACHE_HOME" "$TMPDIR"; do
  findmnt -T "$dir"
  du -sh "$dir"
done
)
```

## Server smoke

Run from the normal desktop login shell, **outside** the build environment. Use the configured SSH account and its existing host-key checks. Stage only the executable and its runtime data/libraries in a fresh directory. `minibox-one` restricts unprivileged user namespace mappings; use its already installed root-owned Chrome sandbox helper (API 1). Stop on sandbox errors; do not change host policy.

```bash
(
set -eu
cd /data/gallium/workspace/src/out/Gallium
host=firesquid@minibox-one
remote=$(ssh -T -o BatchMode=yes "$host" 'umask 077; mkdir -p ~/gallium && mktemp -d ~/gallium/baseline.XXXXXXXX')
rsync -rtp -e 'ssh -T -o BatchMode=yes' headless_shell chrome_crashpad_handler \
  headless_{lib_data,lib_strings,command_resources}.pak icudtl.dat \
  snapshot_blob.bin v8_context_snapshot.bin libEGL.so libGLESv2.so \
  libvk_swiftshader.so vk_swiftshader_icd.json libvulkan.so.1 "$host:$remote/"
ssh -T -o BatchMode=yes "$host" bash -se -- "$remote" <<'REMOTE'
cd "$1"
unset DISPLAY WAYLAND_DISPLAY
export HOME=$PWD XDG_CACHE_HOME=$PWD/cache TMPDIR=$PWD/tmp
mkdir -p "$XDG_CACHE_HOME" "$TMPDIR"
export CHROME_DEVEL_SANDBOX=/opt/google/chrome/chrome-sandbox
test "$(stat -c '%u:%a' "$CHROME_DEVEL_SANDBOX")" = 0:4755
ldd ./headless_shell ./chrome_crashpad_handler ./*.so* >ldd.log
if grep 'not found' ldd.log; then exit 1; fi
./headless_shell --user-data-dir="$PWD/profile" --dump-dom \
  'data:text/html,<body><script>document.body.textContent=6*7</script>' >dom.html 2>server.log
grep -F '<body>42</body>' dom.html
pwd
REMOTE
)
```

## Client smoke

Run in place beside the generated client resources on `desktop`. Wait for the test page title, inspect the saved screenshot for **Gallium Wayland** and check both logs. This verifies a disposable Wayland session, not physical GPU behavior.

```bash
(
set -eu
out=/data/gallium/workspace/src/out/Gallium
evidence=$(mktemp -d /data/gallium/wayland.XXXXXXXX)
echo "$evidence"
session=$(adm create)
id=$(jq -er .id <<<"$session")
trap 'adm destroy "$id"' EXIT
dir=$(jq -er .directory <<<"$session")
adm exec "$id" "$out/content_shell" --ozone-platform=wayland \
  'data:text/html,<title>Gallium Wayland</title><h1>Gallium Wayland</h1>'
adm wait-window "$id" --title 'Gallium Wayland' >"$evidence/window.json"
adm screenshot "$id" "$evidence/client.png"
cp "$dir/apps.log" "$dir/compositor.log" "$evidence/"
)
```
