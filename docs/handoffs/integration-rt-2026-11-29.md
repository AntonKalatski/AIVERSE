# integration/rt-20261129 — museum SSR + reflection probes + hardware RT reflections in one branch

**In main: `8aeca502f`** (squash of `bc1571907`, pushed 2026-11-29 without force; main merged back as
`5b4862e25`). Owner-approved integration branch. Base: fresh `origin/feature/material-showcase-20261129` 5cfe310d3.  Source branches unchanged, nothing force-pushed.

> **WARNING FOR ALL AGENTS (main):** this branch is integrated into main **without the Mac quick gate**. The owner
> decided this ("чини и сливай всё в мейн", merge without the Mac check). Nothing Metal was compiled:
> - the MSL RT reflection kernel with hit lighting;
> - the MSL denoiser / temporal programs;
> - the box-probe MSL permutations;
> - the 4-output specular G-buffer rewrite.
> The first Mac run (steps under "How to run on the Mac M3" plus the merged-tree quick gate) is required before the
> 3.2.0 release. Treat any Metal pipeline error in these paths as a regression of this merge.

## Merge order

| Step | Source | Result |
|---|---|---|
| 1 | `origin/museum/ssr` 25f9c1d32 | already contained in the feature branch ("Already up to date") |
| 2 | `origin/museum/probes` 9b8838832 | merge commit (4 conflicts, below) |
| 3 | `origin/rt/reflections` 36d05436c (contains rt/accel 9f354aae7 + rt/materials 3a6d88bd0) | merge commit (7 conflicts, below) |
| 4 | `origin/main` aaf62b0c3 | "Already up to date" (rt/reflections already contained it) |
| 5 | `0940fc754` | chain test, probe permutation compiles, optional museum RT mode, script options, evidence |
| 6 | `3542eb0f8` | handoff + test evidence `docs/evidence/integration-rt-linux-vulkan-20261129.*` (tested SHA `0940fc754`) |
| 7 | `origin/rt/denoise` 75c0fc24b -> `a41b9c7d4` | merge commit (2 conflicts, below); rt/denoise already contained rt/reflections |
| 8 | `ce8d03f0d` | museum hall 4 pair with bounces 2 + denoise; **tested SHA** of `docs/evidence/integration-rt-denoise-linux-vulkan-20261129.*` |
| 9 | this commit | handoff update |

