# compute-profiler — stage C5 core handoff (load-adaptive CPU/GPU policy)

Branch: claude/project-thread-hippqu. Stage commit: 354dd73cee7f22a08153f5f0b626c79c40be1e18 (on C2 cf469ee1).
Order change: the policy core lands before C3 (Studio) and C4 (call sites), so the panel and the call sites are
built once against the final API. User requirement (2026-12-12 10:11): Auto chooses CPU/GPU at runtime by device load.

## Done
- `engine/compute/ComputePolicy.h`: `ComputeMode` Auto/Cpu/Gpu per algorithm; `setGpuAvailable` (default CPU until
  the host confirms a twin runs); `seed` from the twin bench; `choose(twin, ComputeCall{elements, safePoint,
  feedsSimulation})` (thread-safe); `endFrame(profiler, ComputeLoad{cpuFrameMs, gpuFrameMs, budgetMs,
  thermalThrottled})`; `switches()` log of 64 with reason (mode, gpu-unavailable, gpu-bound, cpu-bound, faster,
  probe, probe-done, thermal); `ComputeContext {profiler, policy}` for call sites.
- Auto model: remove the algorithm's current share from measured CPU/GPU frame times, keep the path with the smaller
  `max(cpu, gpu)`. Gain > max(0.25 ms, 5 % of the algorithm's CPU+GPU cost) for 8 frames, dwell 60 frames; probe the
  unmeasured path of a bit-exact twin for one frame every 600 frames. Thermal: GPU cost x1.5.
- Safety: bit-exact switches at the next call; tolerance/conservative only at `safePoint`; non-bit-exact +
  `feedsSimulation` + deterministic mode -> CPU always.
- `ComputeProfiler` monitoring mode (`setMonitoring`, `lastFrame`, `takeGpuSamples`) and frame ids that keep GPU
  samples attributed with or without a capture. `endFrame(device, ...)` constrained to non-arithmetic devices.

## Tests (real, Linux x64 GCC Release)
- `ctest -R "compute_|twin_bench"`: compute_profile, compute_policy, compute_twin_catalog, twin_bench_vulkan,
  twin_bench_gles passed (the other matches are unbuilt targets of other features).
- compute_policy also under `-fsanitize=address,undefined` -> OK.
- NOT RUN: Mac, Android, a real game frame loop (C4).

## Open points
- Cost per element uses the last reported call size per algorithm; algorithms called with very different sizes in
  one frame get an averaged estimate. Fine for the first call sites; revisit if C4 finds such a site.

## Next
C4: wire call sites through `ComputeContext` (first: NAV ORCA and map-grid batches, SPATIUM query paths that have a
GPU twin, grid fields), host ownership in the game runtime + Studio game surface, then C3 (panel, RPC, MCP, skill).
