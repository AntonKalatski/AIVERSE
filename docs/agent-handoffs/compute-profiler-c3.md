# compute-profiler — stage C3 handoff (Studio window, RPC, MCP, skill)

Branch: claude/project-thread-hippqu. Stage commit: ee1313f1f3f2c7a6b269c96a2555aaf83c103565 (on C4 handoff 53b03e9f).

## Done
- `engine/compute/ComputeReport.h`: `computeReportJson(runtime|null)` (device, load, 120-frame history, capture, switch
  log, 66 catalogue rows with live/mode/path/gpuAvailable/elements/costs/last/captured) and `applyComputeAction`
  (status, mode twin|* auto|cpu|gpu, capture 1..600, stop).
- `ComputeRuntime`: per-algorithm "ran here" flag, EWMA cost per frame, ring of 120 frames. `ComputePolicy`:
  `lastElements()`, manual switches log the current estimates. `ComputeProfiler::addHostTime`; `OrcaGpuBatch` now
  books upload + wait + readback as GPU host time (before, only the encode was counted, so Auto saw the GPU path as
  almost free).
- RPC `studio.computeProfile` (`StudioHost` -> `StudioGameSurface::computeProfile` -> `HostedClient::computeRuntime()`
  -> `GameClient`), expectedProject guard, typed actions, frames 1..600, mode changes only in a controllable match.
- MCP `studio_compute_profile` (StudioPlayTools, same route); agent history class "runtime"; tool group of panel
  `compute_profiler` in `StudioTools.h`; session test cases in `StudioSessionTests.cpp` (route, frames bound, mode enum).
- Window `compute_profiler` (Runtime group, bottom dock, on demand): Live / Switches / Coverage, Studio UI v1 only.
- Skill `skills/core/aiverse-compute-profiler` (catalog regenerated), docs/compute-gpu.md section.

## Tests (real, Linux x64)
- `npx tsc --noEmit` OK; `vite build` OK; `npm run test:web` all suites 0 failed (test:dock 55 pass; nested-dock
  on-demand list extended with compute_profiler).
- `game_orca_gpu_vulkan` / `_gles`: new ComputeRuntime run (Auto -> mode gpu at tick 120, capture 30) keeps checksums
  identical and the report shows the switch, live row and captured GPU calls; both OK.
- compute_policy, compute_profile OK; skill catalog check, catalog_test, audit --strict OK; check_feature 0 errors.
- `StudioHost.cpp`, `StudioGameSurface.cpp`: GCC `-fsyntax-only` with the client flags OK. NOT built: native Studio
  (no WebKitGTK on this Linux tree), `aiverse_studio_session_tests` (needs the Studio build).
- Screenshots `docs/evidence/compute-profiler/` from a Chromium harness fed with the real report (see README there).
- Added `tests/compute/game_orca_gpu_metal.mm` + CTest `game_orca_gpu_metal` (Metal block); not compiled here.
- NOT RUN: Mac/Windows Studio, Metal, Android.

## Next
- Evidence report, Mac gate request via coordinator (Studio build + session tests + window capture in a match, Metal
  twin bench, game ORCA check on Metal), PR, squash after the user's approval, then the site (C6).
