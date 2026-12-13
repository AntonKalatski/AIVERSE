# MACRO with dynamic GI and reflection probes — 8a3422c

Build: renderbench at merge 927cc2e (contains 8a3422c). Before: 4a2f3c6 build. Camera 3 with the
full flags of the parent folder; cameras 0–2 with `--warmup 10 --samples 1`. Every camera also run
with `AIVERSE_MACRO_AUTO_DETAIL=1`: all 16 auto-detail captures are byte-identical to as-is.
All 32 runs exit 0; no shader/pipeline errors (`pipelineFailures=0`, no Metal compile errors).

| Scene / camera | macroDetailDraws | macroRefusals | thin | granular | wind |
|---|---|---|---|---|---|
| both, c0 blade125 | [8,1,2,1] | appearanceDisabled 30, lodFade 2, screenDetail 6 | [7,1,1,0] | [0,0,1,1] | [0,0,0,0] |
| both, c1 blade90 | [8,0,2,1] | appearanceDisabled 30, lodFade 2, screenDetail 6 | [7,0,1,0] | [0,0,1,1] | [0,0,0,0] |
| both, c2 blade73 | [8,1,2,1] | appearanceDisabled 27, lodFade 2, screenDetail 6 | [7,1,1,0] | [0,0,1,1] | [0,0,0,0] |
| both, c3 blade325 | [9,1,2,1] | appearanceDisabled 27, lodFade 2, screenDetail 7 | [8,1,1,0] | [0,0,1,1] | [0,0,0,0] |

Before (4a2f3c6) every camera was [11–13,0,0,0] with refusals `dynamicGi` 9–11 and `lodFade` 2.
`macroFocusTier` stays 0. `macroDynamicGiBound` true, dynamic GI backend cpu, reflection probes
baked 10, active 4–5 per camera, unchanged from before.

Look (camera 3): the soil now shows the MACRO granular grain and a warm red-brown colour instead
of a pale flat tan. The bright stair-stepped patches are much less prominent (now dark-brown steps,
still visible near blade shadows); the dark stepped polygon on the blades is unchanged (it is a
shadow-map artefact, not MACRO). No visible MACRO tier seam in any camera; GI and probe-lit
signage (cameras 0 and 2) still present. Grass blades look the same.

Soil sRGB, brightest / darkest quartile of soil pixels (mean):

| Capture | lit | shadow |
|---|---|---|
| soil-daylight c3, before | (167, 136, 99) | (49, 36, 16) |
| soil-daylight c3, after | (119, 76, 34) | (40, 21, 2) |
| v-r06 c3, before | (228, 208, 177) | (90, 73, 43) |
| v-r06 c3, after | (195, 152, 93) | (68, 43, 14) |

Lit red/blue went from 1.7 to 3.5 (soil-daylight) and 1.3 to 2.1 (v-r06); the albedo texture's
ratio is 3.0, so hue now follows the texture.

Cost: GPU time per frame on camera 3 went from 65–130 ms to 310–390 ms (both scenes,
`frames[].gpuMs`), CPU unchanged at about 13–14 ms. Needs a look before this ships.
