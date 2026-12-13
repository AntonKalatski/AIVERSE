# Museum planter soil: shadows, fill light, 256 px maps, exposure — 2026-12-11

Branch: `fix/museum-soil-quality` (main merged in at `eddddffc95`).

## Commits
- `da7e0c9f55` Walk presets measure the planter-local sun map from the soil
  (`macroShadowGround {y, releaseAltitude}` in renderbench); above the release
  altitude (standing eye) the whole-model map returns.
- `bbe4e88718` `setShadowPrecision(..., maxFilterTexels)`: caps the sun PCF/PCSS
  radius at N map texels (walk preset: 6). The local map has ~0.3 mm texels, so
  the 9 cm world softness spread a fixed tap disk over ~300 texels (chevrons,
  dark wedges, grey veil). Shaders.h (GLSL + MSL): magnified receivers filter at
  least 1.5 texels and skip `sunPlaneCoverage` (stair steps on blade shadows).
- `b0d1f56880` Under a capped radius: 12 taps instead of 24 and no PCSS blocker
  search (soil close-up GPU 29.9 -> 25.1 ms, M3 Ultra).
- `ceabafb15a` Interior volumes take an optional `fill` (0..16): a floor under
  ambient visibility inside the box (LightShaders.h GLSL + MSL, packed in the
  spare yaw slot; 0 = unchanged). Walk presets add one over the planter (fill 8):
  the baked grid sees the soil under the grass as closed, so its shade was black.
  Soil maps ship at 256 x 256 (`museum_soil.SOIL_TEXTURE_SIZE`); grain pigment
  darker (grainMix .5, grainTint .2, base colour .5).
- `f4372fa8c5` Crumb relief tiles: one mesh per tile of the 3 x 3 group, crumbs
  fade over the outer ring (no line where the group meets the transition ring;
  `museum_soil.RELIEF_HALF`). Renderbench applies recipe `prismaVolumes`; walk
  presets meter -1 EV for an eye below ~0.9 m over the planter (standing view
  unchanged: mean frame value 0.409 -> 0.409). Balanced preset: sharpen 0.3
  after the 0.88 temporal history.

## Evidence (Mac Studio, Apple M3 Ultra, renderbench walk captures, 1920x1080)
- Soil Laplacian variance (sharpness) at the 40 mm / 6 cm cameras: TAA 0.88
  648 / 631; + sharpen 0.3: 1316 / 1290; TAA off 1460 / 2022 (aliasing).
- GPU p50: 3 x 3 soft edge 41.0 / 35.3 ms (40 mm / 6 cm) vs 3 x 3 before
  ~44-55 / 35.6 ms (run-to-run noise up to ~10 ms); 5 x 5 soft edge 61.4 /
  54.0 ms; 7 x 7 84-89 / 81-88 ms.
- `ctest -R '^macro_'` 11/11 PASS on the branch after the main merge.
- Android Vulkan: not rerun for this branch.

## Next
- A 5 x 5 crumb group (RELIEF_HALF = 2) gives more crumbs around the eye at
  about +20 ms on the soil close-ups; the relief material's cost scales with
  its screen area, not with crumb triangles.
- The performance walk preset renders at renderScale 0.5 (soft by design).
