# Embedded bitmap glyph smoke

Follow the [M8 disposable two-machine setup](../../../GALLIUM_M8_SMOKE.md) with a server whose `Noto Color Emoji` is the single-strike CBDT/CBLC version. Serve this directory as `/bitmap-glyph/` and also stage `/m8/late-paint.html`. No client font installation is needed.

1. At **Bitmap glyph ready**, require ordinary A/B and C/D outlines around one 24px and two adjacent 48px color faces. Expect three image draws referencing the same native-size asset, no placeholders and no warning.
2. Click **Toggle image budget**. The green square uses 1 MiB of deferred static RGBA (512 × 512 × 4), not the inline budget. Require all three color faces, intact letters and no partial-rendering warning.
3. Toggle again. Require all three faces at their previous positions and no warning.
4. On `/m8/late-paint.html`, toggle on. The former gray glyph between A and B should now be a color face. The repeated image must show three green then one gray with a warning. Toggle off to clear it.

The exporter only decodes an original embedded PNG for a glyph without a path. It uses the shaped origin and strike bearings, not the rounded placeholder bounds. Unsupported strikes or exhausted budgets retain the existing fallback. This does not test COLR, sbix, or synthesized glyph images.

## Historical pair (before separate static draw accounting)

`bitmap.lkfAuVoMa`, evidence `/data/gallium/bitmap.lkfAuVoM/`: `a.build`, `a.pair`, `a.sandbox`, `a.renderer`, `a.journal`, `a.apps.log`, `first.png`, `budget.png`, `recovered.png`, `lateon.png`, `lateoff.png`. Client presentations 7 → 8 → 10 showed 3 → 0 → 3 faces; 14 → 15 covered late paint. Source-zero resets occurred during resize and navigation, not the toggles.

Read-only observer baselines `budget.json` and `recovered.json` show three `missing-glyph` commands versus three draws of one 136 × 128 asset. `check-font.py` independently located U+1F600 (glyph 883, 109 ppem, bearing 0/101) in the installed server font. Its PNG decoded by ImageMagick matched the wire RGBA byte for byte (`rgba.sha`). The font had no outline tables. The cc raster guards remained enabled.