Other museum/* branches (shadows, mirror, geometry, walkui, trees, lod, range, streaming, vivid) were not merged
by me. Some of their work is already in the feature branch, since it is the base.

## Conflicts and how they were resolved

museum/probes:
- `apps/renderbench/Bench.h`: kept the probes block ("reflectionProbes", AIVERSE_REFLECTION_PROBES=0, bake budget,
  static only) and the feature branch's `lights.setQuality(... luma.composeWithStaticGrid ...)` line.
- `docs/agents/lighting.md`, `docs/prisma.md`: both sections kept. `docs/devlog/systems.json`: both roadmap
  entries kept as separate items, and the probe entry got `"id": "reflection-probes"`.

rt/reflections:
- `engine/render/ModelShaders.h`: the inline environment-band functions of the feature branch are byte-identical to
  `AIVERSE_GLSL/MSL_ENVIRONMENT_BAND`, checked by comparing strings during the merge. Result: `#include
  "ModelEnvironmentShaders.h"` + `#include "ReflectionProbeShaders.h"`, then the macro + `AIVERSE_*_REFLECTION_PROBES`.
- `engine/render/Prisma.cpp` (SSR uniforms): `fillSsr` is used by both the SSR composite and the RT hybrid SSR hit
  pass. It is identical to museum/ssr's values, with static jitter `p2.w = 0` and p3 added for the G-buffer variant.
- `engine/render/Prisma.h`: `screenReflectionRay` (museum/ssr) + the G-buffer / RT hooks.
- `engine/render/Renderer3D.cpp`: the trace uniforms keep museum/ssr's recipe (`ssrFrameDistance_/Thickness_/Steps_`)
  and use `modelReflections()` (forward model SSR paused while RT runs). In `render()`, the probe bake and probe selection
  come first, then the RT scene and its publication.
- `engine/render/Renderer3D.h`: museum/ssr's `setScreenReflections` + the G-buffer / RT API.
- `CMakeLists.txt` (aiverse_tests sources): `Renderer3DMirror.cpp`, `Renderer3DProbes.cpp` + `RtMaterials.cpp`,
  `Renderer3DRayTracing.cpp`, `RtScene.cpp`, `RtReflections.cpp`.
- `apps/renderbench/Bench.h`: walk options + RT options; `configureRayTracing(d)` before `lights.setQuality`; the
  auto-merge had lost the closing brace of `publishMovingLights`, restored.

## The junctions (checked)

- **Hybrid SSR from the kSsr text.** museum/ssr rewrote `kSsr` (equal screen steps, bisection, confidence,
  `kSsrHelpers`), but kept every anchor: rt/materials' `vec3 N = normalize(cross(ddx, ddy));` and the reflectance line,
  and `kSsrHit`'s final `RETURN(vec4(mix(color.rgb, reflected, clamp(reflectance * fade, 0.0, 1.0)), color.a));`
  and every `RETURN(color);`. The derived hit image now carries museum/ssr's hit confidence (`hitConf` in `fade`).
  `kSsrHit` takes its helpers from the kSsr table entry, so `kSsrHelpers` comes with it. Hybrid really runs in hybrid
  mode: `rt_reflections_vulkan` shows `rt 1 hybrid 1`, the museum hall 4 report shows `hybrid: True`, and no
  "hybrid unavailable" reason appears. `rt_gbuffer_shader_compile` now compiles the SSR / SSR-G-buffer / SSR-hit
  programs with `kSsrHelpers`.
- **E capture before `col = … + ambSpec * ao;`.** In the merged `ModelShaders.h` (GLSL line 503, MSL line 1230)
  this line follows museum/probes' `env = mix(env, probeSpec, probeTotal)` and
  `ambSpec *= probeTotal > 0 ? mix(giOcc, 1, probeTotal) : giOcc`. So E includes the probe, and W includes the
  probe-aware occlusion: `luma(ambSpec)/luma(env*W)` = `mix(giOcc, 1, probeTotal)`. The forward `ssrTrace` of
  museum/ssr stays behind `u_trace2.w > 1.5`, which is 1 while RT runs.
- **MRT 2/3, texture slots, U1.** The specular G-buffer adds only fragment outputs (locations / `[[color(2)]]`,
  `[[color(3)]]`), no textures and no uniforms. The probe permutation (key bit 21) gets the atlas through
  `modelUsedTextureSlots`, and its constants sit in the tail of U1, so nothing overlaps. Shader key `gbuffer = 0/1/2`
  is independent of bit 21. Compiled: probe permutations, with and without the HDR environment, × surface MRT and
  surface + specular MRT × GLSL ES 3.00 / 3.30 / SPIR-V (24 PASS lines). At run time the chain test draws the floor
  with probe + 4-attachment MRT on Vulkan. MSL: structure only.
- **Chain RT → SSR → box probe → global environment.** RT hit → RT. In hybrid, a confident SSR hit is taken
  before tracing, and an SSR hit is also used where every ray missed. A pixel with no hit at all keeps E, which is the
  box probe where the probe covers the pixel and the global environment elsewhere. New test `rt_reflection_chain_vulkan`
  (static-only probe, dynamic panel only in the TLAS, RT ray distance 5 m):
  - RT + probe: left red (RT hit), right green (RT miss → probe).
  - probe only: green / green.
  - RT only: red / blue (environment).
  - neither: blue / blue.

## Real runs (Linux, clang 18 Release, Mesa 25.2.8 lavapipe/llvmpipe, Vulkan 1.4.318 software ray query)

`docs/evidence/integration-rt-linux-vulkan-20261129.json` (exit 0, tested SHA `0940fc754`) + `.log.txt`:
- rt_scene_contract 104/104, rt_shader_compile PASS, rt_vulkan_accel 73/73, rt_renderer_vulkan 25/25,
  rt_material_tables PASS, vulkan_texture_table PASS, rt_gbuffer_shader_compile PASS, rt_gbuffer_vulkan PASS,
  vulkan_backend (aiverse_vulkan_tests) 0 errors, prisma_new_effects PASS, rt_reflections_params 32/32,
  rt_reflections_vulkan 77/77, rt_reflection_chain_vulkan 27/27, ssr_shader_compile PASS, reflection_probes_unit ok.
- `ctest -R '_vulkan$' -E strata`: 23/23. This covers every PRISMA / GI case of aiverse_hdr_vulkan, including
  prisma_ssr_gbuffer_vulkan.
- With `AIVERSE_VK_RAYTRACING=0`, the RT tests SKIP 77, and the backend, texture table and G-buffer tests pass.
  With `AIVERSE_VK_NO_BINDLESS=1`, the reflections test SKIPs 77, and accel, renderer and G-buffer pass.
- `aiverse_reflection_probes_gpu` (xvfb): GL (GLES 3.2 llvmpipe) ok and Vulkan ok. The floor shows the red probe
  (0.839 0.043 0.059), and the blue hemisphere without probes.
- RT capture scene (renderbench off / ssr / hybrid / full) and `--profile full`: traced.
- Energy (rt_reflections_vulkan C): ratio 1.068 (limit 1.10; it was 1.018 on rt/reflections). The rasterized metal
  sphere is darker after the museum shader changes (0.1712 vs 0.1862). The RT reflection is unchanged (0.1829).
- Museum hall 4 floor (generated by `museum_showcase.py --no-strata`, camera looking down at the floor,
  `--profile full`, 640x360, without MetaHumans / trees). SSR + 9 probes vs SSR + 9 probes + RT hybrid: traced,
  hybrid, 367 TLAS instances, 320x180. Captures `docs/evidence/integration-rt-20261129/museum-hall4-floor-*.png|json`
  (`museum-hall4-floor-pair.png`: left SSR + probes, right + RT).
  **What it shows:** RT adds sharp, correct off-screen reflections (sphere, gold object, LED strips). But the RT
  frame is much darker on the floor and brighter on the walls than SSR + probes. Ray hits are lit only by the
  sun and the sky/ground hemisphere: no point lights, no Luma, no dynamic GI, no probe diffuse. In a closed, point-lit
  hall the floor then reflects a dark ceiling, and the walls get outdoor hemisphere ambient. This is the main open
  item for a museum RT mode (see Limits).

## How to run on the Mac M3

1. `git fetch && git checkout integration/rt-20261129`, BUILD_VOLUME mounted.
2. Museum with RT (off by default): `AIVERSE_MUSEUM_RT=1 python3 tools/renderbench/museum_showcase.py <scene dir>`.
   Use the `<scene dir>` that `demos/museum/run.command` uses (it prints it); `--rt` as the second argument works too.
   Then `demos/museum/run.command stills` or `walk`. run.command regenerates the scene only when the generator is
   newer than `scene.json`, so run the generator yourself with the variable. To return to the plain museum, run the
   generator again without the variable.
   Without regeneration, on any museum scene:
   `RT_PROFILE=full RT_CAMERA=3 tools/renderbench/rt_reflections.command <scene dir>/scene.json`.
   This gives off / ssr / hybrid / full for camera 3 (Hall4-Glass) in `$BUILD_VOLUME/AIVERSE-builds/rt-reflections/captures`.
3. Built-in RT scene: `tools/renderbench/rt_reflections.command`. Live window:
   `RT_PREVIEW=30 RT_PROFILE=full tools/renderbench/rt_reflections.command <scene.json> hybrid`.
4. In the log, expect `[gfx] Metal ray tracing: Apple M3 ... (hardware, Apple9+)` and `rtReflections.traced: true`
   in the report. Send any `[postfx] rayTracedReflections inactive: ...`, `model pipeline: ...` or
   `[postfx] prisma ...` lines. Probes: `reflectionProbes` count and `[probes] ...` errors.
5. Bounces / denoiser: `RT_BOUNCES=2 RT_DENOISE=1 RT_PROFILE=full RT_CAMERA=3 tools/renderbench/rt_reflections.command <scene.json> hybrid`;
   sweeps `tools/renderbench/rt_reflections.command "" denoise|bounces` (rt/denoise handoff). In the museum effect
   add `"bounces": 2, "denoise": true` to the `rayTracedReflections` object.
6. ctest in that tree: `ctest -R "rt_|ssr_shader_compile|reflection_probes|prisma_new_effects"`. Then the merged-tree
   quick gate before main.

## rt/denoise merged (75c0fc24b)

Conflicts:
- `CMakeLists.txt`: both test targets are kept, `rt_denoise_vulkan` and `rt_reflection_chain_vulkan`, with one
  shared LABELS line. `RtDenoise.cpp` is in the aiverse_tests sources next to `Renderer3DMirror/Probes.cpp`.
- `tools/renderbench/rt_reflections.command`: rt/denoise's run list (sweeps `denoise` / `bounces`, `RT_BOUNCES`,
  `RT_DENOISE`, `RT_WARMUP`, `RT_SCENE_ARGS`) plus this branch's `RT_PROFILE` / `RT_CAMERA`.

The contact points auto-merged without conflicts. rt/denoise built on rt/reflections, and museum/ssr and
museum/probes do not touch them:
- the `kRtTemporal` call in `Prisma.cpp`, which is now the denoiser;
- `RtReflectionComposite.h`;
- `RtView` (`Prisma.h`).

The museum/ssr kSsr anchors and the probe-aware E capture are unchanged. All tests below pass on the merged tree.

`bounces=1 + denoise=false` reproduces the earlier frame:
- RT capture scene, hybrid and full: md5 identical to the captures of the pre-merge integration binary (`0940fc754`).
  Checked inside the evidence script.
- Museum hall 4 hybrid: 199 of 230400 pixels differ, by at most 8/255. That is run-to-run noise of the museum scene
  on lavapipe: two runs of the same binary differ in 267 pixels, max 8. The SSR + probes frame is byte-identical
  run to run.

Evidence `docs/evidence/integration-rt-denoise-linux-vulkan-20261129.*` (exit 0, SHA `ce8d03f0d`): everything
from the earlier set, plus:
- `rt_denoise_vulkan` 92/92;
- `rt_reflections_params` 61/61;
- `ctest '_vulkan$'` 24/24;
- the chain test 27/27, unchanged;
- probes GPU on GL and Vulkan ok;
- the md5 check above;
- museum hall 4: SSR + probes vs + RT hybrid, `bounces` 2 + `denoise` (mean path 1.296, 3 iterations).

Captures: `docs/evidence/integration-rt-20261129/museum-hall4-floor-pair-bounces2-denoise.png` (left SSR + probes,
right + RT). The second bounce adds reflections inside reflections (the glass case and sphere in the mirror wall),
and the denoiser smooths the glossy sphere. The hit-lighting limit for closed, point-lit halls is unchanged
(dark floor, bright walls).

## Hit lighting (6d72d86a1)

Reflection hits are now shaded with the raster light data, through the same shader functions (no copies):
- `LightShaders.h` `dynLight`: static light grid with baked cube shadows, or 8 per-pixel lights plus the ground
  light map. Same block and texture as the lit draws (`Lights::rayTracingSnapshot`, refreshed at the end of
  `render()` by `Renderer3D::refreshRayTracedReflectionLights`). Ambient visibility scales sky / ground /
  environment as in the model shader.
- Per-pixel point/spot lights take an optional TLAS shadow ray (`shadowRays`) through the new
  `AIVERSE_LIGHT_SHADOW(p, l, d)` hook (1.0 in raster). The sun shadow ray uses the same switch.
- `dynamicGiAt` (`GiDynamicShaders.h`) and box-probe specular `reflectionProbeSpecular` (`ReflectionProbeShaders.h`,
  `env = mix(env, probe, coverage)`) at the hit.
- Fog: along the reflected ray in the kernel, along the view ray in the composite (transmittance).
- Raster models drop the light-map glossy "reflection" in RT frames, so it is not counted twice.
- Bindings: Vulkan lights storage binding 14 + sampler 10, GI + probe constants binding 15 (136 floats),
  GI atlas sampler 11, probe atlas sampler 4. Metal: buffers 2/3/4, textures 6/7/8.
- Not at hits: LumaWeave clusters, per-object baked probe SH (vertex `PROBES`), box-probe diffuse (box probes
  have no diffuse band by design, band 4 is global), SSAO. On Metal, point lights have no shadow rays.

Energy:
- New test `rt_hit_lighting_vulkan` (closed room, one point lamp, no sun, mirror floor). Reflected wall vs raster
  wall: 0.948 with the static grid, 0.996 with per-pixel lights. 23/23.
- Museum hall 4 (the floor is the metallic `Mirror` material), wall band above the floor/wall junction vs its mirror
  image, SSAO off in both: RT 1.063, SSR + probes 1.156 (`/tmp/int-energy.sh`, in the evidence log). SSAO darkens
  the raster wall and not the hit; that is the remaining gap with SSAO on (1.18).
- `shadowRays` is required indoors. Without it the sun lights every hit and the reflected walls come out at 8.8x the
  raster walls. museum_showcase.py RT mode now sets `"shadowRays": true`. The default stays off; bounces 1 with
  denoise false is still md5-identical on the RT capture scene.

Evidence `docs/evidence/integration-rt-hit-lighting-linux-vulkan-20261129.*` (exit 0, tree = `6d72d86a1`): the
full set above plus `rt_hit_lighting_vulkan` and the energy check. `ctest '_vulkan$'` 25/25.
Captures: `docs/evidence/integration-rt-20261129/museum-hall4-floor-pair-hitlighting.png` (left SSR + probes,
right + RT hybrid, bounces 2, denoise, shadowRays). The floor now reflects lit walls and ceiling.

## Integration into main (8aeca502f)

- `origin/main` (`aaf62b0c3`) was already contained in the branch, so there were no conflicts and the tests above
  apply to the main tree. The tree of `8aeca502f` is identical to `bc1571907`.
- Squash, per the AGENTS.md rule "one final commit per branch, never a regular merge commit". The coordinator had
  asked for a regular merge commit; AGENTS.md takes precedence. The stage history stays on this branch.
- `tools/agents/check_feature.py --ready` is not green for rt-*/reflection-probes. Reasons: platforms/macOS `fail`,
  publishing `not_run`, and the tested trees differ from HEAD. The owner accepted this ("лить без проверки на Mac").
- Next (Mac, before 3.2.0): steps 1-6 under "How to run on the Mac M3", then the merged-tree quick gate on main.
  Then record macOS evidence in docs/features/rt-*.json and reflection-probes.json.

## Limits

- **Hit lighting:** see above (no Luma clusters, per-object probe SH or SSAO at hits; `shadowRays` needed indoors).
- Transparent glass is not traced (mask 5); SSR / raster only.
- Skinned VIVID figures, terrain and trees are not in the TLAS; hybrid keeps SSR hits for them.
- Metal: nothing compiled (RT kernel MSL, the 4-output MRT rewrite with the probe permutation, PRISMA programs).
  Probes on Metal were also checked only by museum/probes' own runs.
- Not run here: `aiverse_tests`, Studio/MCP, Windows/Android, GPU timings, merged-tree Mac quick gate.
  The museum capture here has no MetaHumans, trees or STRATA; run.command supplies them on the Mac.
