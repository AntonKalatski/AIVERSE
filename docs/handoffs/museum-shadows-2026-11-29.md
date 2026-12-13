# Museum shadows — handoff 2026-11-29

Branch `museum/shadows` (worktree `/home/claude/wt-shadows`), based on `feature/material-showcase-20261129`
37ca4e6d0. Commits: 07aa47540 (coordinator: bilinear tent PCF), ca6c44eba (this stage: code, tests, generator),
this handoff commit on top (see `git log`).

## Diagnosis (owner screenshots, Metal)

| Screenshot | Light | Cause |
|---|---|---|
| sawtooth along top/right edges of coloured boxes (hall 2) | point lights (grid, baked cubes) | nearest-texel compare + the stored hit plane of the *box top* was extended across the convex edge onto the side face (plane correction), so a band below every edge failed the depth test |
| stair-step box shadow on the floor (hall 3), stepped light wedge on the wall (hall 3) | hall 3 point light | nearest-texel binary compare, 128 px cube |
| huge stairs on the curved drum wall | atrium point light (0, 9.5, 0), r = 14, or a ramp uplight | 128 px cube 11 m away (17–26 cm per texel), binary compare; crisp edges rule out the sun, whose filter is PCSS 24 taps. The sun cannot reach the drum wall through the oculus anyway (oculus r 4.2 at 15 m, sun 10.7° off vertical: the sun patch stays within r ≈ 7 m) |
| jagged, banded self-shadow on the ribbed STRATA sculpture; knot shadow on the hall 5 floor | **the sun**, leaking into the halls | STRATA instances are not in the baked point-shadow geometry, so these shadows can only come from the sun map. The roof annulus and every hall ceiling are one-sided quads facing *down*; the sun shadow pass culls back faces (`Renderer3D` `shadowPipe_` and model shadow pipelines: `CullMode::Back` unless `doubleSided`), so roof and ceilings cast no sun shadow and the sun lit the atrium under the roof and the hall interiors. The sculpture's banding is sun self-shadowing of STRATA clusters at grazing angles |

Sun map resolution itself is fine for this scene: bounds about 44 × 16 × 44 m, 4096 px map → about 1.2 cm per
texel (6 cm along a vertical wall at the 10.7° sun). No cascade work was done (see "Not done").

## Changes

- `engine/render/LightShaders.h` (GLSL and MSL kept identical in logic):
  - `gridVisibility(offset, direction, n, ndl, taps)` now takes the receiver normal: **normal offset** of the
    lookup point by `texel * (0.5 + 1.5 * sin θ)` (texel = 2·d/res, θ = angle to the light), slope bias reduced
    to `meta.y + texel * 0.5 * (1 - ndl)`.
  - **Receiver-plane correction gated**: a stored hit plane is extended to the receiver ray only when it is
    parallel to the receiver (`|n_hit · n| > 0.8`); this removes the convex-edge sawtooth band.
  - **Seams**: filter texels past a face edge continue on the neighbouring cube face
    (`gridCubeWrap`, helpers `gridCubeFace`, `gridCubeRay`) instead of clamping (smeared seams).
  - Kept the coordinator's 4×4 tent (16 fetches per light and pixel; taps ≤ 1 = bilinear 2×2). Cost: with
    the museum's worst cell (hall 2, 5 coloured lights + neighbours) ≈ 100–130 RGBA32F fetches per pixel;
    unchanged from 07aa47540.
- `apps/renderbench/SceneAssets.h`, `Bench.h`: optional per-light `pointLights[].shadowResolution` (16..256,
  default `pointShadowResolution`), atlas budget checked over the sum (4 194 304 texels), report
  `staticPointShadowTexels`. Part of the light-cache key automatically (recipe hash).
- `tools/renderbench/museum_showcase.py`:
  - shadow resolutions: atrium centre light 256, hall 2 coloured lights and hall 3 light 192, ramp uplights 160,
    others 128 → 3 711 001 shadow texels (was 2 457 625), about 59 MB RGBA32F (was 39 MB), plus ~22 k grid cells.
  - `Scene.two_sided()`: outer wall, roof, oculus rim, hall walls and hall ceilings use `…TwoSided` materials
    (glTF `doubleSided`) so they cast the sun shadow; the sun enters only through the oculus.
- `demos/museum/run.command`: regenerates the scene when the generator is newer than `scene/scene.json`
  (keeps `strata/cooked` and `terra/`); without this the Mac would keep the old scene.
- Tests: `tests/render/StaticLightGrid.cpp` (mixed per-light resolutions in one atlas),
  new `tests/render/light_shaders_glsl_test.cpp` + CTest `light_shaders_glsl` (glslang: GL 3.3, ES 3.00, 4.50).
