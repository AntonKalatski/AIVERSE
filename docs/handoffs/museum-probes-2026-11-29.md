# Museum local reflection probes — handoff 2026-11-29

Branch `museum/probes` (clone `/home/claude/wt-probes`), from `feature/material-showcase-20261129`
1096032e (already contains `museum/ssr` 0df91dd17 / 7428e59f6), `main` merged in (aaf62b0c), the
feature branch merged again before the stage commit (aba0d0f3, VIVID changes only).
Code commit **dd956d13**; GPU-test fix + evidence **8c8df38e**; this handoff is the next commit.
Feature manifest: `docs/features/reflection-probes.json`.

## Problem
SSR misses (camera looking down: the floor's reflected rays leave the top of the screen; rays
leaving the room; behind objects) fell back to `ambSpec = env * (F0*AB.x + AB.y)` where `env` is the
global environment atlas (tex13) or, in the museum (no HDR environment), the sky/ground hemisphere
colour. A polished hall floor reflected a uniform grey-blue sky; hall 4's mirror floor looked like
frosted glass lit from the sky.

## What was done (dd956d13)
- `engine/render/ReflectionProbes.h` (GPU-free, any game): `ReflectionProbe {id, position, boxMin,
  boxMax, blendDistance (default 0.5 m, fades OUTSIDE the box so floors/walls on the box faces get
  full weight and door openings blend), resolution (face px, 16..512, default 128), intensity 0..8,
  enabled}`, `reflection_probe::parse / toJson / validate` (unknown keys, flat boxes, capture point
  outside the box, duplicates, > 15 probes are errors), `boxProject` (far box hit seen from the
  capture point, rough lobes lean back to R by alpha = rough^2), `weight`, `blendAt` (front-to-back,
  smaller box first), `selectActive` (enabled + baked + box visible, 8 nearest, then by volume),
  `packUniforms`, atlas layout (one row of 130x264 tiles, <= 15 tiles = 1950 px wide).
- `engine/render/ReflectionProbeShaders.h`: model GLSL + MSL (`reflectionProbeSpecular`, weights,
  box projection, band sampling) kept in sync; the probe permutation's U1 = the shared frame block +
  `u_reflectionProbe[25]` (std140 order checked by the unit test); fragment-shader GGX prefilter of
  the six faces into one tile (bands 0..3 = `EnvironmentIbl.h` layout, 256 GGX samples; band 0 is a
  4x4 box filter of the texel so thin LED strips do not alias into dashes). A fragment shader, not
  compute: runs on GL 3.3, GLES 3 / WebGL 2, Metal, Vulkan.
- `engine/render/Renderer3DProbes.cpp` + hooks (`Renderer3D.h/.cpp`, `Renderer3DModels.cpp`):
  - API: `setReflectionProbes`, `rebakeReflectionProbes(delayFrames=1)`, `setReflectionProbesEnabled`,
    `setReflectionProbeBakeBudget(perFrame, 0 = all)`, `setReflectionProbeStaticOnly`,
    `reflectionProbeStats()` (probes, baked, pending, active, bakes, lastBakeMs, atlas size, error).
  - Bake: in `render()` before the sun shadow pass, only while probes are pending (2 frames after
    `setReflectionProbes`). Per probe: sun shadow map fitted to the probe box, six faces
    (`makeCubemapCameraViews`, identity pose; face format = the frame's: RGBA16F for an HDR/PRISMA
    frame, RGBA8 + sRGB decode otherwise), lit meshes + rigid models opaque and translucent, probes
    off while capturing (one bounce, no feedback), then the prefilter into the tile. `beginScene`
    keeps models near pending probes in the item list (`probeCaptureKeep_`); rigid parts are re-culled
    per face (`auxiliaryModelPass_`), skinned/morph/custom-stream models are never captured,
    `staticOnly` keeps only `kDrawStatic`. All main-view state is restored; the main shadow pass then
    rebuilds its own map.
  - Shading: permutation bit 21 (`kKeyReflectionProbes`) once >= 1 probe is baked; the atlas uses the
    first texture slot the permutation leaves free (`modelUsedTextureSlots` in
    `ModelSamplingPolicy.h`, same rule at pipeline creation and draw binding; no slot left on a
    16-slot GL device -> that material keeps the global path). Not used at `MaterialQuality::Low`, in
    shadow / LUMA material-capture passes. Metal GPU-authored ICB draws are off while probes are
    bound (as with the HDR environment).
  - Model shader (GLSL `kModelFS` + MSL `kModelMSL`): after the environment band block
    `env = mix(env, probeSpec, probeTotal)`; `ambSpec *= mix(giOcc, 1, probeTotal)` (the probe saw its
    occluders; baked-GI specular occlusion only for the global part). Outside every box, without
    probes, or without the define the arithmetic is the previous one (only guarded code added).
  - Diffuse ambient (band 4) stays global: the light grid, baked GI probes / lightmaps and dynamic GI
    already own interior diffuse; a second diffuse source would double-count or fight them.
