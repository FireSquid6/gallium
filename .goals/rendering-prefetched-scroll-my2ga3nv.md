# Rendering compatibility and prefetched scrolling

Goal: `my2ga3nv-9m5ypu`

## Objective

Fix Gallium's rendering compatibility gaps and implement client-side cached, prefetched scrolling with optimistic presentation. Preserve server browser authority, sandbox/site isolation, bounded resource use, and the post-layerization/pre-raster split. Never add server-rasterized page pixels or a pixel-stream fallback.

## Workspace and workflow

- Branch: `fix/rendering-prefetched-scroll`
- Checkout: `/home/firesquid/worktrees/gallium/fix/rendering-prefetched-scroll`
- Push destination: `origin` (`https://github.com/FireSquid6/gallium.git`), same topic branch only.
- Base: `509851c539f20613281fa49a08e8a9d8aa1272de`.
- The original checkout and its untracked `.pi/` state stay untouched.
- Manager maintains this checklist and performs Git bookkeeping only. A bounded Herdr child implements and verifies one step at a time. Children use `openai-codex/gpt-6.3-astra`; no onward delegation, checklist edits, commits or pushes.
- Check off a step only after inspecting its diff and verification evidence. Commit its changes together with this file and push before assigning the next step.

## Ordered checklist

- [x] **R1 — Inventory and concrete acceptance plan.** Trace current renderer export, protocol, composition, client raster and input paths. Record reproducible remaining rendering gaps, distinguishing outdated reports from current behavior. Design a bounded offscreen cache/prefetch and optimistic-scroll contract, including server eligibility, reconciliation, invalidation, fixed/sticky elements, nested/JS-cancelled scrolling, embeds and missing content. Establish actual build/test/runtime availability and a safe isolated verification path. Acceptance: a tracked technical report with exact source references, prioritized fixture cases, implementation scope for R2–R4, baseline checks/results and explicit environment blockers; no claims of live verification without evidence.
- [ ] **R2 — Fix inventoried rendering gaps.** Resolve native build/runtime prerequisites first, then implement report cases A–F: safe non-generator protected-image placeholders; rounded picture clips and multiple contiguous sibling opacity groups; bounded radial-gradient paths; exact opaque full-turn sweep replay; consistent embedded partial-content composition; and exact antialias/gradient alpha/affine semantics. Update exporter, shader accessors, protocol/version fixtures, aggregate validation, client replay and regression fixtures as required. These cases replace the initially unspecified implementation scope based on R1's source inventory. Carry the report's explicit residual ledger forward; do not claim general effects coverage. Acceptance: deterministic regression coverage for every selected gap, malformed/budget negatives, preserved isolation and no page-raster fallback; run relevant native suites and inspect real rendered fixtures when available. Inventory items not resolved must remain explicitly tracked rather than silently dropped.
- [ ] **R3 — Authoritative offscreen scroll content and prefetch.** Implement the R1 contract for bounded paint/content above and below the viewport, eligibility metadata and on-demand replenishment without changing document layout/viewport to manufacture content. Acceptance: deterministic tests for coverage, bounds, lazy replenishment, version/claim/document identity, cache invalidation and unsupported scrolling; verify existing protocol/export regressions.
- [ ] **R4 — Client cache and optimistic presentation.** Use prefetched content for immediate eligible local scroll presentation, lazy loading ahead of direction and reconciling with authoritative server updates. Acceptance: deterministic checks for local movement before server response, exact eventual reconciliation, reversals, clamping/edges, misses, fixed/sticky content, nested and cancelled input safety, navigation/resize/reset/disconnect/takeover, observers and bounded memory; input must not target stale predicted geometry.
- [ ] **R5 — Integrated verification and documentation.** A child independently reviews and verifies the integrated branch, fixes any scoped integration regressions, and documents actual behavior and limits. Acceptance: relevant native unit/protocol suites and reproducible isolated client/server rendering and scrolling journeys; compare optimistic presentation with authoritative state under explicitly synchronized delayed updates, include content outside the initial viewport and unsupported cases, and report exact artifacts/checks. Update usage/architecture docs as needed. Every required checklist item must have accepted evidence and its commit pushed before completion.

