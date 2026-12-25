# R2B — local builder on minibox-one

The user authorized building locally; the former desktop-only layout is superseded. See [current build instructions](GALLIUM_BUILD.md) for the exact Bash recipe. This prerequisite tests the **unmodified product baseline** only. No rendering, scrolling or live-session result is implied.

## Local inputs and checks

- Source `/home/firesquid/worktrees/gallium/fix/rendering-prefetched-scroll` at `a3c8b1de8101f8b4d32d431e3cdde8b268ee8409`. Separate, depth-one unmanaged `src` (tree `2321c8ec954738577768de8bb45fe51e26c4a145`) and sibling `depot_tools` under `/home/firesquid/gallium-build/workspace`. No overlay or alternates. Build HOME `/home/firesquid/gallium-build/cache/home`, temp `/home/firesquid/gallium-build/tmp`. Output `/home/firesquid/gallium-build/workspace/src/out/Gallium`, ID `a3c8b1de8101-build.jeBe9XYR`.
- `ensure_bootstrap`, `gclient sync --no-history --nohooks -j2`, `gclient runhooks -j2` exited 0. Linux x64 only, `checkout_configuration="small"`, cache mirrors disabled. Gitlink and installed depot_tools `f16280dcfa3b87960a46ddd57f019f0f6a66c683`, Skia `d1629f1ddf1ebeba30807245e873fe2246776935`, V8 `82e0c9345f7091dd1ac8a763952c29925807df08`. DEPS SHA-256 `e3adb768d769c1e085d9a0f8773ebe38898816949fd240c68a7042510e4f58b4`. The depth-one fork lacks an upstream `Change-Id`; `lastchange.py` logged the zero revision fallback for LASTCHANGE and GPU lists. Verified `src` HEAD after hooks; use the explicit pair ID, not LASTCHANGE, for matching.
- `buildtools/linux64/gn --version` → 2675 (`3592282f644d`); `third_party/llvm-build/Release+Asserts/bin/clang++ --version` → 24.0.0git (`87a9299d09d9eed3c6f2c3d652b231ae208b8a13`). DEPS `build/linux/debian_bullseye_amd64-sysroot` object `f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e`.
- `gn gen out/Gallium --threads=2 --fail-on-unused-args` → 38,593 targets from 5,259 files; `gn check out/Gallium '//gallium/*' --threads=2` → Header dependency check OK. Local `bootstrap.log`, `sync.log` under `/home/firesquid/gallium-build/`; `args.gn`, `gn.log`, `build.log` under `/home/firesquid/gallium-build/build.jeBe9XYR/`.
- First `autoninja -C out/Gallium -j 2 gallium` exited 1: two DevTools CSS actions rejected `--build-timestamp -2142000` because fallback commit time was zero. Ran `python3 build/util/lastchange.py --filter=. -o build/util/LASTCHANGE` and `python3 build/util/lastchange.py --filter=. -m GPU_LISTS_VERSION --revision-id-only --header gpu/config/gpu_lists_version.h` in `src` after hooks as in the corrected recipe. Verified HEAD and timestamp `1798171939`, repeated GN gen/check successfully and resumed the same command offline (Siso `-local_jobs=2`); both failed actions now passed (`build2.log`). Initial root space 228 GiB free; 195 GiB after generation, ~10 GiB available RAM and nearly all 4 GiB swap used.

## Handoff — compilation still running, not a native test pass

