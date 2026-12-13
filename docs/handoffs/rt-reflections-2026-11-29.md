# rt/reflections — integration of rt/accel + rt/materials, stage 4 (ray-traced reflection pass), stage 6 (composite)

Branch `rt/reflections` from `origin/main` aaf62b0c3 (main re-fetched before every stage: no new commits).
Not merged into main (MAIN agent). demos/museum and `tools/renderbench/museum_showcase.py` untouched.
Feature manifest `docs/features/rt-reflections.json`, roadmap `render/rt-reflections` (in progress).

| Commit | What |
|---|---|
| (fast-forward) | `origin/rt/accel` 9f354aae7 merged (main was its base) |
| `c9c66e28e` | merge `origin/rt/materials` 3a6d88bd0: conflicts resolved (below) |
| `d0d63e6fd` | stage A: one index contract (RtScene rows), hit data in RtScene records, buffer device addresses |
| `a6245a822` | stages 4 + 6: PRISMA `rayTracedReflections`, ray-query kernel, specular G-buffer, composite, tests |
| `75d978d70` | renderbench `--rt-reflections`, `rt_reflections.command`, capture scene, docs/skill, MSL refactor |
| `8cb110e52` | compile tests: specular MRT model permutations, PRISMA RT programs |
| `5de2522da` | E/W captured where `ambSpec` is consumed (probe-proof), forward model SSR paused under RT, full-mode SSR fallback |
| `2b6a2968d` | superseded evidence dropped |
| `65371aea8` | `PrismaScreenLighting` / `LumaWeavePostProcess` forward the hooks; **tested SHA** of `docs/evidence/rt-reflections-linux-vulkan-20261129.*` |
| this commit | handoff, manifest, captures of the tested SHA |

## A. Integration (how the conflicts were resolved)

- `GfxVulkan.cpp` (`VkDeviceCreateInfo::pNext`): the instance is Vulkan 1.1 and neither branch uses
  `VkPhysicalDeviceVulkan12Features`, so ONE chain of extension structs:
  `di -> VkPhysicalDeviceDescriptorIndexingFeatures (only when the bindless subset is enabled) ->
  VkPhysicalDeviceBufferDeviceAddressFeatures -> AccelerationStructureFeatures -> RayQueryFeatures`
  (the last three only from `prepareRayTracing`, only when every RT extension/feature exists).
  The bindless block runs first and pushes `VK_EXT_descriptor_indexing`; `prepareRayTracing` then skips the
  duplicate and records `rayTracingFirstExtension_` after it, so the existing "retry without ray tracing"
  keeps bindless; a second retry drops bindless too (never lose the device). Conditions unchanged:
  `AIVERSE_VK_RAYTRACING=0` (RT off, bindless on) and `AIVERSE_VK_NO_BINDLESS=1` (bindless off, RT on) — both
  run in the evidence (texture tables / RT tests pass or SKIP 77 as expected).
- `VkCompute.cpp`: binding 17 (ray query layout) and set 1 (texture table) kept; `endCompute` resets both.
  A ray-query compute can declare a texture table (the reflection kernel uses both).
- `CMakeLists.txt`: both test sets + `VkRayTracing.cpp` and `VkTextureTable.cpp` in `aiverse_gfx_vulkan`.
- Index contract (stage A, `d0d63e6fd`): `RtSceneTables` writes each record at `RtDrawObject::row` = the
  RtScene `userId` (TLAS custom index, holes allowed); a row RtScene hands to a new object in the same frame
  is never cleared by its previous owner's release; `setTlasOrder`/remap removed; shader reads
  `instances[customIndex]` (`rayQueryGetIntersectionInstanceCustomIndexEXT` / `get_committed_user_instance_id`).
  Table-owned slots stay for users without RtScene (one mode per table, mixing refused).
  `Renderer3D::collectRtDrawObjects` (temporary adapter) removed -> `Renderer3D::rayTracingDrawObjects` /
  `rtDrawObjectsFromScene` build the objects from `RtScene::instances()`, which now carry the draw's
  `Material*`, tint, vertex layout (ModelVertex 60 B / MeshVertex 28 B) and the BLAS geometry (buffers, offsets).
