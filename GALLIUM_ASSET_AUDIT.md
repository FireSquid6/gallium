# Independent asset audit — scoped PASS

No material blocker found for **F2 `e06f740bcfda994c412ad76687c2d0fd961c1681`**, build `e06f740bcfda-final.zDruUfa7`, protocol 14. `d98989966a` adds only the [F2 acceptance record](GALLIUM_ASSET_ACCEPTANCE_F2.md), not executable changes. I reviewed frozen source and existing private evidence, not a new run. I did no exploit work, build, app launch, network probe or playback.

## Evidence identity

I matched all 348 archived source hashes to `git show` at F2, checked 426 build receipts and the 19-file bundle, and matched the native manifests (minibox omitted only the server). Logs report 266 passes: server 88, client 94, protocol 23, extension 2, bridge 5, focused Blink 52 + 2. This was an incremental Linux build, not clean SDK validation.

Manifest SHA-256 under `/data/gallium/`:

| Manifest | SHA-256 |
|---|---|
| `final.zDruUfa7/RECEIPTS.sha256` | `fa352fb238b67798bb104bef682036663c2d69e3973d371b71bcdd7abe7d8647` |
| `final.zDruUfa7/bundle/SHA256SUMS` | `29573f8a2f2e8d6e7ee61fc7b4f4f250cda84da6e6d3630b7fbdb742980e2e66` |
| `f2.fdAxk5Ka/evidence.sha256` | `a14482c70355922e8dc05714b7b98e3216930ec6c35baa180b540fe7579fec32` |
| `reflow.GnmLjwPP/evidence.sha256` (separate repair) | `50a178cfc725a62075b1a830327264d23614994877d2cea61969d2d6e6be85bb` |

All 350 F2 native entries verified. I reran these offline checks; all three outputs matched byte for byte:

```bash
set -eo pipefail
cd /data/gallium/f2.fdAxk5Ka
sha256sum -c --quiet evidence.sha256
./py -B wiki-check.py | cmp - wiki-check
./py -B verify.py | cmp - verified
./py -B render.py | cmp - render.log
```

## Trust and acceptance matrix

Native Chromium draw/decode attestations are trusted against page JS, **not a compromised renderer**. The browser independently checks original load or receipts, active document/frame, live surface, visible footprint and applicable player, controller and attachment. Opaque demand tokens authorize only live sent references; hashes identify content, ACKs return credit. Revocation fences unsent work, not copying or replay after handoff.

| Criterion | Evidence and scope of pass |
|---|---|
| Original static display | One cold Main Page visit, original no-CORS WebP request 79, commits 16 → 23 → 31. I independently hashed both 171×114 screenshot crops at (61,430); all 19,494 pixels matched the tight delivery each time. Controlled selected sources, crop, sprite, replacement and canvas taint matched; no hidden JPEG body or generic fetch path observed. |
| Demand, deltas and reset | `wire.688753`: usable baseline 20 at 34.7 ms; click → 21 with HTTP held, 22 → 24 with ACK held. Completion at ~20.5 s includes operator holds. Two exact 2 MiB transfers around an interrupted one (43/1/43 messages); reset 33 preceded stale ACK release, no stale continuation. Retained paint, not persistent cache. |
| Other rendering | GIF 61–63 and terminal green after reattach 65; protected GIF denied. SVG order, pixels and denial cases, repeated bitmap glyph, canvas and GL updates, taint and oversize fallback checked. Server GPU evidence only; client EGL fell back. |
| Clear media | Direct anonymous 206 and two sealed three-unit WebM batches matched native motion and private `clear.monitor` peaks 5341/5282 and 5340/4870. PCM follows the existing player pin and epoch, not a separate grant. Established pause, mute and Stop silent; underruns and transition tails occurred. No physical speaker, general streaming or timing claim. |
| Revocation and denial | Observer, former owner, takeover, withheld credit, reset and destruction covered. In-place seek, reopen and reuse had valid initial frames 411/432/451 respectively, then no video, chunks or PCM through reset. Incomplete, copied and covered batches denied. Protected-media vetoes were model-only; no CDM playback. |

## What changed and what remains

[Earlier F](GALLIUM_ASSET_ACCEPTANCE.md) remains a **non-pass**: four gray Wiki visits. From `45a6d3a` to F2 only documentation, `gallium/server/compose.cc` and its test changed. The replay proof admits disjoint fractional glyph rectangles, strokes one or three pixels wide with butt caps and miter limit four, CPU sigma-one shadows and linear ovals behind a disjoint hard clip. Recheck blur bounds if Skia or CPU replay changes. No new fetch, CORS, protocol or sandbox policy. The separate repair overlay matched all three reflow source/document hashes and 31 evidence entries; one tall-banner thumbnail matched at top and Home. **F2 had no organic banner.** Other protected boxes and a partial-rendering warning remained.

Strict batch SSH, no forwarding or trust update, isolated bwrap profiles and sandboxed child/GPU samples were recorded. `pair.log` and `cleanup` record three requested stops (143), adm destruction, client/Pulse and fixture teardown, and removal of private staging, sockets, profiles, temporary trust and keys. No live deployment. Cleanup conclusions rely on those records, not a fresh host inspection.
