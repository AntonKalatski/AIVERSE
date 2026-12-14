# webgpu-render-tier W6b-W6d handoff (2026-12-14)

Branch `claude/project-thread-ewbez9`. Roadmap item `webgpu-render-tier` (target 4.2.0) stays `in-progress`.

## Stages
- W6b `a2b7478633`: compute GI drawn in the browser, `tests/webgpu/webgpu_gi_app.cpp` (`aiverse_webgpu_gi`,
  `webgpu-gi.html?gi=gpu|cpu|off`). SwiftShader: green wall off 46 / gpu 123.9 / cpu 124.0; GPU vs CPU frame
  max 1/255, PSNR 84 dB. Evidence `docs/evidence/webgpu-render-tier/gi-*.jpg`.
- W6c `dc15e99ef9`: GPU-authored model draws on WebGPU (opt-in `AIVERSE_GPU_AUTHORED_DRAWS=1`):
  `webgpu-gi.html?boxes=48&gpudraws=1` 32/32 GPU draws, frame identical to CPU-submitted (max diff 0).
- W6d `c7d41b5f76`: rules `movement.avoidanceTiming "pipelined"`, async ORCA twin (`GameCore::setAsyncCompute`,
  `submitAsyncCompute`, `OrcaGpuBatch::submit`). `aiverse_game_orca_gpu_vulkan` on lavapipe: pipelined CPU / async
  (237/238 from GPU) / gaps (189 GPU, 48 CPU) / save+load runs, all checksums identical; default sync runs unchanged.
  `aiverse_tests` 279864 checks, 0 failed. `aiverse_client` builds.

## Failed / open
- Browser ORCA: `webgpu-orca.html` and `compute-gpu-web.html?only=orca` hang the SwiftShader GPU process (~7 min,
  then "GPU process exited unexpectedly"), even with 4 walkers. Kernel loops look bounded; cause unknown (shader
  compile or a WGSL semantics difference). Needs Chrome on a real GPU (Mac / Android). GameClient keeps async
  opt-in (`AIVERSE_ASYNC_COMPUTE=1`).
- Save version 16 is also used by the fog-of-war branch: whichever lands second renumbers.
- Not run: Mac/Metal, real-GPU browsers, Hi-Z (W6e) and VSM (W6f) on WebGPU.

## Next
W6e Hi-Z on WebGPU (`GpuTwoPassOcclusion` gated to Metal/Vulkan; needs PRISMA offscreen main pass in the test page),
W6f VSM on WebGPU.
