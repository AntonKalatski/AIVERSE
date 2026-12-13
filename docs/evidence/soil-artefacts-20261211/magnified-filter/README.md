# MACRO close-up sun shadows: stepped edges on blades and soil (filter wider than the blocker search)

Base: 8486d432cf. Fix: `engine/render/Shaders.h` `shadowAtSurfaceNear`, GLSL and MSL twins, one line each:
`r = min(r, searchR);` after the PCSS radius is chosen.
Metal, Release, arm64, Apple M3 Ultra, `aiverse_renderbench` only. Before and after binaries were built from
the same worktree (before = 8486d432cf as is, after = 8486d432cf + the fix, uncommitted at capture time), so
both reports carry revision `v3.2.0-374-g8486d432cf`. Runs were interleaved before/after per camera:

```
AIVERSE_PRISMA_TEMPORAL=1 AIVERSE_PRISMA_JITTER=1 AIVERSE_PRISMA_AUTO_EXPOSURE=1 AIVERSE_BENCH_QUICK=1 \
  aiverse_renderbench --scene <v-r06.json | v-r06-soil-daylight.json> --profile hdr --camera N \
  --warmup 25 --samples 4 --freeze-time 0 --output <tag>-report.json --capture <tag>.ppm
```

Scenes are the museum originals (copies in `../scene/`), run from their own folder so assets resolve.

## Cause

The magnified-filter hypothesis was tested first and is not the cause:

| Variant | Change | Result (v-r06 c3) |
|---|---|---|
| r25 / r35 | magnified minimum radius 1.5 -> 2.5 / 3.5 texels | edges slightly softer, the scalloped steps stay (`edge-zoom-v-r06-c3.png`, middle) |
| all15 | `magnified` computed for every receiver, not only displaced/thin | almost no change in v-r06; soil-daylight byte-identical |
| fixed 3 texels (diagnostic) | PCSS radius replaced by 3 texels | steps gone, the blade shadow becomes a coherent darker band |

The last row points at the PCSS radius. Since 19d94683bd the blocker search is bounded to six texels
(`searchR`), but the filter radius `r` still comes from the penumbra estimate and is only capped by
`shadowSoftness` (0.09 m here: about 73 texels in v-r06, 32 in soil-daylight; six texels are 7.4 mm / 17 mm).
Where a pixel's six-texel search finds no blocker, the function returns lit (or `sunPlaneCoverage`) at
once; one texel further in, the search finds the caster and the filter is up to 12x wider than the search
and averages a wide, partly shadowed disk. The visible shadow edge is therefore the outline of the 16-tap
search disk dilated around the caster: a scalloped, stair-stepped line on blades, and stepped patches where
blade shadows cross the soil. The shadow-map content and its magnification are not the cause.

Fix: keep the filter inside the search (`r = min(r, searchR)`). The minimum radii (1.5 texels magnified,
0.5 otherwise) stay below the six-texel search, so they are unchanged. No scene- or game-specific code.

## Result

- `crops-v-r06-c3.png`, `crops-soil-daylight-c3.png`: blade crop 400x300 at (520,260) and soil crop
  400x300 at (1400,720), 2x nearest, before | after.
- `edge-zoom-v-r06-c3.png`: 140x200 at (740,300), 3x nearest: before | radius 3.5 texels | after.
- `full-c3.png` (0.4x), `full-c012.png` (0.25x): full frames, before/after.
- v-r06 c3: the scalloped mid-tone band on the blades right of the crop centre is replaced by a smooth blade
  shadow; the stepped dark patches and notched light patches on the soil are gone; soil keeps soft blade shadows.
- soil-daylight: same direction, the change is smaller (coarser map, softer to start with).
- Look change: blade shadows on blades are darker and more defined in cameras 0-3 of both scenes, because
  the wide, faint penumbra that only existed inside the six-texel search is gone. No new light leaks,
  acne or peter-panning seen at full-frame scale; contact shadows under blades are kept.
- GPU ms (`gpu-ms.txt`, median/min/max of 4 samples): within run-to-run noise, after is not slower.

| Run | before median | after median |
|---|---|---|
| v-r06 c0 | 71.6 | 65.2 |
| v-r06 c1 | 82.2 | 62.0 |
| v-r06 c2 | 65.3 | 68.9 |
| v-r06 c3 (two runs) | 117.8 / 114.6 | 117.8 / 114.2 |
| soil-daylight c0 | 103.2 | 96.2 |
| soil-daylight c1 | 81.4 | 80.0 |
| soil-daylight c2 | 93.1 | 89.3 |
| soil-daylight c3 (two runs) | 123.7 / 122.2 | 120.5 / 114.3 |

Report keys (both binaries, c3): v-r06 `macroShadowActiveRadius` 0.6, `shadowWorldTexelMetres` 0.001228;
soil-daylight 3 / 0.002815; `shadowResolution` 4096, `shadowPcfSamples` 16, `macroFocusTier` 0.
All runs exit 0, `complete: true`, `error` empty. `reports/` holds the c3 reports (font path made relative).

## Tests (Metal, Release, tests tree built from the fixed source)

`ctest -R '^macro_|^sun_vsm_renderer_casters_metal$'` with `AIVERSE_MACRO_GPU_TESTS=ON`: 21/21 passed,
including `sun_vsm_renderer_casters_metal`, `macro_renderer_metal`, `macro_renderer_materials_metal`,
`macro_renderer_materials_pooled_metal`, `macro_renderer_gallery_metal`, `macro_gpu_screen_metal`.
The GLSL twin (Vulkan/GL) was not compiled or run here.
