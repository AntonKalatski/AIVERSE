# MACRO Stage 09 — meshless analytical granular surface in Renderer3D

Branch: `feature/macro-microgeometry-20261130`.
Stage 08B base: `c8c65f3e4f232e3adcf4a841c9aa97f6e934a118`.
Analytical CPU/ABI: `ab6492733f850466c2e028e1a8d8926a94f497b0`.
Shader source: `d13c32a3df5dadd5c6627918713dbd1be37f807e`.
Renderer integration: `ba5decb1b2da43da4f625f257ffa9194bbd1e3dd`.
Batching: `a6375027b346b3760436ba263829b91e6948b14f`.
Exact base normal fallback: `842cf7eedca4c1445be6e73c9d5407e4b55b9b77`.
Base surface and batch admission: `3b45bf610984c3b39e53b304bc27563476a42e71`.
Test source: `d9676303aa4a0b554df80f1692afbaa5506814bf`.
CMake: `e7c419643f8283b7774d9f989ae95182f76bd2d7`.
Feature manifest: `f1bdf9964871b852224cd6305a2270c2d87c96d9`.

## Delivered
- MacroAnalytic.h: bounded CPU ellipsoid intersection reference,
  deterministic material-lattice cell identity, 96-byte U6 including the
  48-byte appearance prefix, physical limits, material equality and view
  parameters for perspective/orthographic cameras.
- MacroAnalyticShaders.h: portable GLSL/MSL source, derivative-based metric
  chart validation, local 3x3 cell intersection, shifted material UV and
  world position, mapped-normal rotation, projected fragment depth.
  GLSL initializes gl_FragDepth to source depth; MSL rewrites every return
  to a color + depth(any) result. No hit preserves original coverage.
- Renderer3D: new optional main opaque shader permutation. Admits rigid
  original-node surfaces (LOD0 or compatible STRATA source), bounded
  granular profiles, existing normal map and ordinary PBR. Mixed batches,
  unsupported permutations and failed shader creation preserve source
  coverage; optional pipeline failure tries colour-only then original PBR.
- GpuMaterialState: analytic parameters participate in existing exact
  hash/equality; active fused materials decline incompatible GPU ICB ABI.
- macro_analytic CTest source, optional GLSL ES/GL33/Vulkan compile,
  docs, feature manifest, API policy and skill.

## Scope and limitations
This is one analytic hit per covered source raster fragment, not a second
Model, mesh, point buffer or independent point-cloud renderer. Actual
point count follows render resolution and covered fragments; 4/16 sample
per pixel resolve is not wired. Overdraw may increase evaluations and
fragment depth writes can disable early-Z. Base silhouette remains
unchanged. Positive relief only; calibrated orthogonal UVs, bounded cell
size/height, view cosine >= 0.6, float precision and opaque rigid admission.
The local UV lattice does not yet match the earlier patch/grain oracle.
No actual STRATA/device parity, self-shadow, motion/depth/reflection/MRT
parity, arbitrary chart seams, explicit height-map ray path or material
morphology library. Stage 07 tiled compute producer/consumer integration
remains pending. Material mode is opt-in; disabled materials preserve base.

## Verification
Tests NOT RUN. No full checkout/native GPU compilation or visual evidence
available in this environment. No hardware throughput or acceptance claim.
For a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests aiverse_macro_scene_tests aiverse_macro_virtual_points_tests aiverse_macro_screen_tests aiverse_macro_appearance_tests aiverse_macro_appearance_shaders_tests aiverse_macro_analytic_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material|scene|virtual_points|screen|appearance|appearance_shaders|analytic|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Next: actual real-device visual/depth fixture, renderer-visible tiled
compute producer and multi-sample resolve, stable grain-local detail and
material-specific microstructure. No main merge.
