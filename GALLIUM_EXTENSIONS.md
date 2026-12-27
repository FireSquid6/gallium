# Native extensions: one opt-in development extension

**Off by default.** The Linux server can register one pinned unpacked MV3 content script in its real regular headless browser context. This is development support, not a general extension installer. The local production wire test passes. **Two-machine acceptance and remote cleanup remain open** (see below).

## Operator contract

Use a new disposable server account profile, never a live unit or an attachment. All sessions share the profile. With `profile` the absolute canonical path passed to `--user-data-dir`, stage from the source checkout **before** starting the server:

```sh
set -eu
umask 077
mkdir -m 700 "$profile" "$profile/Default"
snapshot="$profile/Default/GalliumDevelopmentExtension"
mkdir -m 700 "$snapshot"
install -m 400 gallium/fixtures/extension/{manifest.json,marker.js} "$snapshot/"
chmod 500 "$snapshot"
```

Add the **valueless** `--gallium-development-extension` to the normal server launch (keep systemd notify, the private socket and sandbox). `gallium_extensions.pak` belongs beside `gallium_server`; release, deploy and provision include it. They do not install a snapshot or turn the switch on. No path, install or disable command comes from the session protocol, page or renderer.

The profile directory must be owner-private. The two-file directory must be 0500, the files 0400, single-link regular files owned by the server UID and byte-for-byte identical to the pinned SHA-256s in `extension_policy.cc`. Symlinks, noncanonical paths, extras and private-pref violations fail startup. Keep the whole path on trusted storage, immutable while running. **This is an operator trust requirement**: mode bits cannot stop the owning UID from replacing files after verification. Chromium reopens unpacked resources by name. The native ID derives from the canonical path, not the hashes, and changes across different paths.

Only `http://gallium-extension.localhost/*` (all ports), top frame, isolated world, document end. No explicit host/API grants, file or incognito access. The marker paragraph contains `chrome.runtime.id`. This DOM mutation is visible to the site, not trusted UI. No general extension pages, packaged/store installs, updates, background contexts, actions, messaging, tabs, storage, interception or extension reload API. The core renderer bindings are present; the browser rejects extension functions and drops message channels. This is not an API compatibility claim.

To disable during operation, as the operator `touch "$profile/Default/DisableGalliumExtension"`. Wait for `Gallium extension unloaded; disable write completed: ID`, then **reload the page**. A watch error also revokes access. Disable is via `ExtensionRegistrar::DisableExtension` with `DISABLE_USER_ACTION`, not deletion. Previously applied DOM changes and external effects are not undone. The native disable reason in `Default/GalliumExtensionPreferences` survives removing the trigger and restarting. No re-enable surface; use a fresh disposable profile. Do not edit or delete preferences to recover an account.

## Implementation boundaries

- `gallium/server/server_main.cc` extends the headless process hooks for resource loading before sandbox entry and common scheme/client setup. It requires strict site isolation in opt-in mode, rejects extension document commits, and binds Chromium's associated renderer/frame interfaces using the real process and frame, in addition to Gallium's authenticated page export. Two headless methods became protected so their normal implementations still run.
- `extension_browser_client.cc`, `extension_system.cc`: the context owns the profile prefs and browser client through keyed-service destruction. The keyed system is constructed before the registrar can re-enter it through `ProcessManager`. The native `ManagementPolicy` provider gates `UnpackedInstaller` **before** the installer's permission updates. `ExtensionRegistrar`, registry, renderer startup and user script loaders handle load/unload. No Chrome `Profile` cast, direct registry insertion, page JS injection or fake lifecycle. Service readiness alone is insufficient: tabs/listener wait for loaded scripts and valid shared memory, or the disabled state.
- `extension_renderer_client.cc`, `tabs.cc`: native core provider/dispatcher, isolated world IDs above Content's range, WebView, frame, request and document hooks; per-tab observers include popups. No published AppWindow binder, extension URL loader, service-worker bindings or CSP bypass. `StartExport()` and the pre-raster split remain in place.

## Reproduce locally

Pinned Chromium `403c7a6d1e95965897f43af8fd83f51db11316a7` with Gallium `509851c539f20613281fa49a08e8a9d8aa1272de` and the uncommitted overlay. Fresh scoped `rsync -rclR` to `/data/gallium/workspace/src/`, `gallium/build-env.sh`, existing release GN args with `gallium_build_id="extensions.pZTa9NFT"`:

```sh
gn gen out/Gallium --fail-on-unused-args
gn check out/Gallium '//gallium/*'
autoninja -C out/Gallium -j 8 gallium
for suite in extension server protocol client; do
  out/Gallium/gallium_${suite}_unittests --test-launcher-retry-limit=0
done
python3 -B gallium/server/bridge_test.py -v
gallium/release/test.sh  # includes deploy fixture
gallium/provision_test.sh
python3 -B gallium/server/extension_smoke.py out/Gallium/gallium_server extensions.pZTa9NFT
```

