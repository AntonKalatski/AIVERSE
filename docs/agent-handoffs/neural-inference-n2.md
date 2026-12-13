# neural-inference — N2 handoff (GPU twins)

Branch: claude/project-thread-xz5vd8. Tested SHA: 5336067c.

## What changed
- `engine/neural/GpuNeural.h`: GPU twin of every kernel kind of NeuralOps.h, one body each for Vulkan / GLES 3.1 / Metal via
  `spatial::gpuKernelSource`; operands in W (constants) and A (arena) like the CPU StepMemory; `head.z` base index so steps
  above `kMaxGpuQueryEntries` threads run as several dispatches (`splitThreads`, covered by the fixture with 97).
  `GpuNeuralRunner` uploads W once, keeps A on the GPU, reads back the arena prefix (planner places graph outputs first).
- `NeuralSession`: `SessionOptions::backend` (Cpu / Gpu / Auto) + `device`; `run()` opens its own frame and waits;
  `encodeGpu()` / `fetchGpu()` for a frame the caller owns; `runCpu()` always available. Auto falls back to CPU when the
  device cannot build the kernels.
- CPU reference changes shared with the GPU: max/min initial values are ±FLT_MAX (no infinities, Metal fast-math safe);
  GRU without linear_before_reset runs a reset phase first (scratch r ⊙ h_prev) instead of O(H²) recompute per unit.
- Catalog rows `neural.gemm|conv|pointwise|reduce|layout|recurrent` (Tolerance) in engine/compute/ComputeTwinCatalog.h;
  docs/compute-gpu.md section; docs/neural.md status and accuracy.
- Fixture `tests/render/compute_gpu_neural_fixture.h` (models built in code, every kernel kind and mode) wired into
  compute_gpu_vulkan / gles / metal (they now link aiverse_neural).

## Tests (real, this container)
- `compute_gpu_vulkan` (lavapipe, Mesa 25.2.8): all twins PASS; neural max error 4.8e-7. Report docs/evidence/neural-inference-n2-vulkan.json.
- `compute_gpu_gles` (llvmpipe, EGL surfaceless): all twins PASS; neural max error 4.8e-7. Report docs/evidence/neural-inference-n2-gles.json.
- `neural_tests` (CPU vs onnxruntime): PASS. Report docs/evidence/neural-inference-n2-cpu.json.
- `compute_twin_catalog`: OK, 89 algorithms.
- Metal: NOT RUN (needs the Mac thread). Android GLES/Vulkan: NOT RUN.

## Next
N3: integer path (int8 weights, int32 accumulation, requantize) with a bit-exact twin for the deterministic numeric mode;
quantizer with calibration. Then N4 ECS policies.