- RHI: `Device::bufferDeviceAddress(buffer)` (Vulkan `vkGetBufferDeviceAddress` of the version this frame reads,
  only on RT devices; Metal `gpuAddress`, macOS 13/iOS 16) and `Device::useComputeBuffers` (Metal `useResource`
  residency for address-only reads; Vulkan no-op).
- End-to-end test (`rt_reflections_vulkan` part A): Renderer3D RtScene -> rows -> `RtSceneTables` (+ BDA) ->
  a probe kernel built from the reflection kernel's own code traces 4 rays at a quad with a 2x2 base texture:
  each hit returns the exact texel colour (sRGB decoded), t = 4.000, custom index = the RtScene row, normal +z.

## B. Stage 4 — ray-traced reflection pass

PRISMA effect `rayTracedReflections` (catalog in `PrismaData.cpp`: Studio Post effects window and MCP
`postfx_*` are catalog-driven). Parameters: `intensity` 1, `mode` `hybrid|full` (Text, default hybrid,
invalid -> issue + hybrid), `resolutionScale` 0.5 (1/8 steps, min 16 px), `maxRoughness` 0.5, `rayDistance` 0
(= RtScene distance, `Renderer3D::setRayTracingDistance`, default 64 m), `shadowRays` false, `samplesPerPixel` 1
(1..4), `temporal` true, `ssrAccept` 0.9. Heavy, High tier by default; cost model in `prismaEffectWork`.

Dependencies requested automatically (`PostProcess::wantsRayTracedReflections`, true only with an active
effect, HDR requested, and a device with ray tracing AND bindless tables):
- Renderer3D switches its RtScene on (`setRayTracingScene`) and off again when the effect goes away;
- requests the surface G-buffer + the new specular G-buffer (MRT attachments 2/3);
- after `RtScene::build`: `rtDrawObjectsFromScene` -> `RtSceneTables::update` (BDA resolver,
  `rtDrawObjectMaterial`: models through `rt::materialSource`, meshes = vertex colour x tint, rough 0.6) ->
  `upload` -> `PostProcess::acceptRayTracing(RtFrameResources)` (TLAS, buffers, table, geometry buffer list,
  environment atlas; `available=false` + reason otherwise).
- Unavailable (no RT / no bindless / GL / GLES / D3D / LDR frame): nothing is requested or allocated, SSR runs
  as before, the frame is byte-identical (test D), the effect report says why (`device has no ray tracing`,
  `bindless texture tables unavailable: ...`, `no traced geometry yet` on the first frame, ...).
  `[postfx] rayTracedReflections inactive: <reason>` is logged once per reason change.

Kernel (`RtReflectionShaders.h` GLSL `GL_EXT_ray_query` + `GL_EXT_buffer_reference(_uvec2)` ->
SPIR-V 1.4 via `vk::compileRayQueryComputeProgram`; `RtReflectionShadersMetal.h` MSL `<metal_raytracing>`
`intersection_query`, Metal 3 pointers): per reflection texel (one full-res source texel) depth + G-buffer
-> position / oct normal / roughness; roughness <= maxRoughness; mirror ray below 0.05, else GGX VNDF
(Heitz 2018) with IGN + R2 per-frame jitter; origin offset along the normal (0.01 + 0.0015 x view distance);
`rayQuery` mask opaque | alpha-tested (alpha-tested candidates run `rtAlphaTest` on the material);
hit -> vertex/index fetch through the record's device addresses, `rtEvaluateMaterial` (rt/materials: UV
transform, textures, normal map, ORM, emissive, unlit) and `rtrShadeHit` = the PBR model shader's terms
(sun diffuse + GGX sun lobe [+ shadow ray], environment band / hemisphere ambient, split-sum environment
specular, rim, emissive; no point lights / shadow maps / baked GI at hits); miss -> confidence 0 (the raster
environment specular stays: it IS the miss radiance). Outputs (RGBA16F storage, per view):
`reflection` = rgb radiance + a confidence, `aux` = (hit distance, roughness, view distance, ray traced).
- hybrid: PRISMA `kSsrHit` (derived at build time from the current SSR G-buffer text: rgb + hit confidence,
  no composite) first; confidence >= `ssrAccept` -> no ray; rays that all miss keep the SSR hit
  (geometry drawn but not in the TLAS: terrain, skinned characters, particles).
