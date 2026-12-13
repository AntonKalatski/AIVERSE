# rt/dynamic-geometry — characters, morphs, terrain, trees, grass and custom renderers in the RT scene

Branch `rt/dynamic-geometry` from `origin/main` 231397a96; `origin/main` 9198f2c5f merged in and the full set rerun on the merged tree. **Not merged
into main** (coordinator: the merge waits for the owner's confirmation; one squash commit per AGENTS.md).

| Commit | What |
|---|---|
| `088199fa9` | Code + tests: RtDeform pose buffers, deforming BLAS refit in RtScene, budget, terrain chunks, foliage class, providers, RT table stride/material, Vulkan barrier |
| `dca6b00f5` | Mirror test of a skinned figure (PRISMA), roadmap, feature policy, G1 status, PRISMA docs / skill. **Tested SHA** of the evidence |
| `4c5d9730d` | MSL vector init fix in the deform kernel (MSL text only), evidence of `dca6b00f5`, manifest, handoff; after merging `origin/main` 9198f2c5f (`f36830ba6`, no conflicts). **Tested SHA** of the merged evidence |
| this commit | merged evidence `docs/evidence/rt-dynamic-geometry-merged-linux-vulkan-20261129.*` (exit 0, same results), manifest, handoff |

User documentation: `docs/rt-dynamic-geometry.md` (what is traced, budgets, how to hook up a custom renderer).

## What was done

### Stage 1 — skinning, morphs, baked animation, VIVID
- Before: every skinned / morphed / baked / vertex-override draw was skipped (`skippedDeformable`): the raster
  deforms only in the vertex shader (`SKINNED` / `BAKED` / `MORPH`), there was no posed buffer.
- `engine/render/RtDeform.{h,cpp}`: one Storage pose buffer per drawn object (60-byte `ModelVertex`,
  model-relative indices = the layout of `Model::vb`), written by a compute kernel (GLSL + MSL, one dispatch
  per primitive range) that reproduces the raster deformation: morph targets (sparse weights + `morphTex`
  texels), then linear blend skinning from the joint palette (`paletteMatrices`, model space) or from baked
  clips (`Model::baked.tex`, rows A/B + mix). Positions, normals, tangents deformed; UV / colour / joints /
  weights copied. Vulkan reads the source stream through its device address (vertex buffers cannot be bound
  as compute storage), Metal binds it at `[[buffer(2)]]`. Params (joint rows, palettes, morph weights) go to
  one Dynamic Storage buffer per frame.
- VIVID: `ModelDraw::vertexOverride` (face morphs, Metal) is the source stream; skinning still applies,
  morphs are not applied twice. Traced only where the raster accepts the stream (Metal, not static, not
  baked), so reflections never show what is not drawn.
- `RtScene`: `RtSourceItem::deforming` sources own their BLAS (keyed by object + shape, not by mesh), built
  with `kAccelAllowUpdate` (never compacted). The **pose updater** (`RtScene::setPoseUpdater`, Renderer3D:
  `updateRayTracingPose`) runs right before the BLAS build / refit RtScene encodes, so compute only runs for
  objects selected this frame, and the BLAS and the hit-shading vertices are always the same pose. A
  deferred refit does not recompute the pose either (no BLAS / vertex mismatch).
- Refit only when the pose changed (`poseRevision` = hash of joint rows / baked rows / morph weights; 0 for
  GPU streams = always). Budget: `maxBlasRefitsPerFrame` (32), longest overdue first then nearest; full rate
  within `refitFullRateDistance` (16 m), beyond every `ceil(d / 16 m)` frames (max 8); rebuild after
  `rebuildAfterRefits` (120) refits; a refit refused by the device becomes a rebuild. The TLAS is refit
  after BLAS refits even when no transform changed.
- The `RtInstanceRecord` geometry is the pose buffer (`deforming = true`), so `RtInstanceTable` vertex
  addresses point at the pose, never at the bind pose (checked in the test: pose buffer positions, normals
  after a 90° joint rotation, UV).
- Renderer3D: `setRayTracingRefitBudget(...)`, `rayTracingDeform()`. Zero cost with RT off (no RtDeform
  object, no jobs, no CPU palette work).
- Vulkan RHI: the BLAS build barrier now also waits for compute shader writes (refit already did).

### Stage 2 — terrain
- `TerrainRenderer` (RTS / heightfield terrain, `drawCustomOpaque`): while the RT scene is on, every
  resident chunk is an RT source at a coarse LOD (CDLOD level 2 when built, else the nearest built level),
  visible or not; the traced detail LOD is kept resident like a drawn one; streaming follows the chunks.
  Vertices are the chunk vertices themselves (36-byte `TV`, world space) with the Mesh layout.
- **Hit material simplification:** the chunk vertex colour (cell-kind colours of the classic tier) lit at the
  hit with the terrain roughness (`pbrRoughness` with PBR, else 0.9). Splat layers, cliff textures and
  normal maps are not sampled at hits. In the test the reflected ground is paler than the raster ground
  (raster Medium/High adds grain and splat; hit lighting uses the sky / ground hemisphere).
- RT tables: Mesh-layout sources may have any stride with the MeshVertex prefix (`RtDrawObject::vertexStride`),
  and a per-source lit material (`meshRoughness`, `meshMetallic`, identity = `RtSourceItem::material`).
- TerraWeave terrain patches, Caverns, Horizon and forests already draw through `drawModel` (rigid sources).

### Stage 3 — trees and grass
- Arbor / TerraWeave trees go through `drawModel`: trunk / branches opaque (bit0), `AlphaMode::Mask` leaves
  alpha-tested (bit2, non-opaque BLAS, material cutoff in the RT tables). Copies share one BLAS per
  primitive (separate TLAS instances); branch wind poses only change transforms (TLAS refit). Verified with a
  tree model in the test (3 copies, 2 cached BLAS, trunk hit at t = 15, leaves only as a bit2 candidate).
- Grass: `kDrawRtFoliage` draw flag = `RtSourceClass::Foliage`, set by `GrassPatchRenderer` and for
  grass-habit flora in `ArborForestAdapter`; traced only with `Renderer3D::setRayTracingFoliage(true)`.
- The kernel side (alpha test of bit2 candidates) is not touched here; this branch only publishes masks,
  non-opaque BLAS and materials with cutoff. `rt/shading-complete` did not exist on origin at my last fetch,
  so nothing was merged from it.

### Stage 4 — custom renderers
- `Renderer3D::addRayTracingProvider(id, fn)` / `removeRayTracingProvider(id)`: called once per scene, only
  while the RT scene is on, right before the TLAS build; the provider calls `addRayTracingSource`. The
  direct way (`addRayTracingSource` in the draw call, as TerrainRenderer) stays. Water and particles are not
  traced. Documented in `docs/rt-dynamic-geometry.md` with a code example.

### Stage 5 — budget and memory
- Pose buffers are charged to the device `GpuAllocationBudget` (refused = untraced), retired through the GPU
  fence when unused for longer than the BLAS eviction (+60 frames). BLAS / TLAS were already charged.
- Refits per frame and distance rate as above; stats in `RtSceneStats` (`deformingInstances`,
  `blasRefitsThisFrame`, `refitsDeferred`, `deformRebuildsThisFrame`, `blasRefits`, `deformRebuilds`,
  `poseUpdates`, `skippedPose`, `skippedFoliage`) and `RtDeformStats`.

## Tests really run (Linux x86_64, clang 18 Release, Mesa 25.2.8 lavapipe, Vulkan 1.4.318 software ray query)

Evidence `docs/evidence/rt-dynamic-geometry-linux-vulkan-20261129.json` (exit 0, SHA `dca6b00f5`) + `.log.txt`, rerun on the
tree merged with main: `docs/evidence/rt-dynamic-geometry-merged-linux-vulkan-20261129.json` (exit 0, SHA `4c5d9730d`, identical numbers):
- `rt_scene_contract` 144/144 (new `deformingContracts`: updatable flags, updater before build/refit, refit
  only on change, 2 refits per frame with 3 deferred then served, distance rate 9 refits = 8 near + 1 far,
  rebuild cadence, refused refit -> rebuild, updater refusal, no updater, foliage switch).
- `rt_dynamic_geometry_vulkan` 105/105:
  - skinning: t 15.000 -> 14.62 -> ... -> 13.100 (expected 15 - 0.95 dz) with **1 BLAS build** and 1 refit
    per changed frame (TLAS refit each time); unchanged pose = 0 refits; pose buffer v1 z = 2.00, normal
    (1, 0, 0) after a 90° joint rotation, UV copied;
  - morph: t 15 / 14.5 / 14 for weights 0 / 0.5 / 1, one BLAS build;
  - budget: 8 skinned objects, budget 3 -> max 3 refits per frame, 60 deferred over 12 frames, 2 rebuilds
    after 4 refits, all 8 objects show the moved pose; fullRateDistance 2 m -> 0 of 8 refits that frame;
  - RtDeform copy mode reproduces the stream; tree / grass as above; provider called once, 36-byte stride
    source hit at t = 18, not called while RT is off;
  - PRISMA mirror with a skinned figure behind the camera: red pixels RT off 0, bind pose 256, stretched
    pose 384 (`docs/evidence/rt-dynamic-geometry-20261129/skinned-mirror-triptych.png`: off / bind / stretched).
- `rt_terrain_vulkan` 21/21: 4 chunks (64 x 64 map) in the TLAS, ray down hits the hill top at height 10.000
  and the flat ground at 0.000; mirror centre RT off (50 73 195) = sky, RT on (128 153 164) = reflected
  terrain and the hill behind the camera; the RT-off frame is identical over two runs
  (`terrain-mirror-pair.png`: off / on).
- Regressions: rt_shader_compile, rt_vulkan_accel 73/73, rt_renderer_vulkan 25/25, rt_material_tables,
  vulkan_texture_table, rt_gbuffer_shader_compile, rt_gbuffer_vulkan, vulkan_backend, prisma_new_effects,
  rt_reflections_params 61/61, rt_reflections_vulkan 77/77, rt_reflection_chain_vulkan 27/27,
  rt_denoise_vulkan 92/92, rt_hit_lighting_vulkan 23/23, ssr_shader_compile, reflection_probes_unit;
  `ctest -R '_vulkan$' -E strata` 27/27; `AIVERSE_VK_RAYTRACING=0`: the RT tests SKIP 77;
  reflection probes GPU on GL and Vulkan ok.
- **Byte-identical frames:** renderbench RT capture scene off / ssr / hybrid / full, md5 identical to the
  main binaries (integration build = main 8aeca502f): `44b54b61…`, `d308a4b1…`, `1b3ec428…`, `c4e2061e…`.

Not run: `aiverse_tests`, Studio / MCP, the museum with MetaHumans / trees (assets on BUILD_VOLUME), Windows /
Android, GPU timings, the Mac quick gate.

## What to check on the Mac (M3)

1. Build the branch (BUILD_VOLUME tree), run `ctest -R "rt_|reflection_probes|prisma_new_effects"`. On Metal the
   new tests are Vulkan-only (they SKIP); the Metal check is a run:
2. `AIVERSE_MUSEUM_RT=1 python3 tools/renderbench/museum_showcase.py <scene dir>` then
   `demos/museum/run.command walk` (MetaHumans / VIVID and Arbor trees in the scene). Expected log: no
   `[rt] pose update failed: ...` lines; first use compiles the `RtDeform` MSL kernel (a failure is logged as
   `[rt] pose update failed: deform kernel: ...`). VIVID characters and their faces should appear in the
   floor / mirror reflections and follow the animation; trees with leaf cut-outs (once the alpha test of
   `rt/shading-complete` is in).
3. `AIVERSE_RT_DEBUG=instance` on the same scene: characters coloured as instances, moving with the pose.
4. Report `RtSceneStats` from the renderbench `rayTracing` block if counts look wrong.

## Limits

- Metal: the deform MSL kernel and the VIVID stream path (Metal-only raster) were not compiled or run.
- Baked-clip animation has no GPU test (no baked fixture in the test); its bounds are conservative
  (bind bounds doubled: matrices live only on the GPU).
- Morph bounds are widened by half the bind size (deltas are unknown on the CPU).
- Terrain hits: vertex colour only (no splat / cliff / normal maps); planets (`GamePlanetRender`), roads
  decals and sprites are not published (use the provider hook if needed).
- LOD: deforming objects are traced at LOD 0 (the base mesh), as rigid ones.
- Leaves: the reflection kernel in main already alpha-tests bit2 candidates (`rtrTrace` -> `rtAlphaTest`);
  further kernel work (shadow rays, AO, glass) is on `rt/shading-complete`, not here.

## Next step

- Owner confirmation, then the MAIN integrator squashes `rt/dynamic-geometry` into main (one commit). If
  `rt/shading-complete` lands first: it also touches `RtScene.cpp` (ForceNoOpaque for transparent instances,
  instance flags block), `RtReflections.cpp` and `CMakeLists.txt`; the overlap with this branch is small
  (different hunks), resolve in this branch before the squash and rerun `/tmp/geo-evidence.sh`-equivalent set.
- Mac run (above), then baked-clip GPU fixture and terrain splat sampling at hits if reflections of terrain
  need the raster look.
