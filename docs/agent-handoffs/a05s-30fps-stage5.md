# A05s 30 FPS · stage 5 · 5.0 in progress

## 2026-12-16 · plan

Branch feature/a05s-30fps-dec05 at 554b6c6797b294ca211c837e7b433fb78a55e4bd.
Merge 93d765e97519799bcbf91e72ce12e367ab13b4e0 matched main 5e16bb0805.
Stage 4 already landed there. No change to the runtime behavior of the renderer. The arm64 GLES-only
strict syntax check exposed an unused Vulkan helper. Match its declaration
to the existing call-site guard and rerun both NDK configurations.
Recheck the installed test scenes on both APIs, retaining only numeric
PerfLog data after two warmup windows. No log clearing, capture, installation,
unlocking or changes to rendering defaults. Register a repeatable, test-only
device driver and distinguish installed APK measurements from the current
source revision. Existing checks and historical rule in a05s-30fps-initial.md.
Tests NOT RUN for this stage. See docs/features/a05s-30fps.json for paths.

## 2026-12-16 · measurement handoff

- Stage 5 code and numeric baseline at `38320315a738516710205b2888ee4f19f7fc4640`.
  Plan `6b88f6ed2274e4150a95fe62213b57c870defe88`. Branch and sync above.
- Tool `tools/perf/a05s_fps30.py`, offline tests `tests/perf/a05s_fps30_test.py`,
  CTest registration `perf_a05s_fps30` in `CMakeLists.txt`.
  Usage and table in `docs/a05s-fps30.md`. Only measured steady windows and
  public metadata in `docs/evidence/a05s-fps30-baseline.json`.
  `docs/devlog/systems.json` and generated `docs/devlog/live/site.json`
  keep 5.0 in progress. No publication.
- Measured Galaxy A05s, 0.1.0 code 1. December 6 installed castle and
  skirmish builds. Four archived castle runs and two repeats passed the
  steady threshold, slowest five seconds 51.4 GLES / 39.2 Vulkan.
  Skirmish 59.8 / 59.8, first map frame 2741.0 / 3122.9 ms.
  Separate castle diagnostic GLES failed at 11.3 fps, p99 1806.16 ms.
  November 22 spheres failed on both APIs, worst 9.8 / 9.3 fps and
  p99 105.85 / 112.44 ms. These are installed APKs of unverified source
  revision. STRATA requested on castle and spheres, activation unverified.
  First trial timed out waiting for a summary. Repeated with a seven-window
  stop and warmup exclusion. All 17 properties empty and all test processes
  stopped after live trials. No log clearing, capture or app replacement.
- `engine/platform/android/PlatformAndroid.cpp` wraps the Vulkan-only helper
  with its caller's guard. Before this change strict GLES-only syntax failed
  with unused function. After it, NDK 27.0.12077973 arm64 Android API 26
  Clang C++20 with -Wall -Wextra -Werror -fsyntax-only passed both
  with and without AIVERSE_WITH_VULKAN=1 on the stage commit.
- `python3 tests/perf/a05s_fps30_test.py -v` passed 12/12 including replay
  of all 11 records, interruption recovery and refusal to take over.
  Report `docs/evidence/a05s-fps30-stage5.json` and its log.
  `python3 tools/site/build.py feed`, structural feature validation
  and `git diff --cached --check` passed. No CTest or full Mac run here.
- Next: use a verified current APK. Existing arm64 objects alone were
  2057 MB, exceeding this run's 1800 MB budget. Confirm scene and STRATA
  activation, profile spheres, repeat the diagnostic stall, verify ST-5
  separately and run the complete 03/04/05/08 matrix. Keep the feature
  open pending runtime, platform and publishing gates.
