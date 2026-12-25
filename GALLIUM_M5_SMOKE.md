# M5: independent sessions, windows and shared storage

## Build and stage

**Historical M5 setup.** For current builds and probes follow [GALLIUM_BUILD.md](GALLIUM_BUILD.md) and substitute the isolated test SSH destination for the original server below.

After exclusive workspace handoff follow [M4](GALLIUM_M4_SMOKE.md) with a new `m5.XXXXXXXX` evidence directory and matching build ID. Use the [M3 transient server](GALLIUM_M3_SMOKE.md#build-and-stage) with its own fresh `--user-data-dir`, verified sandbox helper and **no** `serve.py ready`. Stage only the [M5 fixture files](gallium/fixtures/m5/README.md) in `fixture/` instead of M4's. Use the same loopback HTTP command, readiness, desktop refusal, strict SSH, runtime, renderer isolation and journal checks. Check `gallium shared profile=.../profile/Default` once for the browser process. The server rejects off-the-record contexts. Do not reuse a real profile or interrupt an existing server.

Run the focused probe from the checkout, **only on the disposable server**, with `pair` set to its exact build ID:

```bash
python3 -B gallium/server/lifecycle_test.py firesquid@minibox-one "$pair"
```

It creates a random session over three SSH bridges, checks observer and stale close rejection, independent selection, empty state including a new attachment, terminal events and EOF, then reuses the name and destroys the new empty session. Expect `PASS`. It does not depend on the timing of blank-page title updates.

## Three real Wayland windows

Run the [M1 picker](GALLIUM_M1_SMOKE.md#live-gate) in each of three new, private `adm` workspaces A, B and C, keeping one client per workspace for full-size screenshots. Connect to `firesquid@minibox-one`. Wait for visible results and client `present` logs, not elapsed time; `adm wait-window "$id" --title 'M5 A'` confirms title only, not font readiness. Save and inspect screenshots after each step. Observed 1280×720 page origin was (160,141); add that offset to fixture coordinates.

1. A creates and selects `M5A`; B creates and selects `M5B`. In A close the only tab. Expect **No tabs**, no old page, disabled navigation and enabled **New tab**. C selects existing `M5A` and also sees **No tabs**. In A click **New tab** (940,51 when empty); both show `about:blank`, C as observer. B stays on its own tab.
2. In A use Ctrl+L, type `http://127.0.0.1:38762/`, Return. Require empty cookie and localStorage and counter 0. Write RED (268,321), then Bump twice (268,489). In C click New tab (940,87). Verify A still shows M5 A, RED twice and 2, while C controls a second blank tab. Select the first tab in C to see the same live values as observer; reselect the second and Close tab. Both windows should now have just M5 A.
3. Navigate B to `http://127.0.0.1:38762/index.html`; require M5 B, both RED values and 0. Close C and A **windows**, not tabs (`adm window close "$id" WINDOW_ID` using `adm windows "$id"`); verify both window lists empty. In B write BLUE (460,321). Relaunch A and C, connect and select `M5A` without creating or navigating. A must show the original RED snapshot and counter 2, C the same as observer. Check no additional HTTP request for `/` and fresh base-zero messages for the original view.
4. In A Read both (652,321): both BLUE values, still 2. Bump once: 3 in A and C. Go to B (460,489): new document at `/index.html`, BLUE persists and counter resets to 0. Open a second blank tab in C; A stays on M5 B.
5. In A choose **Destroy session…**, inspect the warning and click **Destroy for everyone**. Require both A and C to return to the picker with `Session destroyed`, not offline. Connect again in C; `M5B` remains. Bump in B: it still responds and shows 1. Save logs, destroy only these workspaces and stop only these transient units. Remove the disposable runtime sibling, check socket and port gone and installed service still inactive.

## Recorded run

`/data/gallium/m5.GJkacDYc/`, build `m5.GJkacDYcc`: `c.build` (GN check, 12 protocol + 17 client + 5 bridge tests), `c.check` (live probe; `c.probe.sha` supersedes the non-build test hash in `c.sources`), `c.start`, `c.sandbox`, `c.desktop`, `c.journal`, `c.before`, `c.http`, `{A,B,C}.apps.log` and `c.cleanup`. Inspected `empty.png`, `red.png`, `shared.png`, `blue.png`, `A.restored.png`, `A.read.png`, `three.png`, `confirm.png`, `destroyed.png` and `after.png`. The 960×540 page crops of `A.saved.png` and `A.restored.png` matched. View 7 resumed at commits 32 and 33; both received delta 34 against their own baselines and presented 35 with counter 3. The fixture's cookie is a session cookie; this tests shared normal storage and live detach, not restart restoration, takeover or reconnect.