- full: rays for every eligible pixel; when the scene also has an active `screenSpaceReflections` effect its
  hit image is used only where every ray missed (`PrismaStats::rtSsrFallback`).
- Temporal (minimal): `kRtTemporal` at reflection size, depth reprojection with the previous view-projection,
  3x3 neighbourhood clamp, history weight 0.85, reset on camera cuts (> 12 units) and on failed frames;
  per view id (`Prisma::rtViews_`, retired with `retireView` / `retireUnregisteredViews`; `CameraPostFxPool`
  owns one Prisma per camera, so the history is per camera).

## C. Stage 6 — composite

Choice for the environment estimate: **write what the model added** instead of recomputing it. The opaque model
pass (same MRT pass as the surface G-buffer) writes two more RGBA16F targets (`SurfaceGBuffer.h`,
`injectSpecularGlsl/Msl`, model shader key `gbuffer = 2`, `colorAttachmentCount = 4`):
`W` = split-sum weight `(F0*A + B)` (Q0: `F0*(1-rough)*0.5`) x the scalar specular occlusion the shader applied
x ao, and `E = ambSpec * ao`, captured right before the line that consumes `ambSpec`
(`col = ... + ambSpec * ao;`). Why: recomputing in post would need the same environment atlas, probes, baked
GI occlusion, AO, LUT and permutations — every later change (museum/probes box probes, baked GI) would silently
diverge; the capture point sees whatever produced `ambSpec`, so the replacement is exact by construction.
The scalar occlusion is recovered as `luma(ambSpec) / luma(L_env * W)` (exact for scalar occlusions:
`giOcc`, the probe mix of museum/probes).

`kRtComposite` (scene resolution): `scene + (L_rt * W - E) * weight`, weight = upsampled confidence x
`1 - smoothstep(0.75 maxRoughness, maxRoughness, roughness)` x intensity; depth-aware 2x2 upsample (bilinear x
view-distance similarity); unlit / non-model / sky pixels untouched (W.a = 0). Rays that miss: confidence 0 ->
pixel unchanged. No double count: while RT runs the SSR composite is skipped (hybrid: SSR only feeds the hit
image), and the forward model SSR of the trace tier (`setModelReflectionsEnabled`) pauses for frames that
publish a traced scene (`Renderer3D::modelReflections()`; water SSR unchanged).

Energy (test C, uniform environment, no sun): metallic sphere (rough 0.3) over a mirror floor (white metal,
rough 0.045): mean linear luminance of the rasterized sphere 0.1862 vs its ray-traced reflection 0.1829,
ratio 1.018 (limit 1.10). The off-screen check (test B): camera looking down (pitch 72°, fov 52°), red
quad at y = 6 above the camera, never visible: floor centre (231, 60, 60) with RT full and hybrid,
(151, 173, 198) with SSR only; 6144/6144 floor pixels red with RT, 0 without.

## API and scene keys (any scene)

