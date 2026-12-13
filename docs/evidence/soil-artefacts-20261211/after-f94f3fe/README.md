# After f94f3fe — MACRO local sun map shrunk to the framed close-up

Build: merge of f94f3fe898 into the evidence branch tip. Before: b7c76fec1f. Same
environment and flags as the parent folder; camera 3.

| Scene | macroShadowActiveRadius | shadowWorldTexelMetres | Pixels |
|---|---|---|---|
| v-r06-soil-daylight, before | 3 | 0.00282 | — |
| v-r06-soil-daylight, after | 0.75 | 0.000588 | changed |
| v-r06, before | 0.6 | 0.00123 | — |
| v-r06, after | 0.6 | 0.00123 | byte-identical to before |

soil-daylight, after:
- Soil: the coarse bright stair-stepped parallelograms are reduced to thinner streaks
  with much finer steps; still visible where blade shadows cross the soil. The dark
  band's notched edge is smoother.
- Blade: the dark polygon behind the blades remains, same place and size, now with
  fine saw-tooth edges instead of coarse blocks. Reduced, not removed.
- Background grass beyond the near map is visibly lighter (less self-shadowing from
  the 1000 m cascade). No hard seam line seen; no acne or peter-panning seen in the
  crops.

v-r06 already used a 0.6 m map, so the change has no effect there.

`macroShadowFallbackCascade` is absent in both scenes (both author `look.sunShadowCascade`).
Crops: soil 400x300 at (1400,720), blade 400x300 at (520,260), background 600x340 at
(1300,40), in 1920x1080 frames.
