# Soil/grass artefact isolation — 2026-12-11

Scene `v-r06-soil-daylight.json` (museum grass close-up), camera 3, `aiverse_renderbench`
Release/Metal built from b7c76fec1f. Common environment: `AIVERSE_PRISMA_TEMPORAL=1
AIVERSE_PRISMA_JITTER=1 AIVERSE_PRISMA_AUTO_EXPOSURE=1 AIVERSE_BENCH_QUICK=1`; flags
`--profile hdr --camera 3 --warmup 25 --samples 4 --freeze-time 0`. Variants use copies
of the scene; the original was not edited.

| Variant | Change | Result in crops |
|---|---|---|
| A | baseline | Soil: bright stair-stepped parallelograms and a dark band with notched, blocky edges. Blade: large dark polygon with stepped edges across lit blades. |
| B | `macroShadowRadius`, `macroShadowMinRadius`, `macroShadowPrecision` removed (no MACRO local sun map) | Both artefacts gone: soil evenly lit, blade crop has no dark polygon. Grass casts almost no visible shadow on the soil. |
| C | `macroMode: "off"` | Pixel-identical to A. |
| D | `look.sunShadowCascade` removed (fallback cascade 24 m) | Crops pixel-identical to A; the full frame differs only far from the subject. |
| E | temporal + jitter off | Same artefact shapes and positions; edges harder/more aliased. |
| F | auto-exposure off | Same shapes; whole frame much darker. |
| B2 (extra) | `look.sunIntensity: 0` | Frame nearly black; artefacts not visible. |
| G (extra) | only `macroShadowPrecision` removed | Artefacts remain; blade polygon edges softer, soil stepped patches still present. |

Conclusion: the artefacts come from the MACRO local sun shadow map (radius 3 m), not from
MACRO materials, the far cascade, TAA/jitter or auto-exposure. The precision override
sharpens them but is not the sole cause.

Report keys for A: `macroMode` auto, `macroShadowActiveRadius` 3, `shadowWorldTexelMetres`
0.00282, `renderSettings.sunShadowCascadeRadius` 1000 (4096), `shadowResolution` 4096,
`shadowPcfSamples` 16, `macroDetailDraws` [13,0,0,0], `macroFocusTier` 0. No
`macroShadowFallbackCascade` except in D (24). B: `macroShadowActiveRadius` 0,
`shadowWorldTexelMetres` 0.0295. G: texel 0.00328. The MACRO review HUD is not available
in capture runs (`--macro-review` cannot be combined with `--capture`).

Crops: soil 400x300 at (1400,720); blade 400x300 at (520,260), in 1920x1080 frames.
`AIVERSE_SHADOWS=off` was tried for B and had no effect under `--profile hdr`
(identical to A), so B removes the MACRO shadow keys instead.
