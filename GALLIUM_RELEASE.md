# Gallium releases · Linux x86-64

Each `vMAJOR.MINOR.PATCH` release has one **matched desktop + server** archive,
a small companion Nix flake, and `SHA256SUMS`. Both executables embed the same
handshake ID: tag, source commit, Actions run ID and attempt. Check
`gallium --version` on both machines. Even a rebuild of the same tag is a different pair.

## Install

Download all three assets from the trusted GitHub release into a new directory.
Checksums detect corruption, not a compromised publisher. Substitute the actual tag:

```bash
tag=v1.2.3
sha256sum -c SHA256SUMS
tar -xzf "gallium-$tag-linux-x86_64.tar.gz"
cd "gallium-$tag-linux-x86_64"
./gallium --version
./gallium desktop --ozone-platform=wayland
```

Keep the directory together; put it on PATH or symlink its `gallium` into
`~/.local/bin`. Use a normal unprivileged Linux account, Bash, GNU coreutils,
Chromium's Linux runtime libraries, fonts, working sandbox and OpenSSH. Check
`ldd ./gallium_{client,server} ./chrome_crashpad_handler ./*.so*` for missing
libraries. Never bypass sandbox failures. Desktop needs a graphical session.
`gallium` alone also opens the native picker; arguments after `desktop` go to
Chromium unchanged. Choose the destination in the picker, not via CLI flags.

### Nix (alternative)

From the download directory with Nix flakes enabled:

```bash
tar -xzf "gallium-$tag-flake.tar.gz"
flake="path:$PWD/gallium-$tag-flake"
nix run "$flake" -- --version
nix run "$flake" -- desktop
nix build "$flake"  # result/bin/gallium, also supports server
```

The companion contains the repository flake, locked nixpkgs and generated
`release.json`. Nix fetches the public archive at **build time**, checks its
SHA-256 and patches ELF dependencies. No downloader runs at launch. To reuse
the verified local archive before `nix build`, run
`nix-store --add-fixed sha256 "gallium-$tag-linux-x86_64.tar.gz"`. The source checkout
alone provides `nix develop` for release tools, **not** a preselected binary:
the archive hash does not exist when tagging. Before the first release use
[GALLIUM_BUILD.md](GALLIUM_BUILD.md) and the Gallium targets below.

## Deploy a local GN build

