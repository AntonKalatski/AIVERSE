# compute-gpu-twins — Stage 8 handoff (GPU lightmap baker)

Owner: lighting (engine/bake). Branch `claude/project-thread-5ds60o`, stage commit
34a18e9b305774ca7f37513437280de72bd75c61.

- `engine/bake/Baker.cpp` / `BakeScene.h` / `BakerInternal.h`: `bakeLightingWith(scene, settings, out, error,
  progress, stats, BakeIntegrator)`; `bakeLighting` = no integrator (CPU output unchanged). `SceneRT::geometry` keeps
  the BVH triangles for upload; `BakeTexel` / `BakePageResult` are the per-page hand-over.
- `engine/bake/GpuBaker.h` `GpuLightBaker` / `bakeLightingGpu`: per-texel integration (paths, bounces, sun / light
  shadow rays, sun mask, AO, directional moments) on Vulkan / GLES 3.1 / Metal, same PCG32 streams and R2 pattern,
  traversal over `spatial::FloatBoxHierarchy` (read-only use of SPATIUM). Seven buffers; chunked submits
  (2^21 paths). `GPU-TWIN: exempt — baked output, not sim state; tolerance-verified` (user decision 2026-12-12;
  reason in docs/agents/lighting.md, docs/compute-gpu.md, docs/lightbake.md).
- Tests: `tests/bake/bake_gpu_fixture.h`, runners `bake_gpu_vulkan` / `bake_gpu_gles` / `bake_gpu_metal` (CMake).
  Tolerance: decoded PSNR >= 40 dB, mean abs <= 0.5 % of peak, mask <= 1/255.

Tests (real): docs/evidence/compute-gpu-twins-s8-vulkan.json, compute-gpu-twins-s8-gles.json PASS. Three cases
(shadowmask; subtractive + directional + denoise; AO 3 bounces), 2743 texels: worst 47.1 dB, mean abs <= 0.15 % of
peak, mask <= 0.15/255. Negative check: scaling GPU indirect by 0.7 fails. `aiverse_bake_tests` 178 checks, 0 failed.
NOT RUN: Metal (runner never compiled), Android, Mac quick gate.

Next: stage 9, CPU parity check for the GPU cloth path.
