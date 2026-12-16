# A05s fps30 · 5.0 · Stage 9

Branch `feature/a05s-30fps-dec05`. Stage 8 handoff
`87ff8afd37a39b29c449c90d2088f3921343c6b2`, main `87dc304cd1`
merged at `f806aee407392f2e847cdc183bc1fc49238e68be`.
Plan `3ac0d3c1bb282b5fe01313a13d5aa6f82e7a572b`.
Implementation `acb7d6b3539c20ee2751162af476e284afb16874`.

`apps/client/GameClient.cpp` uses the existing QualityGovernor and current
render area for a reversible triangle hint on gameplay and results.
`engine/view/game/GameView.h` and `GameView.cpp` pass the hint and expose
the active target in existing STRATA diagnostics.
`engine/render/GeometryScene.h`, `GeometryScene.cpp` and
`StrataTriangleBudget.h` preserve the existing triangle feedback and
selection. Explicit environment and authored budgets, including zero,
and authored error thresholds take precedence over adaptive work.
Recovery, manual lock and disabled adaptation release automatic limits.
GPU-TWIN: exempt — scalar view policy without a new geometry algorithm.

The seven QualityGovernor cases from `tests/tests_view.cpp` passed
263 checks in an isolated Mac harness, including 128000 → 265421 →
unlimited recovery, authored targets and lock. All six focused Mac
STRATA CTests passed (seams, source seams, auto selection, cooked,
view and portable). Catalog check and strict aiverse-strata audit passed.
Global strict skill audit reported one pre-existing missing GENESIS link
to `plugins/genesis/src/` on the merged base, outside this work.
`tools/perf/a05s_fps30.py` adds `--extended` for ordinary recooked
tests and parses triangleTarget in tracing. All 29 tests in
`tests/perf/a05s_fps30_test.py` passed, including numeric replay.
Report `docs/evidence/a05s-fps30-stage9.json`.

Android ARM64 Release (-O2, NDEBUG), Galaxy A05s, same test-only
0.1.0.6 (60001) DEX and recooked RPAK. Ordinary sphere
minima 50.6 GLES and 40.7 Vulkan. Extended minima 50.5 GLES and 40.7
Vulkan over 16 scored five-second windows each after two warmup windows.
Both held the reduced rung, so upshift was tested in the CPU harness.
Explicit 100000 on GLES remained selected and drew 85338 triangles.
Explicit zero at 800×360 restored 679520 triangles and the previous 17.3
minimum. Both overrides missed 30 fps and are comparison-only.
The two automatic traces agreed on 20 instances, 20 draws/frame, four
fresh hierarchies, no fallback, 117594 STRATA triangles, 115726 camera
triangles and 116446 shadow triangles per frame. These counters and
seam checks give indirect evidence only. No screenshots or pixel-level
parity test. Removed only the hash-verified temporary APK after the runs.
Confirmed all 17 temporary arguments clear at exit.

`docs/a05s-fps30.md` and `docs/evidence/a05s-fps30-stage9-device.json`
contain the commands and eight measurements. `docs/devlog/systems.json`,
regenerated `docs/devlog/live/site.json` and `docs/features/a05s-30fps.json`
remain in progress. Next check the full scene matrix, especially prior
Vulkan skirmish and cold castle misses. Full integrated Mac, CI, push,
publication and main integration were outside this stage.

## Catalog correction

Commit `7eb1719d1b0fe4da0357eb10522da4891bf264e3` updates
`engine/compute/ComputeTwinCatalog.h` and `docs/features/a05s-30fps.json`.
The guard identified the missing registration for the scalar per-view
policy in `engine/render/StrataTriangleBudget.h`. Added the existing
exemption as `render.strata_triangle_budget`.
`python3 tools/compute/check_twin_catalog.py` now passes with 205
algorithms, 90 exemptions and 39 support headers. Structural manifest
check passed. No rebuild or device access in this correction.
Next run the same guard on the integration tree.
