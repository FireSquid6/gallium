# R2 — bounded paint compatibility

## Native checkpoint, not a runtime sign-off

On minibox-one, independent `~/gallium-build/workspace/src` at
`a3c8b1de8101f8b4d32d431e3cdde8b268ee8409`, `out/Gallium`, pinned tools
from `gallium/build-env.sh`, `GOMAXPROCS=2`. One build at a time. Evidence
under `~/gallium-build/r2.AaGM6dJ7/`: `baseline/` and `build.Qql94TvR/`
contain args, build and suite logs, status and binary SHA-256s. The latter is
**pending source**, not a clean commit: prerequisite diff to task HEAD
`c2b5c66dfb7a0f2451ed73da8818ebf5a5cf1581`, then scoped `cc`/`gallium`
patch including new export tests (SHA-256
`8457cb7c48880d84f4c222d2abf30311aa6230b5a389a3076b499bc85d1a874b`).
See `provenance`, `prerequisite.patch`, `pending.patch`, `SOURCE_SHA256SUMS`.
Build ID `r2-8457cb7c48880d-build.Qql94TvR`, protocol `gallium/10`.

- Intentionally interrupted cold app build `t1kj` (130, objects preserved),
  built focused tests on unchanged baseline **before** mirroring. Used
  `autoninja -C out/Gallium -j 2 gallium_{client,server,protocol}_unittests`,
  each binary with `--test-launcher-jobs=2`, then
  `python3 -B gallium/server/bridge_test.py -v`. Baseline `t1kn`: **54/12/18/5**
  tests respectively, all passed. Candidate `t1kt`: **57/24/18/5**, all passed;
  `gn gen` and `gn check out/Gallium '//gallium/*' --threads=2` passed.
- Earlier candidates failed: `t1kp` strict direct includes (added paint/Skia
  deps), `t1kq` raw pointer policy (used `raw_span`), `t1kr` ListValue lvalue
  chaining, rvalue `TakeList` and pointer deduction (corrected APIs/types),
  `t1ks` complex class policy (out-of-line constructor/destructor). Each retry
  used a new patch record and build ID. No failing run counted as a pass.
- Moved RenderThread host binding to RendererClient to test the production
  encoder without linking content renderer. Paused app build `t1kv` (130);
  `t1kw` built actual Ninja `obj/gallium/server/gallium_server/server_main.o`
  (494 steps, `object.log` / `object.sha256`, SHA-256
  `fb50cb64a57866573fba49b085111a54c7dc6af38635e6a653fff476964a784d`).
  This covers the remaining changed production TU outside the test graph.
  `gallium/{provision_test.sh,release/test.sh}` passed with mock deployments;
  shellcheck and scoped `git diff --check` passed.
- Codehygiene 0.5.0 (`hygiene-final.json`, 15 touched C++ files): reviewed
  changed-line findings. Kept explicit test wire literals, boundary pairs,
  GTest names and chained builders rather than obscure assertions. The flagged
  empty braces in the encoder test helper initialize `Commit` fields, not a
  swallowed error. Kept the existing shape-name selection and strict bounds
  together. Pinned clang-format dry-run on changed lines flagged only the
  `GetSweepGradient` aggregate return wrapping; retained that layout to keep
  the compiled snapshot identical. No whole-file reformat of upstream cc.

## What the native checks establish

- **A** Previously rejected before checking denied readback. A static bounded
  non-generator now emits only `protected-image`; encoder tests check red/gray/
  blue order, no image asset and unsafe source/crop/mask/alpha refusals. Replay
  tests warning retention and removal. Synthetic only, no protected fetch.
- **B** Root rounded picture clips isolate the completed picture once; painting
  opaque blue over red matches blue alone at every pixel. The producer admits
  distinct contiguous sibling opacity targets and rejects reentry.
- **C/F** `radialPath` shares the existing bounded path asset and gradient
  checks. The same expanded path is charged on each reference, direct and
  embedded. Rect/shape/clip AA, shader affine, paint alpha, float RGBA stops
  and dithering survive; native tests cover hard stops, fractional edges,
  rotated/nonuniform transforms, malformed flags, ranges and matrices.
- **D** Real sweep angles and stops replace the gray sweep marker. Opaque
  full-turn sweep and radial path compare pixel-for-pixel to direct Skia with
  dither both off and on. Reject invalid angle, alpha, context and stop counts.
- **E** Shared decoder preflights on `SkNoDrawCanvas`, not a page bitmap.
  Otherwise valid but unrepresentable leaf markers are charged before omission;
  gray slot, no retained assets or input until fresh verified recovery. An exact
  unsupported sentinel never grants video. Tests reject stale ready sizes,
  malformed/nested captures, stack and work overflow and invalid original
  doubles before narrowing. Old protocol and build mismatch fail negotiation.

## Mandatory R5 checks still pending

Full `autoninja -C out/Gallium -j 2 gallium` resumed in manager-owned PROGRAM
`t1kx` (`apps.log`, 187 GiB free, ~8 GiB memory available at handoff). **No
full link or browser fixture pass yet.** Rerun native suites on final sources;
check matching app IDs, sandbox, wire, screenshots and recovery using only an
unused deisslaptop test server and isolated minibox adm client. Include
`m8/compositor-mask.html?picture` and plain, `m8/luma.html?radial` and blur
negative, sweep refresh/solid/removal and unsupported variants, radial control
and `embedded-frame/partial.html` block/restore and routing. No host was staged
or service changed. Do not fetch protected media or use the live minibox socket.

## Still unsupported

- Focal/unreduced two-circle gradients, other interpolation spaces, non-full
  or translucent conics, shader path/oval masks, general filters/backdrops,
  gradient compositor masks, nested/interleaved effects, complex blend, 3D and
  perspective. No claim about the historical portal mask.
- General record tiles beyond the bounded identity repeat, inverse clips,
  general dashes, non-normal or large shadows, unrepresented ops (e.g. Rotate,
  DrawArc, SetMatrix, SaveLayerFilters), non-unit recording scales, arbitrary
  text placement/strikes or missing blobs.
- Cubic/aniso and unhandled sampling, incomplete animation, images over 1024
  per axis, ambiguous protected sources, unauthorized GPU/UI resources,
  reflections, generic video, other scrollbar layers and view transitions.
- More than two widget hops, non-root/stretched/reflected/non-unit-DSF slots,
  stale or ambiguous ownership, unresolved descendants, unsupported captures
  with slots and aggregate overspend stay fail-closed. No scroll changes.