- For handoff, interrupted only the owned Siso foreground job in `t1kf` (intentional exit 1 at 1h53m30s: 18,116 done, **0 failed**, 39,437 remaining). Confirmed it exited before resuming under manager-owned PROGRAM `t1kj` (`hc run --bg --parent t1jv`), same pinned source, `cmp`-verified GN args, ID and `autoninja -C out/Gallium -j 2 gallium`. Observed successful C++ actions after resume. See `build3.log` and, once exited, `build3.status` next to `build2.log`. At handoff `du -sh ~/gallium-build` → 36 GiB, output 2.7 GiB, `df -h .` → 190 GiB free, `free -h` → 8–10 GiB RAM available, little free swap. Keep monitoring.
- Do not modify the independent workspace while compiling. Require exit 0, then run the three native suites, Python bridge tests and hashes in [Sync and build](GALLIUM_BUILD.md#sync-and-build) **before** updating the baseline. Those results and matched binaries are pending, not claimed here.
- From the topic root `bash -n gallium/build-env.sh`, `bash -n gallium/build-env_test.sh`, `shellcheck -x -P gallium gallium/build-env{,_test}.sh` (0.11.0), `gallium/build-env_test.sh` and `git diff --check -- 'GALLIUM*' gallium` passed. The self-check uses temporary paths and mock `gclient`, checking default, override, isolated cache, tool priority and invalid roots. No new Nix packages needed to reach this checkpoint.

## Runtime boundary

No deployment or live tests for R2B. Follow the [isolated staging gate](GALLIUM_BUILD.md#isolated-two-machine-checks) before sending a matched client to `deisslaptop`. The UID 1000 service on `minibox-one` is out of scope even if its user unit looks inactive. Need an approved private namespace covering **both** test server and bridge or a separate free test account/host. Do not touch the existing listener, profile, installed bridge or service.

---

## Historical R2 discovery (superseded; not current instructions)

At `4443edd3d0ac4ffaf4f9fa298c4ce96c95ccedec` on `fix/rendering-prefetched-scroll`, **no approved provisioned Linux build workspace was reachable**. The documented `desktop` workspace is unverified, not known missing. Neither accessible Linux machine offers a safe project-supported cold setup. Stopped before installation, sync, implementation or tests. No service, listener, namespace or deployment changes.

### Read-only discovery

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

`/` 228 GiB available on nonrotating storage; `/archive` 1.3 TiB available **rotational**. 8 CPUs, 14 GiB RAM, 4 GiB swap (181 MiB free). `/data` and all `stat` targets absent; both gitlink directories empty. Only `/usr/bin/ninja` found among the four tools. The **former** project layout at that revision excluded `/archive` and reserved minibox-one for runtime staging only. The old `gallium/build-env.sh` required a mounted `/data` and created directories; inspected, not sourced. The [current layout](GALLIUM_PLAN.md#0-get-a-reproducible-linux-build-on-both-machines) supersedes the staging-only restriction.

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

### Why local bootstrap and the installed server were excluded then

- [Chromium's generic minimum](docs/linux/build_instructions.md#system-requirements) is 100 GB free. [Gallium's cold release estimate](GALLIUM_RELEASE.md#publishing-prerequisites) is roughly 400 GiB, **not** a measured minimum for an incremental build. Laptop storage falls below even the former. Minibox-one exceeds the former but lacks the required mount, approved build role and safe resource headroom beside the live server.
- First missing prerequisite: `depot_tools` gitlink `f16280dcfa3b87960a46ddd57f019f0f6a66c683` for `gclient` and `autoninja`. [Build recipe](GALLIUM_BUILD.md) and `gallium/release/build.sh:8–39` require a separate workspace, updates disabled, shallow unmanaged sync and hooks, Chromium compiler/sysroot and GN (`DEPS:585,1206–1214`, CIPD `git_revision:3592282f644d1cad80a621d2789de2b6cf6ce16a`), with Skia gitlink `d1629f1ddf1ebeba30807245e873fe2246776935`. `flake.nix:11–16` supplies release tools, not this SDK. A PATH correction cannot populate it; fetching/installing outside the approved workspace or substituting host Ninja is not a remedy.
- R1 recorded a live `/run/user/1000/gallium/server.sock`; this check did not probe it. `gallium/server/server_main.cc:509–522,554–558` and `gallium/server/gallium_bridge.py:49–75` derive the socket from UID, not HOME or XDG. `gallium/client/ssh_command.cc:46` fixes `~/gallium/gallium_bridge`. `adm` alone isolates the display, not that path. The [WebGL record](gallium/fixtures/media-rendering/WEBGL.md#recorded-run-before-element-placeholders) describes private bind mounts of one scratch socket directory for both processes with installed PID and socket inode unchanged. It does not establish permission or a working wrapper here. Never redirect the live bridge or mount over the host runtime.

### SSH alias follow-up

`ssh -G` showed no alternate target or proxy for either name. `getent ahosts desktop` returned only the previously timed-out Tailscale route; `getent ahosts kotoko` returned no address (exit 2), and `kotoko` had no matching known-host entry. No distinct trusted route was configured, so no SSH connection was retried. `/data/gallium/workspace` remained unverified. Local authorization superseded that route; R2B did not retry it.
