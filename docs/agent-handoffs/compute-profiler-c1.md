# compute-profiler — stage C1 handoff (measurement scopes)

Branch: claude/project-thread-hippqu. Stage commit: 827bb6dec3f4abd2fbb612946cb37b8d3ac75880 (on C0 e7d1323a).

## Done
- `engine/compute/ComputeProfile.h`:
  - `ComputeProfiler`: host-owned capture window (1..600 frames), lock-free per-catalog-row atomics for CPU calls/ns,
    GPU calls / host ns / untimed, transfer bytes; `endFrame(device, index, cpuFrameMs, gpuFrameMs)` closes a frame;
    `resolveGpu(device)` takes finished samples from the device's `GpuScopeTimingRouter` and writes them into the
    frame that issued them (samples finishing before their frame closes wait in `openFrameGpu_`); `totals()`.
  - `ComputeScope` (CPU or GPU host time), `GpuComputeScope<DeviceLike>` (adds a timestamp scope; refused nested
    scopes count as untimed). Idle/null profiler: one pointer test + one relaxed load, no allocation.
- CTest `compute_profile` (`tests/compute/compute_profile_test.cpp`, target `aiverse_compute_profile_test`).
- `docs/compute-gpu.md` "Compute profiler".

## Tests (real, Linux x64 GCC, this commit, build tree /tmp scratch, configure Release/Ninja)
- `ninja aiverse_compute_profile_test && ctest -R "compute_profile|compute_twin_catalog"` -> 2/2 passed.
- Same test under `-fsanitize=thread` (4 worker threads) -> OK, no reports.
- NOT RUN: real GPU timestamp scopes (C2 runs them on lavapipe/llvmpipe; Metal via Mac gate), Mac, Android.

## Next
C2: `TwinBench` + `aiverse_twin_bench` CLI: runs CPU reference and GPU twin on the twins' existing fixtures at
sizes S/M/L, median/p95, parity, JSON; Vulkan + GLES on Linux, Metal runner for the Mac gate.
