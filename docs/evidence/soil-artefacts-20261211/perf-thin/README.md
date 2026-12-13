# Perf after narrowing the MACRO GI+probe admission — 9169e12

Build: renderbench at merge 4310534 (contains 9169e12 "keep thin foliage out of the GI+probe
admission" and f912d13). Camera 3 with the parent folder's full flags; cameras 0–2 quick
(`--warmup 10 --samples 1`). All 8 runs exit 0, no errors, `pipelineFailures=0`.

GPU time, `frames[].gpuMs` (camera 3: 4 frames; others: 1 frame):

| Camera | soil-daylight | v-r06 |
|---|---|---|
| c3 blade325 | 68, 97, 119, 123 | 72, 119, 131, 145 |
| c0 blade125 | 98 | 95 |
| c1 blade90 | 76 | 131 |
| c2 blade73 | 121 | 77 |

Same-machine references, soil-daylight c3: before 8a3422c 66–135 (span ≈122 ms);
8a3422c 175–388 (span ≈312–328 ms). The cost is back at the pre-8a3422c level.

MACRO counters (both scenes): c3 draws [11,0,1,1], thin [10,0,0,0], granular [0,0,1,1],
refusals appearanceDisabled 27, dynamicGi 8, lodFade 2, screenDetail 1. c0/c1/c2: draws
[10/9/10,0,1,1], thin [9/8/9,0,0,0], granular [0,0,1,1], dynamicGi 7/6/7. Thin foliage is back
at base; the soil keeps MACRO2/3.

Soil sRGB, brightest / darkest quartile of soil pixels, camera 3: soil-daylight (119,76,34) /
(40,21,2); v-r06 (195,152,93) / (68,43,14), identical to the 8a3422c result. The soil
keeps its grain and red-brown colour; grass looks the same as at 8a3422c.