- SSR integration: unchanged blend `(reflected*(F0*AB.x+AB.y) - ambSpec)*ao*hit` (forward) and the
  PRISMA pass that returns the source colour on a miss (which now contains the probe `ambSpec`).
  Units match: faces are rendered by the same lit/model shaders into the same pre-exposure scene
  format, no PRISMA/exposure, so a hit and a miss differ only by what the probe cannot see (one
  bounce: glossy surfaces inside the probe show the global env; no light halos, particles, terrain,
  PRISMA sky; box-projection parallax error away from the capture point).
- Data hooks: renderbench recipe `"reflectionProbes"` + `"reflectionProbeBake": {"perFrame",
  "staticOnly"}` (off in profile `low` and with `AIVERSE_REFLECTION_PROBES=0`), per-row stats
  `reflectionProbesBaked/Active/Bakes/BakeMs/Error`; walk time-of-day: `rebakeReflectionProbes()` once
  a preset blend settles (or immediately without a blend). `GameClient::configurePrisma(map)` reads
  the map's `"reflectionProbes"` for any game.
- Museum: `tools/renderbench/museum_showcase.py` `reflection_probes(halls)`: halls 1-6 (box = the
  hall + the 0.4 m door reveal, capture 2.5 m inside the door at 1.8 m), the dark room (room
  rectangle), the atrium (drum box, capture at (0, 2, -5.4) between planter and ramp); 256 px faces.
  `scene.json` is generated (not in git): `run.command` regenerates it because the generator changed.
- Tests: `tests/render/reflection_probes.cpp` (CTest `reflection_probes_unit`), probe permutations
  and prefilter in `tests/render/ssr_shader_compile.cpp`, real-backend
  `tests/render/reflection_probes_gpu.cpp` (`aiverse_reflection_probes_gpu <prefix>`, not in CTest:
  needs a window).
- Docs: `docs/agents/lighting.md` (section), `docs/prisma.md` Stage 99.2, `demos/museum/README.md`,
  `skills/visuals/aiverse-lighting/SKILL.md`, roadmap entry in `docs/devlog/systems.json`.
  `docs/capability-status.json` has no rendering/reflection area, so it is unchanged.

## Tests really run (Linux x86_64, clang 18, Release, `/home/claude/build-probes`,
`-DAIVERSE_SPIRV_OPT=OFF -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_RENDERBENCH=ON`, Xvfb, Mesa 25.2)
- `aiverse_reflection_probes_test`: ok (report `docs/evidence/reflection-probes-unit-linux.json`, SHA 8c8df38e).
- `aiverse_ssr_shader_compile_test`: PASS, 97 PASS lines (48 probe permutations: plain, normal map,
  + HDR environment (slot 14), instanced, dynamic GI (slot 14), lightmap, GI probes, skinned; GLSL ES
  3.00 / GLSL 3.30 / SPIR-V, LDR + HDR; prefilter 6/6) (`reflection-probes-shader-compile-linux.json`).
