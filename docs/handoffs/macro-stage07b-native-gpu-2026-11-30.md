# MACRO Stage 07B — real-device screen evaluator parity fixture

Branch: `feature/macro-microgeometry-20261130`.
Native fixture: `1d23d47c4eb4b4d4eb745b0459b137f28ceac7d0`.
CMake: `677fe60a730be4f3a306936e500a6510e3ade92d`.
Docs: `ccbc2070137b005aa95a051f8748fd4b1408268d`.
Manifest: `48f71fce383df214b3f3fafb87c57b1881b72241`.

## Delivered
- Isolated aiverse_macro_gpu / AIVERSE::macro_gpu target, linked to the
  portable aiverse_macro core; no duplicate compilation of MacroGpuScreen.cpp.
- tests/render/macro_gpu_screen_native.cpp: actual Metal offscreen device or
  Vulkan offscreen device; compute shader compilation and GPU readback
  compared to evaluateGpuScreenPoint CPU reference. Tests use actual input
  records, not fake successful GPU counters. Covers 4K tail, odd viewport,
  max uint32 sample ID, per-material tier, mirrored tangent, invalid
  records and displaced depth. Small test batches only.
- Opt-in AIVERSE_MACRO_GPU_TESTS CMake option; Metal CTest requires a real
  working Metal device, Vulkan CTest skip 77 if no driver/compute.
- No production GPU-to-CPU readback or additional mesh.

## Verification
NOT RUN. Current execution environment cannot resolve github.com from the
container (git ls-remote failed) and has no Apple Metal device. Tests
are authored but neither compiled nor executed here. No hardware parity,
FPS, visible raster or merged-tree readiness claim.

On a compatible configured BUILD_VOLUME build:
```sh
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_gpu_screen_tests aiverse_macro_gpu_screen_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_gpu_screen(_metal)?$' --output-on-failure
```

## Next
Connect actual LOD0/STRATA frontmost visibility and material sampling to
the meshless evaluator and integrate point/analytic depth/coverage into
Renderer3D. Prefer fused or tiled evaluation; never create a second
Model/mesh or allocate the entire screen point cloud. Current 96/80 byte
records are a reference ABI with bounded batches, not yet a profiled
production memory-bandwidth design. Retain ordinary surface coverage
until the new route is verified. No main merge.
