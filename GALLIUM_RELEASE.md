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
  extracted root, `./provision/deploy.sh --out "$PWD" --server HOST --client local --restart`
  stages the matched pair and restarts the server. **All live sessions are lost.**
  This is `gallium/deploy.sh` from the tag, not a wrapper around `gallium server`.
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