```json
"postfx": {"hdr": "on", "effects": [
  {"type": "screenSpaceReflections", "intensity": 1.0, "surfaceGBuffer": 1},
  {"type": "rayTracedReflections", "mode": "hybrid", "resolutionScale": 0.5, "maxRoughness": 0.5}
]}
```
For the museum owner (a separate mode = a different PRISMA block, nothing else): add the
`rayTracedReflections` object to the hall/scene `postfx.effects` (keep or drop SSR; `"mode": "full"` keeps SSR
only as the miss fallback). Ray distance: the museum halls fit the default 64 m; for the whole museum in the TLAS
use `"rayTracing": {"scene": true, "wholeScene": true}` (renderbench) or `renderer.setRayTracingWholeScene(true)`.
Renderbench on any scene: `--rt-reflections off|ssr|hybrid|full` (+ `--rt-reflections-json '{"maxRoughness":0.7}'`),
report block `rtReflections` {traced, hybrid, temporal, width, height, instances, reason, wanted}.
Native: `PrismaStats::rtReflections / rtHybrid / rtTemporal / rtSsrFallback / rtWidth / rtHeight / rtInstances /
rtReason`; `Renderer3D::rayTracingFrame()` (RtFrameResources of the last render), `rayTracingTables()`,
`rayTracingDrawObjects()`; consumers implement `PostProcess::wantsRayTracedReflections / acceptRayTracing /
acceptSpecularGBuffer`. The wrappers `PrismaScreenLighting` (museum/renderbench `--profile full`) and
`LumaWeavePostProcess` forward the three hooks to the wrapped PRISMA.

## Real runs (Linux x86_64, clang 18, Release, Ninja, Mesa 25.2.8 lavapipe / llvmpipe LLVM 20, Vulkan 1.4.318, software ray query)

Recorded with `tools/agents/evidence.py` on `65371aea8`: `docs/evidence/rt-reflections-linux-vulkan-20261129.json`
(exit 0) + `.log.txt`:
- `rt_scene_contract` 104/104, `rt_shader_compile` 9 PASS, `rt_vulkan_accel` 73/73, `rt_renderer_vulkan` 25/25,
  `rt_material_tables` PASS (+ rows with holes, same-frame reuse, moved rows, mixed mode), `vulkan_texture_table`
  PASS, `rt_gbuffer_shader_compile` PASS (+ 8 specular MRT permutations x GLSL ES 3.00 / 3.30 / SPIR-V x LDR/HDR,
  MSL rewrite structure, PRISMA SSR hit / temporal / composite programs), `rt_gbuffer_vulkan` PASS,
  `vulkan_backend` 0 errors, `prisma_new_effects` PASS, new `rt_reflections_params` 32/32 (catalog, parse,
  plan, cost, kernel -> SPIR-V with RayQueryKHR + PhysicalStorageBufferAddresses, derived SSR hit, specular
  anchor, MSL structure), new `rt_reflections_vulkan` 77/77 (A hit material, B off-screen full / hybrid /
  full + SSR fallback, C energy 1.018, D no-RT byte equality).
- `ctest -R '_vulkan$' -E strata`: 22/22 (every PRISMA effect + GI/lighting case incl. `prisma_ssr_gbuffer_vulkan`).
- `AIVERSE_VK_RAYTRACING=0`: RT tests SKIP 77, backend / texture tables / G-buffer PASS.
  `AIVERSE_VK_NO_BINDLESS=1`: reflections SKIP 77, accel / renderer / G-buffer PASS.
- Renderbench (xvfb, Vulkan lavapipe, 640x360, procedural scene `tools/renderbench/rt_reflections_scene.py`):
  off / ssr / hybrid / full complete; hybrid and full traced (320x180, 6 TLAS instances, temporal).
  Captures `docs/evidence/rt-reflections-20261129/lavapipe-{off,ssr,hybrid,full}.png` + reports,
  `lavapipe-grid-off-ssr-hybrid-full.png` (top: off, SSR; bottom: hybrid, full). Visible: SSR's ragged cube
  and sphere reflections become clean in full; the gold sphere reflects the emissive panel BEHIND the camera
  (off screen) and the red cube; floor brightness identical in all modes (replacement, not addition).
