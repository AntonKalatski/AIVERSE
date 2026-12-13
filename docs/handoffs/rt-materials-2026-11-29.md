# rt/materials — RT reflections stages 2 (hit materials) and 3 (surface G-buffer), 2026-11-29

Branch `rt/materials` (from `origin/main` aaf62b0c; `origin/main` re-fetched before each stage, no new commits).
Commits: stage 2 `4f563e0a`, stage 3 `84c6ca2a` (this handoff is committed separately after it).
Feature manifest `docs/features/rt-materials-gbuffer.json`, roadmap `render/rt-materials-gbuffer` (in progress).
Owner rules followed: no genre checks, everything in `engine/gfx` / `engine/render`; demos/museum and
`tools/renderbench/museum_showcase.py` untouched (the museum mode is wired separately by the owner).

## What was done

### Stage 2 — materials at the hit point
- `engine/render/RtMaterials.{h,cpp}` (GPU-free core + optional GPU mirror):
  - `RtMaterialGpu` (96 B std430): base colour, emissive×strength, alpha cutoff, metallic, roughness,
    normal scale, occlusion strength, texture indices (base, normal, ORM, emissive; `kRtNoTexture` = none),
    KHR texture transform, flags (double-sided, alpha-tested, blend, unlit, graph-baked, vertex colours,
    linear base/emissive, two-channel normal).
  - `RtInstanceGpu` (112 B): normal matrix rows (inverse transpose, mirrored flag bit0), tint, vertex/index
    buffer device addresses (filled by rt/accel's resolver), material index, TLAS mask, firstIndex /
    indexCount / baseVertex / vertexStride (60, `ModelVertex`).
  - `RtSlotAllocator` (stable slots, coalesced dirty ranges, reuse only once `completed >= release fence`),
    `RtTextureTable` (refcounted bindless slots per texture handle, queued descriptor writes),
    `RtMaterialTable` (key = (model, index) or the override `Material*`; refcount by instances; rewritten
    only on content change), `RtInstanceTable` (key = object id; reorder-invariant; removed instances get
    mask 0 so a stale TLAS entry cannot hit), `RtSceneTables` (all three + upload of dirty ranges to Storage
    buffers that grow by doubling + texture table writes; `memory()` and `lastStats()` for accounting).
  - `materialSource(Model, Material)`: from the engine PBR material, using the same texture resolvers as the
    model shader (procedural pins, linear/BC5 flags). **Simplification for Shader Graph materials**: the
    authored constants plus the first graph texture as base colour when there is no base texture
    (`kRtMatGraphBaked`); the per-pixel graph network is not evaluated at a hit. Occlusion texture only when
    it is the packed ORM (`occlusionTex == mrTex`).
- Bindless textures in the RHI (`engine/gfx/Gfx.h`): `TextureTableHandle`, `textureTableCaps()`,
  `createTextureTable / writeTextureTable / destroyTextureTable / bindComputeTextureTable`,
  `ComputeDesc::textureTableCapacity`.
  - Vulkan (`VkTextureTable.cpp`, `VkCompute.cpp`, `GfxVulkan.cpp`): the `VK_EXT_descriptor_indexing`
    subset (runtime array, partially bound, sampled-image update-after-bind, update-unused-while-pending,
    non-uniform indexing) is queried with `vkGetPhysicalDeviceFeatures2` and enabled at device creation
    when present; table = set 1 binding 0 `sampler2D[N]`. `AIVERSE_VK_NO_BINDLESS=1` forces "unavailable".
  - Metal (`GfxMetal.mm`): tier-2 argument buffer of `MTLResourceID` (`gpuResourceID`, macOS 13 / iOS 16),
    bound at `[[buffer(10)]]` with `useResource` for every live entry. **Not compiled or run here.**
  - GL/GLES/D3D/CPU: `supported = false` with a reason; the RT path must stay off (no silent fallback).
- `engine/render/RtHitShading.h`: one include for GLSL (SPIR-V compute or fragment) and MSL:
  `rtAlphaTest`, `rtEvaluateMaterial` (UV transform as the model VS, sRGB decode unless linear, vertex
  colour, tint, normal map with two-channel reconstruction, ORM, emissive, unlit) and `rtShadeHit`
  (base × (sun · N·L [× `rtShadowVisibility` with `RT_HIT_SHADOW_RAY`] + environment/hemisphere + dynamic
  GI) + emissive, ambient F0 specular for metals, no recursion). Reused, not duplicated: the environment
  atlas lookups now live in `ModelEnvironmentShaders.h` and are expanded into both the model shader (bytes
  unchanged — checked by comparing all six model shader strings before/after) and the hit shader;
  dynamic GI is `dynamicGiAt` from `GiDynamicShaders.h`. Baked probe GI (`PROBES`) is a per-object vertex SH
  in the model shader and is not available per hit — hits use environment / dynamic GI / hemisphere.
- Narrow adapter until `RtScene` exists: `Renderer3D::collectRtDrawObjects(std::vector<rt::RtDrawObject>&)`
  converts the frame's model items (the list the opaque model pass draws) into draw objects: rigid
  geometry or a per-instance deformed vertex stream; GPU-skinned/morphed/baked items are skipped.

### Stage 3 — shared surface G-buffer
- Format (`engine/render/SurfaceGBuffer.h`): RGBA16F, same size as the scene target, cleared to 0:
  xy = octahedral world normal, z = roughness [0.045, 1] (z < 0.02 = no model surface), w = metallic.
  Normal maps, Shader Graph `normal`/`roughness`/`metallic` outputs and back-face flip are included (written
  right after `// SG_SURFACE`, the same point LumaWeave's receivers read). Unlit materials stay 0.
- Written only on request: `PostProcess::wantsSurfaceGBuffer()` (PRISMA: active
  `screenSpaceReflections` with `surfaceGBuffer = 1`) or `Renderer3D::setSurfaceGBufferRequested(true)`.
  Renderer3D then ends the open scene pass right before the opaque models, draws them in an MRT
  `beginRenderTargets` pass (colour/depth loaded, G-buffer cleared) and resumes the scene pass without
  clears; Metal/Vulkan/GL all expose `beginRenderTargets`. Requires an HDR (RGBA16F) post-process scene
  target. `surfaceGBufferStatus()` reports requested/written/reason; the texture is retired as soon as
  nobody requests it and is counted in the renderer memory report.
- Model MRT permutation: derived at build time from the final (graph/VT-injected) sources —
  GLSL gets explicit locations + `o_gbuffer`, MSL `fs_main` returns `AiverseGbufferOut` (every `return`
  rewritten). New `ModelShaderKey::gbuffer` flag; pipeline `colorAttachmentCount = 2`, RGBA16F + RGBA16F,
  `linearTarget`. The GPU-encoded Metal ICB path is skipped inside the MRT pass and the Metal ICB variant is
  not built for MRT pipelines. If an MRT pipeline cannot be built (e.g. strict precompiled Metal archives),
  the G-buffer is disabled from the next frame (`surfaceGBufferBroken_`, reset when model programs retire).
  **Without a request the model shader sources are byte-for-byte the previous ones and no pass is split.**
- PRISMA SSR: `kSsrGbuffer` program derived from the current `kSsr` text (`gbuffer::prismaSsrBody`), tex2 =
  G-buffer; per pixel the G-buffer normal replaces the depth-reconstructed one where valid, reflections fade
  out above `roughCutoff` (0.8) and metals reflect at full intensity (`metallicBoost`, 1).
  `PrismaStats::ssrSurfaceGBuffer`. Studio (Post effects window) and MCP `postfx_set` show the new
  parameters automatically (catalog-driven) — not run here.
- Wrappers forward the hooks: `LumaWeavePostProcess` and `PrismaScreenLighting` → wrapped PRISMA.
- **LumaWeave adapter kept**: LumaWeave High/Ultra still renders its own receiver pass (signed xyz world
  normal + roughness, independent depth) consumed by Metal-only compute shaders
  (`LumaWeaveScreenMetal.h`). Moving it to the oct-encoded shared G-buffer changes those Metal kernels, which
  cannot be built or tested on Linux; to keep its Metal tests intact it stays as is. Next step for the Mac:
  let `LumaWeavePostProcess::wantsSurfaceGBuffer()` return true at High/Ultra and decode
  `aiverseOctDecode(xy)`/z in its receiver kernels instead of the second model pass.

## API and scene keys (to switch the mode on in any scene)
- Scene / game JSON (PRISMA block, key `postfx`):
  `{"effects": [{"type": "screenSpaceReflections", "surfaceGBuffer": 1, "roughCutoff": 0.8, "metallicBoost": 1}]}`
  (HDR frame and the SSR quality tier — High by default — are required, as for SSR itself).
- Native G-buffer: `renderer.setSurfaceGBufferRequested(true)` → after `render()`:
  `renderer.surfaceGBuffer()`, `renderer.surfaceGBufferStatus()`; PostProcess consumers implement
  `wantsSurfaceGBuffer()` / `acceptSurfaceGBuffer(texture, w, h)`.
- Native RT tables (per frame, render thread, outside passes):
  ```cpp
  rt::RtSceneTables tables;                       // one per scene/view set
  std::vector<rt::RtDrawObject> objects;
  renderer.collectRtDrawObjects(objects);         // or RtScene from rt/accel
  tables.update(objects, {dev.gpuSubmissionFence(), dev.gpuCompletedFence()}, geometryResolver);
  if (!tables.upload(dev)) { /* tables.reason(): RT path off */ }
  // bind: tables.materialBuffer(), tables.instanceBuffer(), tables.textureTable() (bindComputeTextureTable)
  // TLAS: instanceCustomIndex/userID = tables.instances().slotOf(objectId), mask = record.mask
  tables.releaseGpu(dev);                         // on shutdown, after GPU idle
  ```
  No scene JSON key enables the RT tables yet: stage 4 (reflection pass) owns the switch.

## Contract with rt/accel (also in the `RtMaterials.h` header)
- `instanceCustomIndex` (Vulkan, 24 bits) / `userID` (Metal) = `RtInstanceTable::slotOf(objectId)` — the
  stable record index, independent of TLAS order. Max 2^24 slots.
- Mask: bit0 opaque, bit1 transparent, bit2 alpha-tested; `RtInstanceGpu::mask` holds the value.
- Object ids and order come from `RtScene`; until then `Renderer3D::collectRtDrawObjects` (stable id =
  persistent draw id × node × primitive ordinal, splitmix64). `RtScene` only needs to emit `RtDrawObject`.
- Geometry: `RtGeometryResolver` returns vertex/index device addresses (Vulkan BDA / Metal `gpuAddress`);
  offsets `firstIndex` (already + model `gpuFirstIndex`) and `baseVertex`; uint32 indices; `ModelVertex`
  60 B (pos 0, normal 12, uv 24, tangent 32, colour 48).
- `origin/rt/accel` appeared during stage 3 (e6be2583). Its `RtScene` publishes userId == TLAS position
  (not my stable slot). Bridge added: `RtSceneTables::setTlasOrder(objectIds in TLAS order)` → `remap()` /
  `remapBuffer()`; shader row = `remap[customIndex]` (4 B per instance, re-uploaded only when the order
  changes). Simpler alternative for the integrator: let RtScene write `slotOf(objectId)` as userId.
  Masks match (`gfx::kAccelMask*` == `kRtMask*`). With RtScene, build `RtDrawObject`s from its
  `RtInstanceRecord` (owner = Model*, materialIndex, objectId, transform) so ids agree.
- **Merge conflict to resolve** (`GfxVulkan.cpp`): both branches set `VkDeviceCreateInfo::pNext`
  (rt/accel `prepareRayTracing`, mine the descriptor-indexing struct). Chain them; if rt/accel uses
  `VkPhysicalDeviceVulkan12Features`, set the five descriptor-indexing booleans there instead of chaining
  `VkPhysicalDeviceDescriptorIndexingFeatures` (both in one chain is invalid), and drop my retry-less path
  into its "retry without ray tracing" fallback. `VkCompute.cpp`: rt/accel's ray-query layout (binding 17)
  and my table (set 1) are independent; keep both.

## Real runs (Linux container, clang 20, Release, Mesa lavapipe 1.4.318)
Build: `/home/claude/build-rtmat` (Ninja, Release, clang, same options as the museum build + `AIVERSE_BUILD_HDR_TESTS=ON`).
`ctest -R "rt_material_tables|rt_gbuffer_shader_compile|vulkan_texture_table|vulkan_backend|rt_gbuffer_vulkan|prisma_new_effects|prisma_ssr_vulkan|prisma_ssr_gbuffer_vulkan|prisma_ao_vulkan"`
→ 9/9 passed; `ctest -R "_vulkan$" -E strata` → 20/20 passed (all PRISMA effects + GI/lighting on lavapipe).
- `rt_material_tables` (CPU): ABI offsets, contract (stable slots, reorder → nothing dirty, masks), one moved
  object → one dirty record, material edit → one material record, release at fence 5 reused only after
  completed ≥ 5, shared texture slots, zero/duplicate id rejection, scene clear, resolver addresses, mirrored
  flag, TLAS-order remap for RtScene. PASS.
- `vulkan_texture_table` (lavapipe): caps supported (max 16384), nonuniform sampling of 3 entries from a
  compute shader, in-place entry rewrite between frames, dispatch refused without a bound table, capacity
  mismatch refused, `AIVERSE_VK_NO_BINDLESS=1` device refuses everything; `RtSceneTables` upload: first
  upload 528 B, unchanged frame 0 B, one tint change = exactly 112 B, read-back records match. PASS.
- `rt_gbuffer_shader_compile` (glslang): 99 checks — 8 model MRT permutations (+graph surface) × GLSL ES 3.00 /
  3.30 / SPIR-V × HDR/LDR, PRISMA SSR depth + G-buffer variants, hit shading fragment (base, environment,
  dynamic GI, shadow-ray hook) and SPIR-V compute with the bindless table, oct round trip (2000 dirs),
  MSL rewrite structure (every `return` carries the G-buffer), default sources free of G-buffer code. PASS.
- `rt_gbuffer_vulkan` (real Renderer3D + PRISMA, lavapipe): no request → nothing written/allocated;
  `surfaceGBuffer: 1` → written, `ssrSurfaceGBuffer` true, centre texel normal (0,0,1), roughness 0.300,
  metallic 0.700, background 0; request withdrawn → texture released; native request works without PRISMA;
  final image with vs without the split MRT pass differs by at most the ±1/255 PRISMA dither (the same as two
  consecutive plain frames); `collectRtDrawObjects` returns the drawn primitive. PASS.
- `prisma_ssr_gbuffer_vulkan` (new case of `aiverse_hdr_vulkan`): SSR with `surfaceGBuffer: 1` in the HDR GI
  scene. PASS (diff 1.736 vs 1.738 for depth SSR). Capture: `docs/evidence/rt-materials-20261129/
  prisma-ssr-vulkan-off-depth-gbuffer.png` (left off, middle depth-normal SSR, right G-buffer SSR).
- Model shader sources before/after the `ModelEnvironmentShaders.h` extraction: identical length and hash
  for all six strings (manual check, `kModelVS/FS/MSL`, shadow VS/FS/MSL).

## Not verified
- Metal: texture tables (argument buffer tier 2 / resource IDs), MSL hit shading, the MSL MRT model
  permutation and the MRT pass on Metal; ICB exclusion. Nothing Metal was compiled.
- GL / GLES 3.0 runtime of the MRT pass (sources compile for GLSL ES 3.00 and 3.30; no GL context here).
  GLES needs RGBA16F colour buffers (EXT_color_buffer_float) — HDR PRISMA already requires it.
- Studio / MCP editing of the new SSR parameters (catalog-driven, not run); screenshots/captures, web demo.
- Performance (MRT bandwidth on M3, table upload cost at scale) — not measured.
- Full `aiverse_tests` suite and the merged-tree Mac quick gate.

## How to check on the Mac Studio M3
1. Build the Metal targets on BUILD_VOLUME (`cmake --build <build-volume-build> --target aiverse_editor aiverse_renderbench`)
   — this compiles `GfxMetal.mm` with the texture-table code; fix any availability warning there.
2. Any scene with HDR PRISMA and SSR: add `"surfaceGBuffer": 1` to its `screenSpaceReflections` effect.
   Expect: no console `model + surface G-buffer` pipeline errors, `PrismaStats::ssrSurfaceGBuffer` true,
   reflections on normal-mapped floors follow the normal map, rough surfaces lose SSR above 0.8,
   metals reflect strongly. Frame capture (Xcode): opaque models are drawn in a 2-attachment pass;
   the second attachment shows the oct normal / roughness / metallic. With `surfaceGBuffer: 0`
   the capture must show the old single pass.
3. Texture tables: a Metal port of `tests/render/vulkan_texture_table.cpp` (compute `cs_main` reading
   `constant AiverseTextureTable& [[buffer(10)]]`) must sample the written entries; `textureTableCaps()`
   must report supported on M3.
4. MSL hit shading: compile `RtHitShading.h::kRtHitMsl` inside a test kernel (`newLibraryWithSource`).

## Next step
Stage 4 (reflection pass): ray-query compute at half resolution reading `surfaceGBuffer()` for the ray
origin/normal/roughness, `RtSceneTables` buffers + texture table for hit shading (`RtHitShading.h`),
TLAS from rt/accel with the index contract above.
