#!/usr/bin/env bash
# Run from src after building and generating LICENSES.txt in the GN output.
set -euo pipefail
out=$1 tag=$2 build=$3 dest=$4
[[ $tag =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ && $build == "$tag"-* && $build =~ ^[a-zA-Z0-9._-]{10,128}$ ]]
flags=gen/gallium/protocol/buildflags.h
grep -Fxq "#define BUILDFLAG_INTERNAL_GALLIUM_BUILD_ID() (\"$build\")" "$out/$flags"
for binary in gallium_client gallium_server; do
  if [[ ! -x $out/$binary ]] || ! grep -aFq "$build" "$out/$binary"; then
    echo "Missing or stale $binary ($build)" >&2
    exit 1
  fi
done

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
name=gallium-$tag-linux-x86_64
bundle=$stage/$name
flake=gallium-$tag-flake
mkdir -p "$dest" "$bundle/gen/gallium/protocol" "$bundle/provision"/{server,protocol} "$stage/$flake"
cp -L "$out"/{gallium_client,gallium_server,chrome_crashpad_handler,LICENSES.txt,args.gn} \
  "$out"/{icudtl.dat,snapshot_blob.bin,v8_context_snapshot.bin} \
  "$out"/{libEGL.so,libGLESv2.so,libvk_swiftshader.so,libvulkan.so.1,vk_swiftshader_icd.json} \
  "$out"/{content_shell,gallium_extensions,headless_command_resources,headless_lib_data,headless_lib_strings}.pak "$bundle/"
cp "$out/$flags" "$bundle/$flags"
cp gallium/release/gallium LICENSE GALLIUM_RELEASE.md "$bundle/"
cp gallium/provision.sh "$bundle/provision/"
cp gallium/server/{gallium.service,gallium_bridge.py} "$bundle/provision/server/"
cp gallium/protocol/session.cc "$bundle/provision/protocol/"
printf '%s\n' "$build" > "$bundle/VERSION"
[[ $("$bundle/gallium" --version) == "Gallium $build" ]]

archive() {
  tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -C "$stage" -cf - "$1" |
    gzip -n -1 > "$dest/$1.tar.gz"
}
archive "$name"
cp flake.nix flake.lock "$stage/$flake/"
sha=$(sha256sum < "$dest/$name.tar.gz")
jq -n --arg version "${tag#v}" --arg sha256 "${sha%% *}" \
  --arg url "https://github.com/${GITHUB_REPOSITORY:?}/releases/download/$tag/$name.tar.gz" \
  '{version: $version, sha256: $sha256, url: $url}' > "$stage/$flake/release.json"
archive "$flake"
(cd "$dest" && sha256sum "$name.tar.gz" "$flake.tar.gz" > SHA256SUMS)
