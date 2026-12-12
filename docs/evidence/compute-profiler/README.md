# Compute profiler evidence (Linux x64, lavapipe / llvmpipe)

- `game-orca-vulkan-report.json`: `computeReportJson` of the runtime run in CTest `game_orca_gpu_vulkan`
  (`AIVERSE_COMPUTE_REPORT_OUT`): 96 walkers, 240 ticks, Auto then `mode nav.orca gpu` at tick 120, capture of 30
  frames. Software Vulkan: times are not performance evidence.
- `studio-*.png`: the Compute Profiler window (React, Studio UI v1) rendered by Chromium at 760 and 300 px with that
  report as the `studio.computeProfile` answer (native bridge stub in a scratch harness, not committed). Not a capture
  of native Studio: the Linux tree has no WebKitGTK build; Mac/Windows Studio captures are requested from the Mac gate.
