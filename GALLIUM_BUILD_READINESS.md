# R2 build readiness — blocked

At `4443edd3d0ac4ffaf4f9fa298c4ce96c95ccedec` on `fix/rendering-prefetched-scroll`, **no approved provisioned Linux build workspace was reachable**. The documented `desktop` workspace is unverified, not known missing. Neither accessible Linux machine offers a safe project-supported cold setup. Stopped before installation, sync, implementation or tests. No service, listener, namespace or deployment changes.

## What would unblock R2

1. Restore trusted noninteractive access to `desktop` and confirm exclusive handoff of mounted `/data/gallium/workspace` (including `src` and sibling `depot_tools`), cache and temp space. Alternatively provide an approved, provisioned Linux x86-64 builder and exact paths with sufficient executable SSD space. Require the full task revision, pinned tools, DEPS and hooks, not a deployed pair or the upstream-only baseline. Recheck these before use; follow [R1's verification procedure](GALLIUM_RENDERING_SCROLL_PLAN.md#verification-evidence-and-safe-next-steps) with a fresh matched build ID and all three native suites.
2. Designate a separate sandbox-capable test host or unused test UID with a free private runtime and trusted SSH bridge, or supply an approved isolated mount setup for **both** server and bridge. Do not reuse minibox-one's live UID 1000 endpoint. No runtime route has been approved or tested here.

## Read-only discovery

Local checkout: `pwd; git status -sb; git rev-parse HEAD` → `/home/firesquid/worktrees/gallium/fix/rendering-prefetched-scroll`, clean at the revision above. `hostname; uname -sm; id -u` → `minibox-one`, `Linux x86_64`, `1000`.

```bash
hc machine ls
hc exec --on desktop --timeout 8 uname -sm
ssh -nT -oBatchMode=yes -oStrictHostKeyChecking=yes -oClearAllForwardings=yes -oForwardAgent=no -oControlPath=none -oUpdateHostKeys=no -oConnectTimeout=6 firesquid@desktop 'uname -sm; mountpoint /data; df -h /data; stat -c "%F %n" /data/gallium/workspace/src/out/Gallium'
hc exec --on deisslaptop --timeout 10 uname -sm
hc exec --on mac-mini --timeout 10 uname -sm
```

`desktop` unreachable (Herdr exit 5, SSH exit 255, both report port 22 connection timeout); no remote filesystem result. The two connected machines returned `Linux x86_64` and `Darwin arm64` respectively. Excluded the Mac.

```bash
# minibox-one, from this worktree
df -hl -x tmpfs -x devtmpfs -x squashfs; lsblk -o TYPE,SIZE,ROTA,MOUNTPOINT -e7; nproc; free -h
PATH="$HOME/.nix-profile/bin:/nix/var/nix/profiles/default/bin:$PATH"
for t in gn gclient autoninja ninja; do command -v "$t" || echo "missing $t"; done
mountpoint /data; stat -c '%F %n' /data/gallium/workspace/{.gclient,depot_tools,src,src/out/Gallium} out buildtools/linux64/gn third_party/llvm-build/Release+Asserts/bin/clang++ build/linux/debian_bullseye_amd64-sysroot
ls -A third_party/{depot_tools,skia}; git ls-tree HEAD third_party/depot_tools third_party/skia
```

`/` 228 GiB available on nonrotating storage; `/archive` 1.3 TiB available **rotational**. 8 CPUs, 14 GiB RAM, 4 GiB swap (181 MiB free). `/data` and all `stat` targets absent; both gitlink directories empty. Only `/usr/bin/ninja` found among the four tools. [Project disk layout](GALLIUM_PLAN.md#0-get-a-reproducible-linux-build-on-both-machines) explicitly excludes `/archive` and reserves minibox-one for runtime staging, not build trees, caches or toolchains. `gallium/build-env.sh` requires a mounted `/data` and creates directories; inspected, not sourced.

```bash
hc exec --on deisslaptop --timeout 12 bash --noprofile --norc -c '
pwd; df -hl -x tmpfs -x devtmpfs -x squashfs; lsblk -o TYPE,SIZE,ROTA,MOUNTPOINT -e7; nproc; free -h
mountpoint /data; stat -c "%F %n" /data/gallium/workspace/{.gclient,depot_tools,src,src/out/Gallium}
PATH="$HOME/.nix-profile/bin:/nix/var/nix/profiles/default/bin:$PATH"
for t in gn gclient autoninja ninja; do command -v "$t" || echo "missing $t"; done
find "$HOME" /opt /mnt -xdev -maxdepth 7 \( -name .git -o -name .ssh -o -name .pi -o -name .mozilla -o -name .gnupg -o -name .config \) -prune -o \( -name .gclient -o -name depot_tools -o -name gallium_client -o -name gallium_server_unittests -o -path "*/buildtools/linux64/gn" -o -name "[Gg]allium" \) -print
'
```

`/home/firesquid`; NVMe root 72 GiB available, 12 CPUs, 30 GiB RAM, no swap. A 541.6 GiB partition had no mount point; not available workspace. `/data` and all `stat` targets absent. Only `/home/firesquid/.nix-profile/bin/ninja` found. Bounded search returned installed state, launcher and clients (including `/home/firesquid/.local/opt/gallium/gallium_client` and release/rollback copies), no matching workspace markers or server suite. `find` exited 1: `/opt/containerd` permission denied; no escalation. No binary executed or assumed to match.

## Why not bootstrap locally or use the installed server?

- [Chromium's generic minimum](docs/linux/build_instructions.md#system-requirements) is 100 GB free. [Gallium's cold release estimate](GALLIUM_RELEASE.md#publishing-prerequisites) is roughly 400 GiB, **not** a measured minimum for an incremental build. Laptop storage falls below even the former. Minibox-one exceeds the former but lacks the required mount, approved build role and safe resource headroom beside the live server.
- First missing prerequisite: `depot_tools` gitlink `f16280dcfa3b87960a46ddd57f019f0f6a66c683` for `gclient` and `autoninja`. [Build recipe](GALLIUM_BUILD.md) and `gallium/release/build.sh:8–39` require a separate workspace, updates disabled, shallow unmanaged sync and hooks, Chromium compiler/sysroot and GN (`DEPS:585,1206–1214`, CIPD `git_revision:3592282f644d1cad80a621d2789de2b6cf6ce16a`), with Skia gitlink `d1629f1ddf1ebeba30807245e873fe2246776935`. `flake.nix:11–16` supplies release tools, not this SDK. A PATH correction cannot populate it; fetching/installing outside the approved workspace or substituting host Ninja is not a remedy.
- R1 recorded a live `/run/user/1000/gallium/server.sock`; this check did not probe it. `gallium/server/server_main.cc:509–522,554–558` and `gallium/server/gallium_bridge.py:49–75` derive the socket from UID, not HOME or XDG. `gallium/client/ssh_command.cc:46` fixes `~/gallium/gallium_bridge`. `adm` alone isolates the display, not that path. The [WebGL record](gallium/fixtures/media-rendering/WEBGL.md#recorded-run-before-element-placeholders) describes private bind mounts of one scratch socket directory for both processes with installed PID and socket inode unchanged. It does not establish permission or a working wrapper here. Never redirect the live bridge or mount over the host runtime.

## SSH alias follow-up

`ssh -G` showed no alternate target or proxy for either name. `getent ahosts desktop` returned only the previously timed-out Tailscale route; `getent ahosts kotoko` returned no address (exit 2), and `kotoko` had no matching known-host entry. No distinct trusted route was configured, so no SSH connection was retried. `/data/gallium/workspace` remains unverified. Restore trusted noninteractive SSH access to `desktop` and confirm exclusive workspace handoff before use.
