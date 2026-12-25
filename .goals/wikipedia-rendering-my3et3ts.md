# Wikipedia rendering fixes

Goal: `my3et3ts-wc66l9`

## Objective and exact reported cases

Fix Wikipedia's loading-time false unsupported-rendering warnings, missing homepage images, and unsupported rendering on the Bach BWV 110 article. Explain the causes, not merely hide the symptoms. The goal's "BMV 110" refers to the user's earlier exact URL:
`https://en.wikipedia.org/wiki/Unser_Mund_sei_voll_Lachens,_BWV_110`.
Check the `https://www.wikipedia.org/` portal and English `https://en.wikipedia.org/wiki/Main_Page` to resolve homepage ambiguity.

## Workspace and management contract

- Branch: `fix/wikipedia-rendering`; checkout `/home/firesquid/worktrees/gallium/fix/wikipedia-rendering`.
- Base: pushed prior-goal `c9e89fecd35a8029d8099682a14c2641b4ac4e03`. New branch retains all previous rendering/cache fixes. Original checkout/untracked `.pi/` and prior topic checkout remain untouched.
- Push: `origin` (`https://github.com/FireSquid6/gallium.git`), this topic branch only; no force pushes/default-branch changes.
- Manager `t1jv` inspects evidence/diffs, maintains this checklist and does Git bookkeeping only; never implements or runs acceptance checks. Bounded Herdr children use `openai-codex/gpt-6.3-astra`, no onward delegation/checklist edits/commits/pushes. Delegate one checklist step at a time; independent read-only review within that step may run in parallel.
- Accept only observed evidence; distinguish source analysis, synthetic/native checks, actual browser probes, and GUI screenshots. Record exact commands/artifacts and limitations. Commit accepted step plus checklist and push before assigning the next step. Keep all user requirements; revise unchecked scope when diagnosis establishes the minimal complete fixes.

## Protected live session and invariants

The user requested normal-desktop use, and the current new-build pair is running: minibox `gallium.service` uses `~/gallium-build/artifacts/r5-5a10eda8fc9fd0/gallium_server`, default UID socket `/run/user/1000/gallium/server.sock` (launch PID2618011); laptop `gallium-client-r5.service` native desktop client (launch PID1299641). Do not stop/restart/attach/mutate their session, profile, endpoint, bridge, human desktop or installed binaries. Old server profile remains at `~/gallium/native.V9iyRCmh/profile`; preserve it too. Tests must use freshly owned disposable environments and adm for isolated GUI tests. HOME alone does not isolate fixed UID sockets; use the proven private laptop-server/minibox-adm-client orientation only after validating current conflicts and isolation. Do not blindly rerun previous cleanup scripts. Retain evidence then clean only owned test resources. Final deployment/restart, if desirable, requires fresh user permission and is not implied by fixing source.

Preserve sandbox/site isolation, authenticated SSH and authoritative server browser state, input/claim fencing, bounded assets/caches and post-layerization/pre-raster transport. No page raster/pixel fallback, ignored trust errors, fake readiness/grants, weakened eligibility, permanent error suppression or unexplained placeholders for renderable images. Preserve genuine unsupported-rendering and failed-resource/error reporting. Prefer project-local pinned Nix dependencies; no global/mutable installers or privileged settings. Existing warm minibox builder may use up to6 compile jobs and one heavy link with memory/service headroom; no swap/sysctl/storage/security changes.

The linked article contains music-related material: do not fetch/play protected external music/audio/video or protected notation assets. Prevent automatic media/score requests before navigation; inspect HTML/CSS/request metadata and allowlisted ordinary images, using original generic graphics for regressions. Score rendering only from clearly identified public-domain score/edition at least95 years old. Explicitly report any restricted-asset verification limit rather than claiming unrestricted article coverage.

## Ordered checklist

- [ ] **W1 — Reproduce and diagnose all three reports.** Child owns `GALLIUM_WIKIPEDIA_RENDERING.md`; product/test source stays read-only. Trace loading/export/transport/UI transitions and homepage network/decode/asset/replay paths, identify the article's first actual refusal and any additional blockers. Acceptance: exact source references, current matching build/source identity, safe actual reproduction where possible, evidence distinguishing transient versus genuine errors and fetch/decode versus export/replay failure, root-cause explanation per report, minimal W2 file scope and deterministic regression plan. Document environment/content limits honestly; source-only hypotheses are not live reproduction. An independent read-only child may separately trace image handling and validate proposed causes.
- [ ] **W2 — Implement the diagnosed fixes and deterministic regressions.** After W1 acceptance/push, child fixes all three verified causes in shared code and necessary callers/protocol/fixtures/docs only. Acceptance: tests demonstrate false loading warning eliminated without hiding genuine unsupported content, normal homepage images correctly transported/replayed rather than substituted, and diagnosed article refusal handled correctly (or every residual real blocker explicitly resolved/tracked). Include delayed-resource/loading transitions, malformed/unsupported/budget negatives and successful recovery. Run relevant native/bridge suites and changed production objects; review for preserved safety/invariants. No sleeps/flaky timing, broad rewrites or new harness framework.
- [ ] **W3 — Final independent integration and real browser verification.** Rebuild matching full client/server apps from final source; verify hashes/provenance, run final native/protocol/bridge gates and inspect isolated real GUI/browser evidence for both homepage URLs and the exact article under permitted asset scope. Verify loading transitions under synchronized resource delivery, visible ordinary image positives, genuine unsupported negatives/recovery, navigation/input and cached-scroll regression smoke. Explain each original symptom and remaining supported-scope limits in the final report. Retain evidence, clean only owned runtimes/profiles/workspaces, leave live user pair untouched. Manager accepts complete evidence, commits/pushes final checklist and verifies clean local/remote topic state before completing goal.

## Evidence and checkpoints

Initial setup: new worktree created from exact previous pushed topic HEAD; clean tracked original/prior checkouts, original untracked `.pi/` left untouched. No user runtime changed. No acceptance tests have been run for this goal. Reported observations are user reports until reproduced by a scoped child.
