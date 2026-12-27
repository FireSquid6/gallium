#!/usr/bin/env bash
# Test the extracted archive without opening a display or contacting systemd.
set -euo pipefail
repo=$PWD
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export HOME="$root/test home" XDG_RUNTIME_DIR=$root/run PATH=$root/bin:$PATH
out=$root/out
mkdir -p "$root/bin" "$out/gen/gallium/protocol"
echo 'gallium_build_id = "v1.2.3-fixture"' > "$out/args.gn"
echo '#define BUILDFLAG_INTERNAL_GALLIUM_BUILD_ID() ("v1.2.3-fixture")' > "$out/gen/gallium/protocol/buildflags.h"
touch "$out"/{chrome_crashpad_handler,icudtl.dat,snapshot_blob.bin,v8_context_snapshot.bin,LICENSES.txt} \
  "$out"/{libEGL.so,libGLESv2.so,libvk_swiftshader.so,libvulkan.so.1,vk_swiftshader_icd.json} \
  "$out"/{content_shell,gallium_extensions,headless_command_resources,headless_lib_data,headless_lib_strings}.pak
cat > "$out/gallium_client" <<'SH'
#!/usr/bin/env bash
# v1.2.3-fixture
printf '%s:%d' "${0##*/}" "$#"
for arg; do printf '<%s>' "$arg"; done
SH
cp "$out/gallium_client" "$out/gallium_server"
cat > "$root/bin/systemd-run" <<'SH'
#!/usr/bin/env bash
set -eu
[[ $* == *'--unit=gallium.service --wait --collect'* && $* == *'--service-type=notify --property=RuntimeDirectory=gallium'* ]]
while [[ $1 != -- ]]; do shift; done
shift
exec "$@"
SH
cat > "$root/bin/systemctl" <<'SH'
#!/usr/bin/env bash
echo "${UNIT_STATE:-not-found}"
SH
chmod +x "$out/chrome_crashpad_handler" "$out"/gallium_{client,server} "$root/bin"/*
GITHUB_REPOSITORY=example/gallium gallium/release/package.sh "$out" v1.2.3 v1.2.3-fixture "$root"
cd "$root"
sha256sum -c SHA256SUMS
for file in *.tar.gz; do tar -xzf "$file"; done
bundle=$root/gallium-v1.2.3-linux-x86_64
[[ $(jq -r .sha256 gallium-v1.2.3-flake/release.json) == "$(sha256sum < "$bundle.tar.gz" | cut -d' ' -f1)" ]]
[[ -x $bundle/provision/provision.sh && -f $bundle/provision/server/gallium.service && -f $bundle/provision/server/gallium_bridge.py ]]
[[ -f $bundle/gallium_extensions.pak && ! -x $bundle/gallium_extensions.pak ]]
ln -s "$bundle/gallium" bin/gallium
[[ $(gallium --help) == *desktop*server* ]]
[[ $(gallium --version) == 'Gallium v1.2.3-fixture' ]]
[[ $(gallium) == gallium_client:0 ]]
[[ $(gallium --ozone-platform=wayland) == 'gallium_client:1<--ozone-platform=wayland>' ]]
[[ $(gallium desktop 'a b' '') == 'gallium_client:2<a b><>' ]]
[[ $(gallium server '--flag=a b' "\$HOME") == "gallium_server:3<--user-data-dir=$HOME/gallium/profile><--flag=a b><\$HOME>" ]]
if UNIT_STATE=loaded gallium server; then exit 1; fi
"$repo/gallium/deploy_test.sh" "$root"
