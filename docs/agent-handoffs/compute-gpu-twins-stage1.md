# compute-gpu-twins — Stage 1 handoff (integer noise)

Owner: ecs. Branch `claude/project-thread-5ds60o`, stage commit 51b65a8283ab8bd61686e39c51f6e48c6659479c.

Done:
- `libraries/include/aiverselib/algorithms/GpuNoise.h`: GPU twin of every `Noise.h` kernel (value, gradient,
  simplex, simplex skew, fractal in all bases/modes, domain warp, cellular, curl, vector). int64 as uvec2 with
  32-bit integer operations only (wrapping multiply, truncating long division, power-of-two division by shifts,
  arithmetic shift for noiseFloor). Options validated on the CPU with the NoiseBatch rules.
- Runners `compute_gpu_vulkan` (links only `aiverse_gfx_vulkan`), `compute_gpu_gles` (GfxGL.cpp + EGL),
  `compute_gpu_metal` (option `AIVERSE_SPATIUM_METAL_GPU_TESTS`); fixture `tests/render/compute_gpu_noise_fixture.h`.
- Docs `docs/compute-gpu.md`, skill `aiverse-noise`, catalog `noise` 0.7.0, roadmap `ecs/compute-gpu-twins`
  in progress.
- Duplicate check: `engine/game/gen/GenNoise` (32-bit seed hash) and `engine/systems/voxelgen` value noise use
  different hashes from `Noise.h`; merging would change generated maps and worlds, so each gets its own twin
  (GenNoise in stage 4).

Tests (real, on the stage commit):
- `docs/evidence/compute-gpu-twins-s1-vulkan.json` — lavapipe: 79872 points, 55449 valid, all bit-identical.
- `docs/evidence/compute-gpu-twins-s1-gles.json` — llvmpipe GLES 3.1: same.
- NOT RUN: Metal (`compute_gpu_metal`), Android, Mac quick gate (requested from the coordinator before main).

Next: stage 2, grid fields (`GridFields.h` EDT, `gridPropagate`, `GridVolume.h`, `GridWatershed.h`).
