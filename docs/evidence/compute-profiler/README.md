# Compute profiler evidence (Linux x64, lavapipe / llvmpipe)

- `game-orca-vulkan-report.json`: `computeReportJson` of the runtime run in CTest `game_orca_gpu_vulkan`
  (`AIVERSE_COMPUTE_REPORT_OUT`): 96 walkers, 240 ticks, Auto then `mode nav.orca gpu` at tick 120, capture of 30
  frames. Software Vulkan: times are not performance evidence.
- `studio-*.png`: the Compute Profiler window (React, Studio UI v1) rendered by Chromium at 760 and 300 px with that
  report as the `studio.computeProfile` answer (native bridge stub in a scratch harness, not committed). Not a capture
  of native Studio: the Linux tree has no WebKitGTK build; Mac/Windows Studio captures are requested from the Mac gate.

## Metal on macOS, arm64

The [worked example](../../../examples/compute/README.md) reads the two reports below. Tested feature source 9a64e54cd15244da78b59a73939c79c97a8347e7 on Apple M3 Ultra.

- `metal-bench.json` contains three repetitions per size, two sizes for each of four algorithms, all eight bit-identical. Use the measured wall time and readback for a synchronous caller. Timing varies with device load. For example ORCA at 4,096 agents was slower on the GPU path, while the largest measured ORCA batch was close to break-even.
- `game-orca-metal-report.json` captures the actual 240-tick game fixture with 96 walkers. It switched to GPU at frame 120, then captured 30 calls in 30 frames. The 130.22 ms host total includes submission and waiting. No GPU timeline values were available in this runtime capture.
- `metal-live.png`, `metal-switches.png` and `metal-coverage.png` show the Studio panel rendered by Chromium with the recorded native status response. The harness checked tab navigation, switch destination and 205 catalog entries. The standalone StudioSession contract test separately exercised the typed MCP route and rejection of invalid options. The full packaged Studio game window was not captured.