## Evidence and checkpoints

Initial setup: clean tracked base; only the original checkout has unrelated untracked goal-session state. Created a separate worktree without switching the original branch. Astra 6.3 is present in Pi's model catalog as `openai-codex/gpt-6.3-astra`.

### R1 accepted — inventory only

- Child: `t1jz` (`gallium-r1-astra`), `openai-codex/gpt-6.3-astra`. Initial trust prompt was resolved outside manager actions; child completed and was collected/closed. No duplicate child remains.
- Artifact: `GALLIUM_RENDERING_SCROLL_PLAN.md`. Manager read the complete report: current-path source references, A–F reproduction cases, explicit residual ledger, authoritative sliding paint-window contract, post-gesture export fencing, deterministic R3/R4 checks and safe runtime prerequisites.
- Child verification: `/usr/bin/python3 -B gallium/server/bridge_test.py -v` passed 5/5. An empty isolated `adm` workspace was created, inspected and destroyed; no app was launched. These are not rendering acceptance checks.
- Native/runtime limitation: missing pinned GN/autoninja/gclient, DEPS and a matching build workspace/binaries on minibox-one. `/data/gallium` is absent. An existing listener owns `/run/user/1000/gallium/server.sock`; left untouched. No native/rendering tests claimed. R2–R5 remain unchecked.
- Implementation scope was refined from R1 evidence, not reduced to bypass environment limitations. Before R2 mutation, find an approved provisioned workspace or obtain the user's help; do not substitute host tools or unverified source-only checks.
- R1 checklist/report committed and pushed as `4443edd3d0ac4ffaf4f9fa298c4ce96c95ccedec` to `origin/fix/rendering-prefetched-scroll`. No product or test code changed.

### R2 prerequisite checkpoint — not accepted

- Astra 6.3 child `t1k1` (`gallium-r2-build-astra`) completed bounded read-only build discovery; report collected and child closed. Manager read `GALLIUM_BUILD_READINESS.md` and inspected status: only that report was added; no implementation/test edits or native checks.
- Documented `desktop` builder is unreachable via Herdr and strict noninteractive SSH (port 22 timeouts). Its `/data/gallium/workspace` remains unverified, not known missing.
- Accessible alternatives do not resolve prerequisites: minibox-one has no mounted `/data`/pinned toolchain and project instructions prohibit using its rotational `/archive` or staging role for build trees; deisslaptop has 72 GiB free and no provisioned build workspace; mac-mini is Darwin. No global installation, privilege escalation, storage migration, service change or live socket contact attempted.
- Missing tools include pinned depot_tools/gclient/autoninja and Chromium GN/DEPS/compiler/sysroot. Cannot install them safely within the approved build layout here; stop implementation rather than claim unverified work.
- Human action needed: restore trusted access to `desktop` and confirm exclusive handoff of `/data/gallium/workspace`, or designate an approved provisioned Linux x86-64 builder. Also establish an approved isolated runtime for both test server and SSH bridge, not the occupied UID-1000 socket. R2–R5 stay unchecked.
- Resume at this prerequisite checkpoint; do not rerun R1 or start implementation before build readiness is established. No more children remain running.
- Subsequent resumed checkpoint: Astra 6.3 child `t1k9` checked existing SSH aliases and trusted-route configuration as a distinct safe remedy. No alternative configured target/proxy for desktop; `kotoko` does not resolve or match a known-host entry. No repeated SSH attempt or configuration change. Manager inspected the report diff, collected the evidence and closed the child. Missing approved builder remains the same unresolved prerequisite after local, connected-host and alternate-route discovery.
- Git bookkeeping: restored explicit fetch tracking for this topic branch (in addition to main), fetched only that branch without tags and reconciled HEAD with the last pushed `6fad8992e7f`; no history expansion or remote URL change.
- Remaining options require human action: restore desktop access; designate another provisioned builder; or explicitly approve a revised local build/storage/resource plan contrary to the documented server-only staging layout. Do not interpret ordinary continuation as permission for privileged mounts, host policy changes or a risky cold build beside the live service.