From the matching trusted checkout, as your normal login user, point `--out`
at a [completed non-component build](gallium/server/README.md#deploy-a-matching-linux-pair)
with a fresh `gallium_build_id`. Keep the output unchanged until deployment ends.

This is an installation, **not** the [isolated test workflow](GALLIUM_BUILD.md).
Only use an explicitly approved, unused account and free runtime on both hosts.
Never target the occupied minibox-one UID 1000 installation, even for staging.

```sh
out=${GALLIUM_ROOT:-$HOME/gallium-build}/workspace/src/out/Gallium
gallium/deploy.sh --out "$out" --server local --client deisslaptop --connect user@free-server
```

Append `--check` to stage and check both hosts without switching links or
starting anything. This still requires the migration below and leaves the staged
copies on disk. A normal run stages again and tests the live handshake.

Use `local` or a trusted OpenSSH alias / `user@host`. Configure noninteractive
SSH and pin host keys first, including client → server. `--connect` names the
server from the client. A local server or identical destinations use a direct
server-side bridge probe unless `--connect` is given to test client SSH;
the picker itself still uses SSH. Both hosts need private, trusted homes,
Linux x86-64, Bash, coreutils, ldd, Python 3.8+, systemd 254+ user managers
and the runtime libraries. Log in graphically on the client first. The machine
running the script and both destinations need tar and space for a full pair.

The server runtime includes `gallium_extensions.pak`. Shipping this resource
pack does not enable or install extensions. The development-only opt-in and
fixed private snapshot are described in the source tree's `GALLIUM_EXTENSIONS.md`;
no fixture or extension switch is installed by provisioning.

This private deployment does not fetch releases or generate redistribution
notices. It checks the ID in `args.gn`, generated flags and both binaries,
then verifies a SHA-256 manifest on each host. These checks cannot detect a
reused ID or malicious input. Both complete bundles are staged and checked under
`~/.local/opt/gallium-releases/` before switching `~/.local/bin/gallium` and
the server's `~/gallium/gallium_bridge` symlinks. Put `~/.local/bin` on PATH.
It starts `gallium server` in `gallium-deploy.service`, checks notify readiness
and the matching bridge handshake, then requests `gallium desktop` through the
client user manager. Choose the host in the picker. Launch doesn't verify a
visible window. No service is enabled at login.

**Before repeating**, close the desktop and stop the transient server with
`systemctl --user stop gallium.service` on the server (live sessions are lost).
Wait for both transient units to unload. Never deploy concurrently. No existing
unit is replaced. Failures can leave staged directories, switched links or a
running server; inspect `journalctl --user -u gallium-deploy -u gallium`.
Prune printed release directories manually only when no links or processes use them.

**Migrating from provisioning:** inspect `systemctl --user cat gallium.service`
and its drop-ins first. Only if you recognize your old Gallium unit and consent
to losing live sessions, run `systemctl --user disable --now gallium.service`,
move the unit and any drop-ins from `~/.config/systemd/user/` to a private backup,
then `systemctl --user daemon-reload`. Back up the old `~/gallium/gallium_bridge`
and any existing non-deploy CLI instead of overwriting them. Leave `~/gallium/`
(including `profile/`) and the old `~/.local/opt/gallium` runtime intact.
If another unit owns that name, stop here and use another account.

## Two ways to run a server

* `gallium server [Chromium arguments...]` starts the **local** bundled binary
  under `systemd-run --user` (systemd 254+). It waits and passes through logs.
  Use `systemctl --user stop gallium.service` from another terminal to stop it;
  closing the waiting terminal is not a stop command. Requires a user manager,
  `/run/user/$UID` private to that user and no installed/running Gallium unit
  or existing socket. The transient notify unit owns `gallium/server.sock` in
  that runtime directory and uses persistent `~/gallium/{profile,cache,tmp}`.
  Use a trusted, private home directory. The command never installs a service,
  restarts an existing one or contacts another host.
* For managed provisioning, use **the unpatched Linux archive**. From its
  extracted root, `./provision/provision.sh --out "$PWD" --server HOST --client local --restart`
  stages the matched pair and restarts the server. **All live sessions are lost.**
  This is `gallium/provision.sh` from the tag, not a wrapper around `gallium server`.
  Stop any transient unit first. Read the tagged [deployment requirements and
  recovery steps](gallium/server/README.md) before running it. For an installed
  unit use `systemctl --user start gallium.service`, not `gallium server`.
  The provisioning script stages raw executables, not the CLI; keep your archive
  or Nix package for the `gallium` command.

The picker uses noninteractive SSH with strict host key checks and the fixed
remote command `~/gallium/gallium_bridge`. A transient server alone does not
install that bridge. Set up SSH keys and verify the host key separately. For
manual setup on the server account, install the matching bridge from the archive
with `install -Dm700 provision/server/gallium_bridge.py ~/gallium/gallium_bridge`
(requires `/usr/bin/python3` ≥3.8). No TCP listener or SSH provisioning is added.

## Publishing prerequisites

Protect `v*` tags against untrusted creation, movement and deletion. The workflow
runs only for new numeric `vX.Y.Z` tags. Provide a **disposable isolated**
`self-hosted, linux, x64, gallium-release` runner restricted to this trusted
workflow/ref, not PRs or workstations. Without one the job queues. Use a current
Actions runner, non-root Ubuntu 24.04 with Chromium Linux build prerequisites
preinstalled (see `docs/linux/build_instructions.md`), Git, Bash, Python 3,
GNU tar/coreutils, gzip, jq, Nix with `nix-command flakes`, and access to
GitHub, Google Chromium Git/CIPD/storage and Nix caches. Use an empty workspace
and local executable SSD storage including temporary files and the Nix store.
Budget roughly 32 cores, 128 GiB RAM and 400 GiB free; allow hours for a cold
build (32 jobs, 24-hour job timeout). These are planning estimates, not measured
CI timings. Standard hosted runners are not sized for this checkout and build.

`gallium/release/build.sh` uses the exact fork commit as unmanaged `src`,
the depot_tools gitlink with auto-update disabled, and its shallow DEPS sync
and hooks. It builds `//gallium` including all three unit suites, runs them,
bridge/deployment and packaging tests, generates third-party notices, and
checks the companion against the local archive before upload. Only a separate
hosted publish job can write releases. Review licensing, sandbox compatibility
and an end-to-end SSH/desktop smoke test before distribution. Pinned revisions
and normalized tar metadata are not a guarantee of bit-identical Chromium builds.

For a quick local check from the source root (no desktop or server started):

```bash
nix flake check
nix develop -c bash -c 'shellcheck gallium/release/* && gallium/release/test.sh'
```
