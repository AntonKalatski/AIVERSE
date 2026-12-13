# voice-chat — V5 handoff (GPU twin voice.denoise, budget)

Branch `claude/project-thread-lou7fx`, stage commit `2412ab59` (full SHA in `docs/evidence/voice-chat-v5-2412ab59.json`).

## What changed
- `engine/voice/GpuDenoise.h`: GPU twin of `denoiseBinUpdate()` (one shader body for Vulkan, GLES 3.1 and Metal through
  `engine/spatial/GpuComputeKernel.h`). One thread per (stream, bin) runs a batch of hops in order, state `GpuDenoiseState`
  (noise, smoothed, prevGain, prevGamma) read and written; |X|^2 in, gains out, FFTs stay with the caller. The floor gain
  `10^(-strengthDb/20)` is computed on the host with the CPU's float pow; the kernel uses only + * / min max.
  `gpuDenoiseParams` rejects what the CPU would not accept. CPU reference with the same layout: `denoiseBatchReference`.
  Header-only: `aiverse_voice` does not link gfx; users of the twin include it.
- Catalog: `voice.denoise` (Tolerance) in `engine/compute/ComputeTwinCatalog.h` (85 algorithms).
- `tests/render/compute_gpu_voice_fixture.h` in the shared compute GPU tests (Vulkan, GLES, Metal executables now also
  compile `engine/voice/VoiceDsp.cpp`). Cases: 64 streams x 513 bins x 64 hops, strong 40 dB / fast rise, single hop;
  random start states, exponential noise, speech bursts, digital silence and clipping bins.
- `tests/voice/voice_core_test.cpp` `testBudget`: CPU per frame and heap allocations after warm-up (global operator new
  counter), fails above 4 ms (send) / 2 ms (remote speaker) or on any allocation in the send chain.

## Measured (real, Linux x86_64 gcc Release, container CPU)
- Twin: max gain error 0, max relative state error 0 on lavapipe Vulkan and on Mesa llvmpipe GLES (bound 1e-4 / 1e-3).
- Budget: own chain (HPF + denoise + VAD + AGC + Opus encode) 211 us per 20 ms frame (1.06%), 0 allocations;
  remote speaker (jitter buffer + Opus decode) 15 us (0.07%), 0 allocations.
- `check_twin_catalog.py` OK (85), `aiverse_compute_profile_test` OK.
Evidence `docs/evidence/voice-chat-v5-2412ab59.json` (exit 0).
Container note: GLES needed `apt-get install libgles-dev libegl-dev libegl-mesa0 libgl1-mesa-dri` and `EGL_PLATFORM=surfaceless`.
Not run: Metal (`compute_gpu_metal`, Mac), real Android/iOS GPU drivers, Mac quick gate.

## Next
V6 — voice tokens from the online backend, party/lobby voice, standalone relay, Lua API.