- Renderbench `--profile full` (PRISMA wrapped by `PrismaScreenLighting`, the museum's profile), mode full: traced.
- `tools/renderbench/rt_reflections.command` run end to end on Linux (all four modes + grid, exit 0; on `75d978d70`).

## NOT verified

- **Metal**: `RtReflectionShadersMetal.h` (intersection_query, `RtInstanceRef` GPU-address pointers, texture table
  at buffer 10 + TLAS at buffer 11), the MSL specular MRT rewrite (4 colour outputs), PRISMA's three new programs
  through the MSL path, `bufferDeviceAddress` / `useComputeBuffers` in `GfxMetal.mm` — nothing compiled here.
  rt/materials' Metal table upload path (Storage buffer partial updates) is unverified too.
- Hardware ray tracing on Vulkan (only lavapipe software traversal), GPU timings (lavapipe numbers are CPU),
  Windows / Android, Studio and MCP editing (catalog-driven, not opened), `aiverse_tests` (recording-device
  suite: build of 339 steps started twice on 2 cores, stopped; NOT RUN), merged-tree Mac quick gate.
- Transparent / alpha-blended geometry is in the TLAS (mask bit1) but not traced by the reflection rays
  (mask 5 = opaque | alpha-tested); glass is not reflected by RT (SSR fallback / raster only).
- Skinned / morphed / VIVID, terrain and custom renderers are not in the TLAS (rt/accel limits): hybrid keeps
  SSR hits for them.

## How to check on the Mac Studio M3

1. `git fetch && git checkout rt/reflections`, BUILD_VOLUME mounted.
2. `tools/renderbench/rt_reflections.command` — builds `aiverse_renderbench` + `aiverse_rt_reflections_params_test`
   in `$BUILD_VOLUME/AIVERSE-builds/rt-reflections/renderbench-release`, renders the built-in scene in
   off / ssr / hybrid / full, writes `captures/rt-reflections-*.png|json` and the grid. Expect the log line
   `[gfx] Metal ray tracing: Apple M3 ... (hardware, Apple9+)`, per mode `traced: True` for hybrid/full and
   `reason: ''`. Compare with `docs/evidence/rt-reflections-20261129/lavapipe-grid-off-ssr-hybrid-full.png`
   (orientation may differ only by the Metal Y flip — it must not; report if it does).
3. Errors to send if any: `[postfx] rayTracedReflections inactive: kernel unavailable: <Metal error>`
   (MSL kernel), `model pipeline: ...` / `surface G-buffer model shader injection failed` (MRT), 
   `[postfx] prisma SSR hit ...` / `prisma RT reflection composite: ...` (PRISMA MSL).
   `reason: 'bindless texture tables unavailable: ...'` means the argument-buffer tier check failed.
4. Any scene: `tools/renderbench/rt_reflections.command <scene.json>` (one mode: add `full`), live window
   `RT_PREVIEW=30 tools/renderbench/rt_reflections.command <scene.json> hybrid`, parameters
   `RT_JSON='{"maxRoughness":0.7,"shadowRays":true}'`.
5. Then `ctest -R "rt_|prisma_new_effects"` in that tree and the merged-tree quick gate before main.

## Junctions with museum/ssr and museum/probes (not merged here)

Intended chain after both merges: **RT hit -> SSR hit -> box probe -> global environment**.
- museum/probes changes `env` (box-projected probe) and the occlusion line (`ambSpec *= mix(giOcc, 1, probeTotal)`)
  BEFORE `col = ... + ambSpec * ao;`. The specular capture sits right before that line, so E includes the probe and
  W the probe-aware occlusion: an RT miss keeps the probe, an RT hit replaces it. Nothing to change; verify that
  `kSpecularAnchor` ("+ sun * spec * sh + ambSpec * ao;") still exists after the merge (`rt_gbuffer_shader_compile`
  fails otherwise) and that the probe permutation compiles with the specular outputs.
- museum/ssr rewrites PRISMA `kSsr` and the forward model SSR (`ssrTrace`, gated by `u_trace2.w > 1.5`).
  (a) Forward model SSR: paused by `Renderer3D::modelReflections()` while RT runs (same gate) — keep its new
  calls behind `trace2.w > 1.5`. (b) `kSsrHit` is derived from the SSR text by two anchors
  (`rtrefl::kSsrFinalAnchor` = the final `RETURN(vec4(mix(color.rgb, reflected, clamp(reflectance * fade, 0.0, 1.0)), color.a));`
  and every `RETURN(color);`), and rt/materials' `kSsrGbuffer` by its own two anchors. If the new kSsr changes
  them, hybrid reports `hybrid unavailable (SSR hit variant), full mode used` and `rt_reflections_params` /
  `rt_gbuffer_shader_compile` fail: adapt the anchors to the new final RETURN (it must output the SSR radiance
  and a hit confidence) — do not copy the SSR algorithm. (c) museum/ssr's miss returns the source colour (env/probe):
  for kSsrHit that must be confidence 0, which the `RETURN(color) -> RETURN(vec4(0.0))` rule guarantees.
- Order inside PRISMA: hybrid = SSR first (cheap), RT where SSR is not confident; full = RT first, SSR only where
  every ray missed. Both end in the model's own environment specular (probe / global env).

## Interface for the denoiser (stage 5, other agent)

- Inputs per view (`Prisma::rtViews_[viewId]`): `reflection` (RGBA16F, rgb radiance, a confidence),
  `aux` (x hit distance in world units, 0 = no hit, -1 = SSR-only texel; y roughness; z view distance of the
  source texel; w = 1 when rays were traced), both at reflection resolution, plus the surface G-buffer
  (normal/roughness/metallic) and depth at scene resolution. History ping-pong `history[2]` + `current`,
  `previousViewProj`, `previousCameraPos`, `valid` (reset on cuts / failed frames).
- Replace `kRtTemporal` (one `draw` in `Prisma::resolve`, block "RT reflections") with the denoiser: it reads
  `v.reflection`, `v.aux`, the history and writes the image the composite samples (`reflection` variable);
  the composite needs rgb + confidence in the same layout. Keep the composite's upsample (or feed it a
  full-resolution image: set `p1` to the full size).
