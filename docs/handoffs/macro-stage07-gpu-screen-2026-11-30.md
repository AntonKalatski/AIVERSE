# MACRO Stage 07 — bounded meshless GPU screen evaluator

Branch: `feature/macro-microgeometry-20261130`.
Stage 06B: `9a9e627517aa11a8a633f53a0ee352720c8ae5dd`.
GPU ABI: `8f2f72e2c369a6ffc04a95f5e9866cb571c53437`.
Metal/Vulkan source: `3858adeb63aef5288774842d62572f5e058b41b0`.
CPU/recording-RHI test source: `85c5167c59ca9d3acc556a8a00131ae9f76c0ef1`.
CMake: `539a2fcc91481f9a159b7c0b8d4b0d2d3662aa67`.
Feature manifest: `aec724adc033eacc7e384b2205245fa74773dfd9`.

## Delivered
- MacroGpuScreen.h/.cpp: CPU packing/oracle and real RHI compute submission
  implementation with Metal MSL and Vulkan GLSL450 kernels.
- One invocation evaluates a frontmost LOD0/STRATA sample supplied by the
  renderer: displaced point, projected depth, world normal, footprint, UV and
  effective tier. Ineligible/invalid samples yield zero tier.
- 96-byte input and 80-byte output records, at most 65,536 per dispatch.
  11 MiB maximum logical borrowed storage per maximal batch, not a measured
  GPU allocation. No world-size or full-screen point allocation in MACRO.
- Shared per-view sample/dispatch budget, 64-bit logical screen grid and
  checked 32-bit slice ABI. Device-generation lease, actual GPU fence,
  buffer capacity checks and explicit pipeline shutdown.
- aiverse_macro_gpu (AIVERSE::macro_gpu) target and macro_gpu_screen
  CTest source. Public API policy, skill and feature manifest updated.

## Verification
Tests NOT RUN. The environment has no full checkout or Metal/Vulkan
hardware test capability. The recording-RHI fixture is not shader execution.
No visual, GPU timing, parity or merged-tree acceptance is claimed.
On a compatible configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_tests aiverse_macro_material_tests aiverse_macro_scene_tests aiverse_macro_virtual_points_tests aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(reference|material|scene|virtual_points|screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Limitations / next
The compute evaluator is not yet attached to the live Renderer3D passes.
It consumes prepared frontmost records and sampled normal/height rather
than capturing visibility or sampling textures independently. Caller owns
buffer lifetime and ordering even on a failed encode. It outputs candidate
depth, not a resolved raster depth; never remove base coverage on this basis.
Next: integrate the existing renderer's visibility/material producer from
actual LOD0/STRATA draws, actual meshless point/analytic coverage and depth
resolve, per-view temporal stability and device benchmarks. Do not create
another Model, per-grain mesh, or full permanent point cloud. No main merge.
