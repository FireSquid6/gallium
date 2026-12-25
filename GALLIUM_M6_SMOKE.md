# M6: per-tab control

## Build, stage and check ordering

**Historical M6 setup.** For current work use the [full fork build and isolated staging](GALLIUM_BUILD.md), not the partial mirror or server account below.

Follow [M5](GALLIUM_M5_SMOKE.md) after exclusive workspace handoff, using a fresh `m6.XXXXXXXX` directory, unique build ID, original GN args and current `gallium/` and cc sources. Stage the [M6 fixture](gallium/fixtures/m6/README.md) instead of M5, flat in `fixture/` on `firesquid@minibox-one`. Use the same verified bridge, sandbox helper, private runtime sibling, fresh profile, strict SSH and transient units. Never start the installed service. Wait for HTTP bind, remote comparison and service readiness. Require desktop loopback refusal before and during the test.

Only against that disposable server, from the checkout:

```bash
python3 -Bu gallium/server/lifecycle_test.py firesquid@minibox-one "$pair"
python3 -Bu gallium/server/control_test.py firesquid@minibox-one "$pair"
```

Require all PASS lines. The latter checks three consecutive sizes (each a fresh baseline despite no Viz metadata ACK), queues old-generation key, resize and close commands behind reacquisition, then creates another tab as an ordering barrier. The stale close must not destroy the first tab. The observer checks both claims before the owner's EOF, then both unclaimed in one state with no promotion, before explicitly taking control. No sleep or negative timeout is used.

## Two independent desktops

Use two new `adm` workspaces with one [picker](GALLIUM_M1_SMOKE.md#live-gate) each. Follow the [fixture sequence](gallium/fixtures/m6/README.md#gallium-checks); wait for the correct title, `present` and visible result at each checkpoint. Inspect screenshots from both workspaces. Use `adm key-down`, `button-down`, `move`, `button-up` and `key-up` separately so input stays held through the remote transition. Do not substitute a completed drag. Keep both tabs open.

For bridge termination, identify the second workspace's SSH child and its exact connection, match that connection on the remote host to its `sshd` process and inspect the child command before killing **only** that bridge. Require the server's release and detach logs, not just a local offline message. Save the browser and renderer journals by PID including control/release, wire, publish and no-damage records. Check live renderer sandbox status, no display and no unsupported, fatal or raster guard failures. Save workspace logs, destroy only these two workspaces, stop only the transient units and remove only the test runtime siblings. Verify socket and test port gone and installed service still inactive.

## Recorded run

Evidence: `/data/gallium/m6.AT9zxxLe/`, pair `m6.AT9zxxLee`. `e.build` includes GN check, 12 protocol, 19 client and 5 bridge tests. `e.check` records both live probes. `e.sources`, `e.sha`, `e.start`, `e.sandbox`, `e.desktop`, `e.http`, `e.journal`, `e.final`, `e.detach`, `{A,B}.apps.log` and `e.cleanup` cover the runtime. An earlier build stalled on the second resize without a Viz ACK; the final server explicitly synchronizes visual properties. During desktop verification the client was rebuilt to allow resizing and avoid inheriting the bitmap's minimum size. Both live pages survived closing and reopening both clients; the server binary stayed identical.

- `A.independent.png`, `B.independent.png`: first round from zero: 1 and 2 clicks, key pairs and pointer pairs. Repeated from those live baselines through two client relaunches: `A.live.png`, `B.live.png` show 3 and 6. Page origin (8,111); clicks at (128,189), held drags from (88,391) to (368,391).
- `B.finalSmall.png`: observer 960×540, still 1264×601 page. `{A,B}.resized.png`: controller 1120×640 changed both to 1104×521. `A.armed.png`, `{A,B}.held.png`: ShiftLeft, HELD, ACTIVE at 360,280, both down/up 4/3. B took control at (713,88). `{A,B}.takeover.png`, `A.reversed.png`: 944×421, reversed roles, CLEAR 4/4 before local releases, still 3 clicks.
- `{A,B}.after.png`: former and new controller each attempted one click and x; 4 clicks, both pairs 5/5. `B.normalHeld.png` → `B.normalClear.png`: 6/5 → 6/6. `A.prekill.png`: ACTIVE 7/6. Verified B's SSH source port against the remote bridge's `SSH_CONNECTION` and terminated just PID 1838369. `e.detach`: released view 7 claim 4 and view 8 claim 3. `{A,B}.lost.png`: A observer CLEAR 7/7 and B offline before local release.
- A attempted click and x as observer, then took control at (873,87): `A.retake.png` still 4 clicks, 7/7. One fresh click and x: `A.final.png` 5 clicks, 8/8 for keys and pointer, 0 cancels, 3 held moves. Commit 89 presented. 50 no-damage records, no unsupported frames or guard failures. Both workspaces and transient runtimes removed; installed service inactive. This does not test reconnect.
