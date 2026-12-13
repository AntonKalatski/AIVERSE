---
name: aiverse-compute-profiler
description: See where catalogued compute algorithms run (CPU reference or GPU twin), what they cost and why the automatic CPU/GPU policy switched; wire a new runtime call site through ComputeContext; set modes from Studio or MCP. Not for render-frame GPU profiling.
---

# Compute profiler and runtime CPU/GPU selection

Read `docs/compute-gpu.md` (sections "Twin catalog" to "Runtime owner and wired call sites") first.

## Look at a running match

- Studio: window **Compute Profiler** (Runtime group). Live: compute device, CPU/GPU frame times, the algorithms that
  ran in this match with path, mode, average cost and a bounded capture; Switches: the policy log with reason;
  Coverage: all catalogued algorithms and whether a runtime call site uses the twin.
- MCP: `studio_compute_profile {expectedProject, action:"status"}`. `action:"mode"` with `twin` (catalog id or `*`)
  and `mode` `auto|cpu|gpu`; `action:"capture"` with `frames` 1..600, then `status` until `capture.frames` reaches the
  target; `action:"stop"`. Changing modes needs a controllable local match.
- Standalone client: `AIVERSE_COMPUTE=auto|cpu|gpu` sets the starting mode (`cpu` creates no compute device).
- Twin bench for device priors and parity: `aiverse_twin_bench_{vulkan,gles,metal} [--only id] [--json file]`.

Read GPU numbers honestly: software rasterizers (llvmpipe, lavapipe, SwiftShader) are not performance evidence; GL
backends report no GPU timestamps; GPU host time includes upload, wait and readback of a synchronous call.

## Wire a new runtime call site

1. The algorithm must be a row of `engine/compute/ComputeTwinCatalog.h` with a verified twin (CTest
   `compute_twin_catalog`).
2. The owner gets a `compute::ComputeContext` and a compute device from its host (see `GameCore::setCompute`); never
   a global, never the window render device.
3. Per call: `ctx.choose(twin, {elements, safePoint, feedsSimulation})`. CPU path: time it into
   `profiler->addCall(twin, ComputePath::Cpu, ns)`. GPU path: `GpuComputeScope` around the encode plus
   `addHostTime` for upload/wait/readback; on refusal run the CPU path and `setGpuAvailable(twin, false)`.
4. Bit-exact twins may switch at any call. Tolerance/conservative twins switch only where `safePoint` is true, and
   never for simulation state in the deterministic numeric mode.
5. Prove it: a test that runs the call site on CPU, GPU and alternating paths with identical results (example:
   `tests/compute/GameOrcaGpuCheck.h`, CTests `game_orca_gpu_vulkan`, `game_orca_gpu_gles`), then add the row to the
   call-site table in `docs/compute-gpu.md`.

Several Vulkan devices per process are supported (`docs/vulkan.md`); keep the compute device's lifetime longer than
every owner that holds buffers on it.
