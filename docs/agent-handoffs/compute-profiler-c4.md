# compute-profiler — stage C4 handoff (runtime call site + host owner)

Branch: claude/project-thread-hippqu. Stage commit: b61a4e46621d9e635301709e1d16390a8b4a06df (on C5 core 354dd73c).

## Done
- `engine/nav/OrcaGpuBatch.h`: synchronous ORCA batch through `GpuOrca` on a compute device (own GPU frame, growing
  dynamic buffers, `GpuComputeScope` timing + transfer bytes). Bit-identical to `orcaAgentLine` + `orcaSolve`.
- `GameCore::setCompute(ctx, device)` (`engine/game/GameCore.h`, `Avoidance.cpp`): `moveAgents` asks the policy for
  `nav.orca` once per tick. GPU path: neighbour entries recorded instead of lines (agents, `0x80000000` = 1/2
  responsibility; static colliders appended as zero-velocity pseudo agents with full responsibility), one batch after
  the loop. Refusal: same lines on the CPU and the twin is marked unavailable. CPU path unchanged; with a profiler the
  `orcaSolve` time is summed into one CPU call per tick. Not simulation state: checksums do not change.
- `engine/compute/ComputeRuntime.h`: host bundle (profiler in monitoring mode, policy, lazily created compute device
  from a host factory, `frame(cpuMs, gpuMs, thermal)`), `parseComputeMode`.
- `apps/client/GameClient`: owns a `ComputeRuntime` (declared before `sim_`), attaches it to the match's GameCore each
  frame and closes the frame with the CPU frame time and `dev.gpuFrameMs()`. Device: headless Vulkan when the render
  backend is Vulkan, Metal on Apple, none on GL. `AIVERSE_COMPUTE=auto|cpu|gpu` (cpu: no device). One stderr line
  `[compute] runtime CPU/GPU selection: compute device ...` at first attach.
- `engine/gfx/vulkan/VkApi.cpp`: a second Vulkan device in one process crashed the first (process-wide entry points
  replaced with the headless device's, swapchain entries null -> `VulkanDevice::endFrame` jumped to 0). Now the first
  device keeps direct driver entries; any later device switches all entries to loader trampolines and never nulls an
  entry. Documented in docs/vulkan.md.
- `apps/twinbench/GlesHeadless.h`: EGL context shared by GLES runners.

## Tests (real, Linux x64 GCC Release, lavapipe / llvmpipe)
- `aiverse_game_orca_gpu_vulkan`, `aiverse_game_orca_gpu_gles`: 96 walkers crossing 24 static colliders, 240 ticks;
  per-tick checksums identical on CPU, GPU (238 GPU batches) and alternating paths (119/119), final f291ba9cd0637b9f.
  Vulkan run keeps a first device rendering after the compute device loaded. Sensitivity check: flipping the
  collider responsibility bit on the GPU path made both runs fail at ticks 38/42 (reverted).
- `aiverse_tests rvo`, `collider`, `sample_games`, `determin`, `golden`: 0 failed.
- `compute_policy` (adds ComputeRuntime cases) OK; `compute_twin_catalog` OK; numeric_mode_debt OK; genre guard OK
  (pre-existing debt only); `twin_bench_vulkan`/`_gles` still bit-identical; `nav_gpu_vulkan` PASS.
- Client smoke under Xvfb (`demos/client-command-controls`, `--map 0 --gfx vulkan`, 300 frames): rc 0 with
  `AIVERSE_COMPUTE=auto` and `gpu` (identical captured frame), before the VkApi fix rc 139.
- NOT RUN: Metal (macOS), Android, Windows; a client match with many moving units on real hardware.

## Next
- C3: Studio Compute Profiler panel + `studio.computeProfile` RPC (live frames, switch log, modes), MCP tool, skill.
- Mac gate via coordinator: Metal twin bench, a Metal runner for the game ORCA check, merged-tree quick gate.