- `demos/museum/README.md` limits updated.

## Tests really run (Linux x86_64, gcc, build tree `/home/claude/build-shadows`, Release, Ninja; BUILD_VOLUME is a Mac volume, not available here)

All at source SHA ca6c44eba (working tree identical before commit):

- `ninja aiverse_static_light_grid_test && ./aiverse_static_light_grid_test` → exit 0, all sections PASS
  (including the new mixed-resolution atlas check; first attempt of the new check failed on a test bug -
  picked a cell with one light - fixed before commit).
- `ninja aiverse_light_shaders_glsl_test && ./aiverse_light_shaders_glsl_test` → `GLSL 330 core: OK`,
  `GLSL ES 300: OK`, `Vulkan-style GLSL 450: OK`, exit 0.
- `apps/renderbench/main.cpp` with the exact renderbench compile flags plus `-fsyntax-only` (`-Wall -Wextra`):
  exit 0, no output (physics/`--walk` not enabled in this tree).
- `python3 tools/renderbench/museum_showcase.py /tmp/shadowwork/museum --no-strata` → 25 lights, 8 cameras;
  checked: shadow texels 3 711 001 (< 4 194 304), materials `ConcreteBlocksTwoSided`, `ConcreteStudsTwoSided`,
  `ConcreteBlocksDarkTwoSided`, `GalleryWhiteTwoSided` with `doubleSided: true` on roof/wall/ceiling nodes.
- CPU port of old vs new `gridVisibility` (scratch harness, not committed) on a 0.6 × 1.6 × 0.6 m box on a floor,
  light 2.6 m high, 128 px bake: side-face band 15 cm under the top edge mean darkness 0.066 → 0.000; top face
  0.022 → 0.000; open floor 0 → 0; cast-shadow profile and contact shadow at the box base identical (no
  peter-panning).

## Not run / not verified

- MSL was not compiled (no Metal on Linux). Vulkan/GL GLSL only through the glslang front-end test above.
- No renderbench capture: the full `aiverse_renderbench` build on this 2-core shared box was not completed; all
  visual verification is for the Mac.
- Merged-tree Mac quick gate (`run-tests.sh --quick`).

## What to check on the Mac (`./run.command stills`, then `walk`; cameras in `demos/museum/scene/scene.json`)

The first run regenerates the scene (generator newer) and rebakes the point shadows (more texels, a few seconds more).

1. Camera 1 `Hall2-Luma` (and walking among the pillars): no sawtooth along the top and vertical edges of the
   boxes; soft coloured shadows, no dark band under the top edges.
2. Camera 2 `Hall3-GI`: box shadows on the floor smooth (no stairs), the light wedge on the white wall
   smooth-edged; look at the room corners for cube-seam lines (should be none).
3. Camera 7 `Ramp` and walking up the ramp facing the drum wall: the ramp shadow on the wall must be a smooth
   diagonal, no 20–50 cm stairs.
4. Camera 5 `Atrium` and camera 6 `Terrace`: **look changes** — the sun now enters only through the oculus
   (a sunlit disc on the planter/floor and the volumetric shaft), the area under the roof is lit by the point
   lights, GI and sky only. Check exposure is still acceptable; if too dark, raise the atrium lights or
   `dynamicGI` sky, do not make the roof one-sided again.
5. Camera 4 `Hall5-STRATA`: no sun inside the hall any more → no banded self-shadow on the ribbed shell, but
   also no floor shadow under the sculptures (they are not in the baked point-shadow geometry; follow-up).
6. Camera 0 `Hall1-Materials`, camera 3 `Hall4-Glass`: no sun patches on the floor; check for peter-panning (shadows
   detached from contact) caused by the normal offset at box bottoms — it should be at most ~1–2 cm.
7. Frame time in hall 2 (`--profile full`), compare with the previous build.

## Not done / next steps

- Sun cascades / camera-fitted sun map: not needed for the reported artefacts (none is a sun-resolution
  problem; see table). A single map is fitted to `setShadowBounds`; for big first-person worlds a
  cascaded or camera-fitted map with stable snapping is still the right shared-engine follow-up
  (`Renderer3D::computeShadowMatrix`, `AIVERSE_GLSL_SHADOW`/`AIVERSE_MSL_SHADOW`, STRATA preview
  `sunViewProjection`). A camera-fitted single map alone would leave receivers outside it unshadowed
  (light leaks in the halls), so it must come with cascades.
- Engine-wide: one-sided architecture casts no sun shadow from its back side (shadow pass culls back faces).
  Content can use `doubleSided`; an optional two-sided shadow-caster flag per model would be a shared fix.
- STRATA sculptures as point-shadow casters (coarse STRATA/HLOD proxy in `StaticShadowGeometry`).