- `aiverse_reflection_probes_gpu`: GLES3 llvmpipe ok and Vulkan lavapipe ok — floor mean RGB
  0.84/0.04/0.06 (red ceiling through the probe) vs 0.06/0.24/0.88 without probes (blue hemisphere);
  bake 26 ms / 16 ms; reports `reflection-probes-gpu-{gl,vulkan}-linux.json`, images
  `docs/evidence/museum-probes-20261129/test-*.png`.
- `aiverse_planar_mirror --unit`: ok (renderer hooks shared with the mirror pass).
- renderbench museum, GL llvmpipe, `--profile full`, `--no-strata` scene without TerraWeave models,
  960x540, `--warmup 10`, extra cameras looking down at floors; before = `AIVERSE_REFLECTION_PROBES=0`:
  `docs/evidence/museum-probes-20261129/hall1-floor-down-before-after-gl.png` (polished concrete:
  spheres and plinth reflected, chrome/gold show the hall), `hall4-mirror-floor-down-before-after-gl.png`
  (mirror floor: sky-grey -> dark hall with the ceiling LED lines), `hall3-rough-floor-before-after-gl.png`
  (rough white floor: no visible change, no brightness jump). Rows: 8 probes baked, 2-3 active,
  bake 16.7-18.1 s on llvmpipe (software; not a performance number).
- Compiled without new warnings: Renderer3D.cpp, Renderer3DModels.cpp, Renderer3DProbes.cpp,
  Bench.h (renderbench), apps/client/GameClient.cpp (object only; aiverse_client not linked).

## Not run
- **MSL is not compiled here** (no Metal toolchain): model probe functions/args, the probe U1 struct
  and the prefilter MSL compile only at run time on the Mac. Errors show as `model shader (...)` or
  `reflection probe prefilter shader:` (also in `reflectionProbeError` rows of renderbench output).
- Mac quick gate, Metal captures and timing, Windows GL 3.3 / D3D (D3D has no probe path: the
  model HLSL is not touched), WebGL, mobile, `aiverse_client` link/run, Studio/MCP (none exist),
  the full CTest suite.

## Check on the Mac (coordinator, BUILD_VOLUME)
1. `git pull`, double-click `demos/museum/run.command` (stills): the generator is newer than
   scene.json, so the scene is regenerated with `reflectionProbes`.
2. Log: no `model shader` / `reflection probe prefilter shader` errors; capture JSON rows
   `reflectionProbesBaked: 8`, `reflectionProbeError` absent, `reflectionProbeBakeMs` (expect well
   under a second on Apple GPUs; if large, set `"reflectionProbeBake": {"perFrame": 1}`).
3. Stills vs `docs/evidence/museum-20261129/`: Hall1/Hall4/Hall5 floors near the camera reflect the
   hall (walls, LED lines, exhibits) instead of the grey sky; no seam/brightness step where SSR hits
   meet the probe; chrome/gold spheres reflect the room. Walk mode: look straight down at the hall 4
   mirror floor and the hall 1 concrete — ceiling LED lines visible, no flicker; walk through a door:
   no hard line on the threshold (0.5 m blend). Press 1-4 (time of day): probes rebake once the blend
   ends (atrium floor follows the new light; halls barely change, they are lamp-lit).
4. Before/after on the Mac: `AIVERSE_REFLECTION_PROBES=0` in the environment switches them off.

## Known limits
- 128x64 per band (task budget): thin bright lines reflected far from the capture point widen into
  steps; box projection is exact only for box-shaped rooms (atrium is a cylinder in a box).
- One bounce; the probe has no sky pass (clear colour), no particles/terrain/custom renderers, no
  light halos; dynamic camera-space light maps only where the main camera's map covers.
- Probe selection is per pixel (box test in the shader) among <= 8 probes chosen per frame by
  distance/visibility (not per object: a floor model spanning two rooms blends correctly).
- At most 15 probes per scene; no per-probe rebake API (rebake all).

## Next step
Mac verification above; then MCP/Studio authoring (probe gizmo + "rebake"), optional HDR sky in the
probe faces (PRISMA physical sky as a background pass), per-probe dirty flags for light switches.