- Per-object motion: `PrismaMotionTextureInput` (object velocity) is available in Prisma for the same view.

## Limits

- One bounce, no recursion; hits ignore point/spot lights, shadow maps, baked GI probes/lightmaps, fog, PRISMA
  sky (hemisphere / environment atlas instead); Shader Graph materials use the baked constants (rt/materials).
- Rough surfaces: 1-4 rays per texel + minimal temporal: visible noise above roughness ~0.3 until stage 5.
- Ray origin bias may miss contacts closer than ~1-2 cm at long view distances.
- First frame after enabling: "no traced geometry yet" (RtScene collects sources during the frame).
- `resolutionScale < 1` upsample can leak at thin silhouettes (depth-aware, not normal-aware).
- Memory per view at 1920x1080, scale 0.5: 4 x RGBA16F at 960x540 (~16 MiB) + specular G-buffer 2 x RGBA16F at
  full size (~32 MiB) + the surface G-buffer; BLAS/TLAS and tables as rt/accel / rt/materials.

## Next

- Mac: run step 2, fix MSL compile errors (kernel, MRT rewrite, PRISMA programs) with the logs above.
- Run the museum mode with `--profile full` (wrapper forwards exist; not exercised on Linux).
- Stage 5 denoiser (interface above); transparent hits (mask bit1) with a refraction/tint path; reflections of
  skinned characters once rt/accel refits VIVID BLAS; terrain through `addRayTracingSource`.
- Studio/MCP smoke (`postfx_catalog`, Post effects window), `aiverse_tests`, merged-tree quick gate.
