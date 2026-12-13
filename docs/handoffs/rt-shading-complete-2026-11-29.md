# rt/shading-complete — glass and alpha test in RT reflections, the rest of hit lighting, quality tiers

Branch `rt/shading-complete` from `origin/main` 231397a96 (RT reflections squash 8aeca502f inside). Fresh
`origin/main` merged before handing over (7003dfa3c = rt/dynamic-geometry squash). **Not merged into main** (the
coordinator merges after the owner's confirmation). Feature manifest `docs/features/rt-shading-complete.json`,
roadmap `render/rt-shading-complete` (in progress), `docs/capability-status.json` G1.

| Commit | What |
|---|---|
| `66c3993c2` | stages 1-3 code + tests (one commit: the kernel, `RtReflections.*` and `Prisma.cpp` carry all three stages) |
| `094b15572` | docs (`docs/prisma.md`, PRISMA skill), roadmap, feature policy, manifest, G1, museum RT mode, captures |
| `966adccb9` | merge `origin/main` 7003dfa3c (rt/dynamic-geometry): conflicts below; + test F (tree leaf with a hole) |
| `d555d6945` | handoff, manifest (tested SHA) |
| `9904040f8` | evidence of `d555d6945` |
| `8fda33be1` | merge `origin/main` 81a0cefe9 (Studio + MSVC string-limit guard; no conflicts) |
| `3fbac5acf` | GLSL kernel raw string split under the MSVC 16380-byte limit (`tools/msvc/check_string_limits.py` 0) |
| this commit | final evidence of `3fbac5acf`: `docs/evidence/rt-shading-complete-final-linux-vulkan-20261129.*`, exit 0 |

## Stage 1 — glass and transparent objects in reflections (plan stage 7)

- TLAS: transparent instances (`kDrawTransparent`, blended materials, tint alpha < 1: mask bit1) get
  `kAccelInstanceForceNoOpaque` (`RtScene::build`, one line next to rt/dynamic-geometry's masks). Rays with mask 5
  (reflections without glass, bounces, shadow rays, AO) never see them, so nothing changes without `glass`.
- Kernel (`RtReflectionShaders.h` `rtrTraceGlass`, MSL mirror in `RtReflectionShadersMetal.h`): mask 7, candidate
  loop — Vulkan `rayQueryProceedEXT` + `rayQueryConfirmIntersectionEXT`, Metal `intersection_query::next` +
  `commit_triangle_intersection`. Every candidate passes `rtAlphaTest` (alpha cutoff x base texture alpha) first;
  opaque / alpha-tested instances commit; glass candidates are kept, the nearest `glassLayers` (1..4) sorted by
  distance (insertion, the farthest drops out), and those behind the final opaque hit are dropped.
- Composite (`rtrGlassComposite`): front to back, per layer surface from the hit material,
  `radiance += T (alpha · body + envSpec)`, `T *= (1 - alpha)(1 - Ws) mix(1, base, alpha · glassTint)`;
  body = direct + diffuse ambient + rim + emissive (`rtrShadeHitParts`), envSpec = the layer's own reflection
  (environment / box probe) weighted by its split-sum Fresnel `Ws` (F0 0.04). Then the opaque hit (single or
  multi-bounce path as before) or, when the ray leaves the TLAS behind glass, `rtrMissRadiance` (environment / probe,
  mirror lobe). Fog: the opaque part over (t_opaque - t_glass), the whole over t_glass. Energy: T never grows.
- Foliage alpha test (bit2): already in every trace; now also in the glass loop. Test F uses the
  rt/dynamic-geometry publication shape (one model: opaque trunk primitive + alpha-tested leaf primitive).
- Parameters (`PrismaData.cpp` catalog): `glass` (false), `glassLayers` (4), `glassTint` (1).

## Stage 2 — hit lighting, the rest

- **MSL lamp shadows:** `AIVERSE_MSL_LIGHTS` (`LightShaders.h`) now has the same hook as GLSL:
  `AIVERSE_LIGHT_SHADOW(p, l, d)` + `AIVERSE_LIGHT_SHADOW_PARAMS` (extra `dynLight` parameters; raster: none and
  1.0). The Metal kernel defines them with the traversal arguments (`RTR_TRACE`) and `RtrU`, so point / spot lights
  get `intersection_query` shadow rays with `shadowRays` (`rtrLightShadow`, same as Vulkan). **Not compiled.**
- **LumaWeave at hits:** `LumaWeavePostProcess::publishSources` keeps the published `LumaGpuInputPacket`;
  `acceptRayTracing` adds it to `RtFrameResources::luma` while LumaWeave is on and has sources. The kernel reads
  lights / cells / candidates from words after the GI + probe block (Vulkan: binding 15 `rtLumaData[]`; Metal:
  buffer(5)), finds the hit's cluster (bounded grid: nothing outside; overflow flag: all lights) and adds every
  candidate's `lumaPbrReflected` — LumaWeave's own shader text (`AIVERSE_GLSL_LUMA_VK_LIGHTS` /
  `..._DIRECT_BODY`, `AIVERSE_MSL_LUMAWEAVE_COMMON` / `..._SCREEN_PBR`, cut between anchors; a moved anchor compiles
  the kernel without `RT_LUMA` and the report shows 0 lights). Shadow-casting LumaWeave lights use the TLAS shadow
  ray with `shadowRays`. Parameter `lumaLights` (true). Checked on Linux with a real LumaWeave packet
  (registry + clusters) handed to PRISMA as LumaWeavePostProcess does; LumaWeave's own screen pass was not run.
- **AO at hits:** `hitAo` (false), `hitAoRays` 1..2, `hitAoRadius` (0 = the `ambientOcclusion` radius, else 1),
  `hitAoStrength` (0.5): cosine rays around the hit normal through the TLAS, occlusion `1 - t / radius`, the hit
  radiance is scaled like PRISMA SSAO scales the raster pixel (`colour * ao`). Strength 0.5 calibrated on the test
  room (SSAO intensity 1) and checked on museum hall 4.
- **Fog / exposure:** the kernel fogs the reflected segment with the model fog, the composite scales the replaced
  term by the view transmittance: with W = 1 the result is `L T_total + fog (1 - T_total)` over the whole path, as
  the model shader would fog the mirrored point. The composite works on scene-linear radiance before exposure /
  tone mapping (`rtsToneScene` is identity in HDR; exposure is a PRISMA pass after it). Not at hits: PRISMA local
  fog volumes.

## Stage 3 — quality tiers (plan stage 8)

- `gfx::rayTracingTierFor(name, rayTracing, bindless)` (`GpuTier.h`): Off (no RT / bindless, weak mobile list),
  Hybrid (other mobile GPUs: Adreno, Mali, PowerVR, Xclipse, Immortalis, Apple A), Full (rest). Off: PRISMA does
  not request RT (`wantsRayTracedReflections` false), frame as without the effect.
- `RtQualityGovernor` (`QualityGovernor.h/.cpp`, pure logic): ladder 0 authored / 1 bounces 1 / 2 denoise <= 2 +
  1 spp / 3 scale x0.75 / 4 maxRoughness <= 0.35 + no shadow rays / 5 full -> hybrid / 6 scale 0.25 / 7 off (SSR);
  EMA 0.15; down after 20 samples over budget, up after 120 samples under 65 % (x2 per retried step up, max x64),
  >= 20 samples between changes; no-op steps skipped; `lock()`.
- Timing source: the view's completed GPU timings `Prisma::acceptViewGpuTiming` (the editor feeds them through
  `GpuTimingRouter`). `GpuTimingRouter` only times whole frames / views, not a compute pass: the governor uses the
  view time against `gpuBudgetMs` (16.7). No samples (renderbench, lavapipe) = authored settings, unchanged frame.
- PRISMA: `adaptive` (true), `gpuBudgetMs`, `quality` preset (`"low|medium|high|ultra"` in JSON, number 0..4 in the
  catalog; keys next to it win; exported as the string). Per-view governor (`Prisma::rtGovernors_`, retired with the
  view). Report: `PrismaStats::rtTier / rtTierCeiling / rtQualityPreset / rtGovernorLevel / rtGovernorChanges /
  rtGovernorGpuMs / rtApplied*`, renderbench `rtReflections.{tier, tierCeiling, quality, governorLevel, ...}`.

## Merge with origin/main (rt/dynamic-geometry, 7003dfa3c)

Conflicts, both sides kept: `CMakeLists.txt` (their two tests + mine, one LABELS line with all), `feature-policy.json`
(both features), `capability-status.json` G1 (their scope/gameReady text + my additions, code list union),
`devlog/systems.json` (two roadmap items), PRISMA skill (their TLAS paragraph, then mine). `RtScene.cpp` and
`RtReflections.cpp` auto-merged: my `ForceNoOpaque` line sits after their masks; their leaves keep bit2 with a
non-opaque BLAS, which the glass loop alpha-tests before committing (test F).

## Real runs (Linux, clang 18 Release, Mesa 25.2.8 lavapipe, Vulkan 1.4.318 software ray query)

Evidence `docs/evidence/rt-shading-complete-linux-vulkan-20261129.json` (+ `.log.txt`), **tested SHA `d555d6945`**
(after the main merge), exit 0: everything below plus rt/dynamic-geometry's `rt_dynamic_geometry_vulkan` 105/105 and
`rt_terrain_vulkan` 21/21, rt_scene_contract 144/144, rt_shading_complete_vulkan 57/57, `ctest '_vulkan$'` 28/28,
flags-off md5 identical, museum hall 4 (numbers below). Before the merge the same set ran on `66c3993c2`. New tests:
- `rt_shading_complete_vulkan`: A glass cube in the mirror — reflected red share 0.743 with glass vs 0.115 without,
  raster cube 0.681; the wall shows through (G 0.093 vs 0.412 without glass); a reflected wall without glass in
  front is identical with and without `glass`. B cutout hole shows the wall (0.061 0.411 0.068), solid half yellow.
  C AO: reflected / raster wall near the floor with SSAO: 0.953 with `hitAo`, 1.304 without. D LumaWeave: reflected
  wall 0.0487 vs 0.0003 with `lumaLights` false. E tiers: ceiling / tier `full`, level 0, preset `ultra`; 45 ms
  views vs 16.7 ms: level 3 after 64 frames; 200 frames: level 7, effect off, SSR in place. F tree leaf hole.
- `rt_quality_governor` (CPU): ceilings, ladder, no-sample = authored, sustained load 7 steps (min gap 20), back
  to authored, hysteresis band, oscillating load 14 changes / 20000 samples with growing retry gaps, lock, presets
  (parse, override, round trip, bad name issue, defaults).
- Regression on `66c3993c2`: rt_scene_contract 104/104, rt_shader_compile, rt_vulkan_accel 73/73,
  rt_renderer_vulkan 25/25, rt_material_tables, vulkan_texture_table, rt_gbuffer_shader_compile, rt_gbuffer_vulkan,
  vulkan_backend, prisma_new_effects, rt_reflections_params 61/61 (kernel 47856 SPIR-V words), rt_reflections_vulkan,
  rt_reflection_chain_vulkan, rt_denoise_vulkan 92/92, rt_hit_lighting_vulkan 23/23, ssr_shader_compile,
  reflection_probes unit; `ctest '_vulkan$'` 26/26 (incl. prisma_ssr_gbuffer_vulkan, lighting_luma_vulkan);
  `AIVERSE_VK_RAYTRACING=0` SKIP 77 / backend pass; `AIVERSE_VK_NO_BINDLESS=1` SKIP 77 / accel pass; probes GPU
  GL + Vulkan ok; renderbench off/ssr/hybrid/full + `--profile full` traced.
- **New flags off = main frames byte for byte**: RT capture scene off / ssr / hybrid / full and bounces 2 +
  denoise + shadowRays (hybrid, full): md5 identical to the main binary (integration tree 6aba64b03, same RT code
  as main 8aeca502f).
- Museum hall 4 floor with SSAO on (`museum_showcase.py --no-strata`, 640x360, `--profile full`, hybrid,
  bounces 2, denoise, shadowRays), junction row from the RT frame without AO (row 103), wall band vs its mirror:
  RT 1.142 -> RT + `hitAo` 1.093 on `d555d6945` (mean over rows 99..105: 1.092 -> 1.041); on `66c3993c2` 1.047 /
  0.993 (AO rays are noisy: 2 rays per hit, denoised). SSR + probes alone 1.211 / 1.162. The
  old per-frame-darkest-row metric gives 1.238 with AO because the reflected contact shadow becomes the darkest row.
  Captures `docs/evidence/rt-shading-complete-20261129/museum-hall4-ssao-*.png` (left raster, RT, RT + hitAo).
- Captures: `grid-full-noglass-full-glass.png` (built-in scene with `--glass`: the blue glass cube appears in the
  floor in the right half), `grid-q-low-q-medium-q-high-q-ultra.png` (presets; ultra = full, 640x360, bounces 3,
  path 1.12, glass + AO), reports `rt-reflections-full-glass.json`, `rt-reflections-q-ultra.json`.

## How to check on the Mac M3

1. `git fetch && git checkout rt/shading-complete`, BUILD_VOLUME mounted.
2. `tools/renderbench/rt_reflections.command "" glass` and `"" quality`; then `RT_QUALITY=high RT_PROFILE=full
   RT_CAMERA=3 tools/renderbench/rt_reflections.command <museum scene.json> hybrid` (Hall4-Glass).
   Expect `[gfx] Metal ray tracing: Apple M3 ...`, `traced: True`, `glass: True`, `tier: full (ceiling full)`.
3. MSL errors to send: `[postfx] rayTracedReflections inactive: kernel unavailable: <Metal error>` — new MSL:
   `rtrTraceGlass` (intersection_query candidate loop, `get_candidate_triangle_distance`,
   `is_candidate_triangle_front_facing`), `rtrHitAo`, `rtrLumaLights` (`as_type<float4>` on `uint4`), the
   `dynLight` shadow parameters (`AIVERSE_LIGHT_SHADOW_PARAMS` with `RTR_TRACE`), `RtrU` now 352 bytes; model
   shaders: `AIVERSE_MSL_LIGHTS` gained the `#ifndef AIVERSE_LIGHT_SHADOW` defaults (raster `dynLight` unchanged
   otherwise) — a `model pipeline: ...` error there is this change.
4. Museum: `AIVERSE_MUSEUM_RT=1 python3 tools/renderbench/museum_showcase.py <scene dir>` now writes `glass` and
   `hitAo` into the RT block. Studio: Post effects window shows the new parameters (catalog-driven).
5. `ctest -R "rt_|ssr_shader_compile|reflection_probes|prisma_new_effects"` in that tree; merged-tree quick gate.

## Limits

- MSL not compiled (Linux): glass loop, AO, LumaWeave at hits, lamp shadow hook, `RtrU` 352 bytes.
- Glass only on the first ray segment; glass pixels are not reflectors (opaque G-buffer); no refraction offset
  (straight transmission); glass `body` scaled by alpha includes the sun lobe.
- LumaWeave at hits: exact estimator (every candidate of the cell); a cell with many lights costs that many
  evaluations per hit. Its raster screen pass was not run in the test.
- AO strength 0.5 is a calibration against PRISMA SSAO intensity 1 in two scenes; 1-2 rays are noisy without
  the denoiser.
- Governor reads view GPU time (not the RT pass alone; GpuTimingRouter has no per-compute timing); hosts without
  `acceptViewGpuTiming` stay at the authored level. Mobile tier lists are name-based.
- `quality` is a number 0..4 in Studio / MCP (catalog), a string in JSON.
- Not run: Metal, Windows/Android, GPU timings, Studio/MCP, `aiverse_tests`, merged-tree Mac quick gate.