The opt-in smoke requires Linux `bwrap`, user namespaces and a working Chromium sandbox. It masks `/run/user/$UID` with a private temporary runtime, uses a loopback HTTP fixture, waits for the real notify datagram and drives the matching protocol (`gallium/12` in this historical run, now `gallium/13`) directly over the isolated Unix socket. No desktop service, SSH replacement, CDP, page raster or renderer test client. The fixture reports observed DOM and world separation via title; a new document number distinguishes reload from stale state. The script checks disabled-by-default, native ID independently derived from the path, matching reload, numeric loopback, matching child in a cross-site iframe, return to matching host, live disable, reload, cross-site return, warm baselines, malformed prefs rejection before listen, and restart without the trigger. This proves semantics, not visual presentation or remote transport.

## Evidence and remaining gate

Private `/data/gallium/native.V9iyRCmh/`: `final.log`, `final.sha`, `final-*.log`, `release.log`, `provision.log`, `negative.log`, `sandbox-final.log`, `deps`, `startup.log`. GN generation/check and build passed; 2 extension, 12 server, 18 protocol, 54 client and 5 bridge tests passed, as did release/deploy and provisioning fixtures. Native smoke ID `fgbdndgijnnadadgegibmogbgeiapedo` on documents 2, 3, 7; absent 1, 4, 5 (child 6), 8, 9, 10 and 11. Warm baselines 6 and 19. A separate owned-process check during the cross-site frame observed three renderers with nested NSpid, NoNewPrivs 1 and Seccomp 2. Navigation clears can emit `unsupported` baselines before fresh exports; not a no-unsupported-frames claim. No full visual, input, browser permission, file or media regression run yet.

Server ELF `026b157a7bb4851c64291996f7d0f26457152efc`, client `38a0b60c6183e3e72e6c030b28d8dcba00f97348`, extension tests `549d5c366d9128d2f2a5ce292da06609b81be8fc`. Server 487,670,056 bytes vs 480,421,480 (+7,248,576), pack 112,145. `gn desc ... deps --all` 14,344 labels vs 13,221 (+1,123, not compile steps). Last incremental server build 7.751 s, subsequent group build 4.201 s; not cold-build measurements. Previous policy and link probe evidence: `/data/gallium/extensions.pZTa9NFT/`.

Strict SSH to `firesquid@minibox-one` verified the unchanged bridge, sandbox helper, runtime hashes and libraries, private socket, native install and script readiness (`bekkneoondjakkieconindgileihojii`). An earlier navigation DCHECK in `GetKioskDelegate` was fixed with an explicit no-kiosk delegate. The next disposable server and real `adm` client reached `about:blank` presentation. The desktop Tailscale session logged out during matching navigation. `match*.png` are **not** proof of the marker. `adm` workspace `s-9nNOOW` was destroyed. No networking or trust changes.

The old disposable server was already inactive. After verifying the stage, hashes and HTTP invocation `ecdccdcdd73045f6bf19b4a751cf36b5`, stopped only `native.V9iyRCmh-http.service` and removed only its private `native.V9iyRCmh` stage. The installed service and bridge were not changed.

## Protocol 12 integration

`2235757ba9` plus the native overlay, build `integrate.Ja2E4TSf`, evidence `/data/gallium/integrate.Ja2E4TSf/`. GN generation, `gn check out/Gallium '//gallium/*'`, `autoninja -C out/Gallium -j 6 gallium`, 87 client, 41 server, 18 protocol, 2 extension and 5 bridge tests passed. Build-env, release (including deploy), provisioning fixtures and the isolated `extension_smoke.py` passed. See `binaries.sha`, `*.tests`, `local-smoke.log`.

Strict SSH from minibox to a disposable desktop server used a private bwrap PID namespace and runtime mount for the server and the same runtime mount for the unchanged bridge. No installed socket or profile was used. `*-native.log` covers default absence, enabled match, reload, warm reset, wrong origin, cross-site frame, live disable and restart without the trigger. `adm.tar` shows the marker on documents 13 and 14, absence on 16 after disable and 29 after restart. `sandbox.log` records nested renderer PIDs, NoNewPrivs 1 and Seccomp 2. `probes.log` and `enabled-probes.log` cover direct opaque image display with canvas taint preserved, frame input, files, permission decisions and clear local pink-noise audio. All five prefetch runs including `prefetch-repeat.log` passed the final press/release; the earlier intermittent hang was not reproduced. No public Wiki run, DevTools, real device playback or permission UI claim. Destroyed adm `s-JBzwn4`, stopped the disposable server and fixtures, and removed both remote stages.
