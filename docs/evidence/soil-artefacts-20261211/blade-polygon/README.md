# Dark stepped polygon on lit grass blades (soil-daylight, camera 3)

Build: branch tip 4310534 (same code as main d37ec3eab6), Metal, Release.
Run: `AIVERSE_PRISMA_TEMPORAL=1 AIVERSE_PRISMA_JITTER=1 AIVERSE_PRISMA_AUTO_EXPOSURE=1 AIVERSE_BENCH_QUICK=1 aiverse_renderbench --scene <copy> --profile hdr --camera 3 --warmup 25 --samples 4 --freeze-time 0`.
Each variant is a copy of `scene/v-r06-soil-daylight.json` (see `../scene/`) with one change. Crop: 400x300 at (520,260), shown 2x nearest.

| Variant | Change | shadowWorldTexelMetres | Polygon |
|---|---|---|---|
| a | none (softness 0.09, map 4096, MACRO radius 3, bias 0.35) | 0.00282 | present, stepped edges |
| b | look.shadowMapSize 8192 | 0.00141 | same shape, size and step size |
| c | macroShadowRadius = macroShadowMinRadius = 1.5 | 0.00182 | same |
| d | both = 0.75 | 0.00133 | same |
| e | look.shadowSoftness 0 | 0.00282 | gone; hard, blade-shaped shadows everywhere, incl. a dark band where the polygon was |
| e | look.shadowSoftness 2 | 0.00282 | gone; all blade shadows washed out |
| f | macroShadowPrecision.biasTexels 0.5 | 0.00282 | same as a |
| f | macroShadowPrecision.biasTexels 3 | 0.00282 | same shape, slightly lighter |
| extra | look.shadowSoftness 0.03 | 0.00282 | polygon shifts/changes shape, still straight-edged |
| extra | look.shadowSoftness 0.0085 (3 texels) | 0.00282 | gone; soft, blade-shaped shadows |
| extra | AIVERSE_SHADOW_TAPS=48 | 0.00282 | same as a |
| extra | AIVERSE_SHADOW_TAPS=4 (fixed taps, no blocker search) | 0.00282 | gone; soft blade shadows |
| g | grass castShadow off | n/a | not possible: no per-model or per-material cast-shadow override in renderbench scene JSON or glTF extras |

## Reading
- Not coarse texels: halving the texel (b, d) leaves shape, size and step size unchanged.
- Not acne/bias: bias 0.5 and 3 keep the same outline.
- Not a missing/clipped caster: with softness 0 the same blades cast hard shadows over the region.
- It follows the PCSS path only: it appears with the blocker search (12/24/48 taps) at a 9 cm search radius (= 32 local-map texels over 3-8 mm blades) and disappears with fixed 4-tap PCF or a radius of a few texels. The outline is the union of the sparse blocker-search footprint around thin casters: inside it a blocker is found and the penumbra collapses to a hard, dark shadow; outside the 9 cm filter washes blade shadows out.

Fix direction: cap the MACRO local map's search/filter radius in texels (the far cascade already clamps to 1.5-3 texels), or scale shadowSoftness to the local map.
