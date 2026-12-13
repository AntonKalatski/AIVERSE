# TerraWeave Geometry Clipmap — stage 6c7k12i2

Parent: `65cdf20b0fda9067fac720a881d5495c1f1afb91`. Branch: `integration/terraweave-macro-20261130`.

## Implementation

Stage 6c7k12i2: explicit retained rigid ModelDraw MACRO2/standalone/composite MACRO3 displaced receivers, exact selected direct ModelItems and same camera/U6/geometry/material proof across colour/albedo/normal, shared roughness AA, checked group failure gate; native pixel parity and production activation pending.

- Add `MacroModelReceiverShaders.h`. Reuse the existing MACRO analytical/continuous/composite injection (same source gradients, hit UV/position, pigment, signed normal, GL fragment depth and Metal [[depth(any)]]). Only relocate the existing Luma material/surface return blocks after the common specular anti-aliasing and metallic clamp. Legacy receiver shaders keep their original path and normal/roughness policy.
- Renderer3D preflights the actual selected ModelItems, not another scene traversal. For the explicit view, match retained ModelDraw relief or standalone grain material receipts from the complete sealed roster; standalone grain receipts now deduplicate by exact selected material state, not just normal slot. Admit only original rigid indexed opaque PBR primitives with exact resources and ordinary metric chart; no alternate LOD, GPU-selected macro primitive, skin/morph/graph/VT, palette, unsupported transmission, unlit, dissolve or unrepresented noncaster. Limit preflight to 65536 model items and 8192 procedural entries, use same main/material/surface mode and warmed native HDR pipelines. Store copied selected material state, geometry/material revisions, exact range/world/tint/buffer/texture handles, retained height generation, U6, device-frame/fence/scene/revision/camera. The renderer does not retain the roster or a callback to its temporary source vector.
- At each actual main-camera pass, recheck camera, source and exact U6, then encode the same selected visible MACRO items via checked single-primitive direct draws. Keep original ModelItem coverage and skip these entries in the ordinary batch loop; unrelated ModelDraws retain their existing render/batching/STRATA path. Refuse mode substitution on pipeline, texture or draw failure. Before the first checked draw, stale state may continue ordinary rendering with checked lighting poisoned; after a potentially partial checked draw, do not retry that draw. A late unexpected procedural item, duplicate/missing pass or failed encoding prevents the existing checked receiver frame from completing. Counters separate colour/material/surface and refusals. Clear the per-view state on resolve, discard, shutdown and beginScene.
- Add trailing `TerraWeaveMixedLumaEmbeddedOwners::modelDisplacedReceivers` (default false) requiring the existing alpha + grain/relief roster opt-in. The actual masked host preflights before BVH publication; cancel the staged renderer plan on ordinary fallback. It can coexist with ALR2 or ALR3 and terrain's independent displacedReceivers switch. Existing ray-only and ordinary modes remain unchanged; no new GPU mesh, point cloud, texture or binding.
- Authored shader-source and real Vulkan compile fixtures for all three model modes and both receiver outputs; actual mixed Vulkan host fixture moves the existing ECS model into the camera, exercises off-camera refusal, MACRO2, standalone MACRO3, retained derived composite MACRO3, combined selected terrain receiver group, late material revision refusal, and ordinary recovery with portable/GPU STRATA. Tests check actual three-pass draw accounting, not pixel values.

- Lower-level hybrid admission declares same-view demand for either terrain relief or ModelDraw displaced receivers. The prepared model group excludes local-tile composition; a late conflicting hook refuses checked lighting. Added frame-state regression coverage for additional-member failure before/after terrain callback completion and fresh-view recovery.

## Verification

Source-level review and branch publication only. Rechecked git access in this container: GitHub host resolution failed. No full repository clone, GLSL compiler or native Metal device available. C++ build, CTest, catalog generation/check, Metal/Vulkan shader compile/dispatch, pixel-depth/normal readback and visual/performance acceptance NOT RUN. The native fixtures are authored, not executed. Native Metal execution and actual pixel/receiver parity are not claimed. Strict diagnostic direct MACRO primitives only; ordinary unrelated batches remain unchanged, no displaced directional sun caster, local tile replay, residual/far/VT or production activation.

## Next

Native Pixel Parity: measure actual scene/material/surface depth, albedo/metallic and signed normal/roughness for visible MACRO2/MACRO3 models and selected terrain on Metal and Vulkan; test failure/ordinary recovery. Complete remaining fallback/residual/directional shadow contracts and consolidated build/test acceptance before production.

## Mac verification in progress

On 72e888a518f04c65d97548f8d25cb1311470b635 AppleClang rejected the unqualified Primitive in the clipmap GPU-contract test because both the RHI and model owners declare that name. Qualify the mesh primitive and rerun before native pixel measurements.

### Mixed-scene acceptance, Apple M3 Ultra

Commit `21a734a54f7b816eab3bbe7891367fed3da64586`, based on `72e888a518f04c65d97548f8d25cb1311470b635`. The two compile fixes are in tests/geometry_clipmap_gpu_test.cpp and engine/world/TerraWeaveClipmapHybrid.h. GeometrySceneData.cpp now accepts and type-checks the existing scene-level retainLumaCasterGeometry setting used by GeometryScene.cpp. CMakeLists.txt and tests/render/terraweave_mixed_luma_scene_vulkan.cpp now exercise the same portable STRATA roster on Metal, with the input manifest at version 1. GPU-selected STRATA remains specific to the Vulkan fixture.

On a cold device, Apple Metal reported a valid selected pipeline, applied MACRO mode 3 and HDR warm status Pending. The fixture discards the ordinary fallback draw list, completes the frame and uses a new scene token before retrying with a five-second deadline. Every expected final admission, refusal and ordinary recovery remains checked.

Release build on BUILD_VOLUME. `aiverse_terraweave_mixed_luma_scene_metal_test --require-device` passed on Apple M3 Ultra with 52 pipelines and zero pipeline failures. On the committed tree, `ctest -R '^(macro_analytic|geometry_clipmap_gpu_contract|terraweave_mixed_luma_scene_metal)$' --output-on-failure` passed 3/3 in 24.97 s. Skill catalog validated 310 entries, skill audit had zero errors and two existing building-tool warnings. Python 3.12 feature manifest structural check passed.

This fixture verifies native draw and receiver transactions. Pixel-by-pixel depth/albedo/normal matching remains the next acceptance step. Linux/Vulkan and the merged-tree Mac quick suite were not run.
