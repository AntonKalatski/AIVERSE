# quality-governor-absolute-materials — stage 2 handoff (issue #312)

Branch: feature/issue312-dec05
Stage 1 commits: 82d0e5c4097c5f65b64b17da569014feed482c2d (code), f81e32869 (handoff)
Stage 2 code commit: 38483e3922fc2f27cf6d8937c0b36ee6099236eb

## Stage 1 result (owner's Mac, macOS, Release, Ninja; tested HEAD f81e32869)

- `aiverse_tests` built; `aiverse_tests lighting_quality_governor` (runs both governor tests):
  `[ OK ] lighting_quality_governor`, `[ OK ] lighting_quality_governor_absolute_materials`, `31 checks, 0 failed`.
- `aiverse_client` built (GameClient.cpp and ClientUi.cpp compiled; only existing warnings from
  `engine/fx/SpectraSceneVolumetricParticles.h`).
- `ctest -R ^aiverse_tests$`: aborted (libc++abi terminating) right after
  `[ OK ] mesh_builder_upload_releases_unpublished_vertex_buffer_on_index_failure`, i.e. in
  `terrain_map_water_authored_level_is_atomic_and_clears_on_switch`, the known main failure (fix pending on another
  branch). Not caused by this branch; both governor tests had already passed in that run as well.

## Stage 2 change: decision 1 revised to a 30 fps floor

Owner requirement relayed by MAIN: every scene must run at least 30 fps on the Galaxy A05s (Adreno 610). The 50 ms
bound of stage 1 would leave a 25 fps device alone, so the absolute bound is now a minimum frame rate:

- `QualityGovernor::setMinFps(float)` (default `kDefaultMinFps` = 30, kept across `reset()`, 0 = absolute bound off,
  clamped to 0..120), `minFps()`, `absoluteSlowMs()` = 1000 / fps x `kFrameJitter` (1.1) = 36.7 ms at 30 fps.
  `kAbsoluteSlowMs` from stage 1 is removed (never in main). Env `AIVERSE_ADAPTIVE_MIN_FPS=<fps>` overrides for tests.
- A steady 30 fps display cap (33.3 ms) and 35 ms never step; 40 ms (25 fps) steps to the floor (3 steps from medium
  tiers); with `setMinFps(20)` a steady 45 ms is left alone; with `setMinFps(0)` 68 ms never steps (old behaviour).
- Limit: the governor only owns shadows, lights and materials. A device that starts on the floor tiers (the weak-GPU
  list, which includes Adreno 610, starts on low materials) has nothing left to give; 30 fps there needs other rungs
  (render scale, scene budgets) owned elsewhere. The A05s performance work should reuse this governor (e.g. add rungs
  through it) rather than a second governor.

Expected values were cross-checked with the line-by-line Python model of `update()`.

## Verification of stage 2

Mac job queued (`aiverse_tests` + `aiverse_tests lighting_quality_governor` + `aiverse_client`). NOT RUN at the time of
this handoff. Structural checks: see the PR comment / final report.

## Device steps (B) — update to stage 1

Same as the initial handoff, plus: on the A05s and Galaxy S7 record the start tiers and the median fps with default
settings; expect `[quality] down` lines whenever a match stays under 30 fps for about 8 s, until the floor tiers.
`AIVERSE_ADAPTIVE_MIN_FPS=0` reproduces the old relative-only behaviour for an A/B run.

## Next

Mac result of stage 2; device runs; evidence report; integration request.

## Stage 2 result (owner's Mac, tested HEAD 12e875890 = stage 2 + main merge)

- `aiverse_tests lighting_quality_governor`: `[ OK ] lighting_quality_governor`,
  `[ OK ] lighting_quality_governor_absolute_materials`, `35 checks, 0 failed`.
- `aiverse_client` built.
- Full `ctest -R ^aiverse_tests$`: aborted after `mesh_builder_upload_releases_unpublished_vertex_buffer_on_index_failure`
  (the known main abort in `terrain_map_water_authored_level_is_atomic_and_clears_on_switch`, fixed on main by
  0978cac6f); both governor tests had passed earlier in the same run.
- Then merged origin/main (with that fix) into the branch; a full `aiverse_tests` re-run on the merged tree is queued.

## Merged-tree result (owner's Mac, tested HEAD 079d5e56f = branch + main with 0978cac6f)

- `aiverse_tests lighting_quality_governor`: both governor tests `[ OK ]`, `35 checks, 0 failed`.
- `aiverse_client` built.
- `ctest -R ^aiverse_tests$`: `100% tests passed, 0 tests failed out of 1`. Job RESULT 0.
- Still open (B): device fps runs listed above and in the initial handoff.
