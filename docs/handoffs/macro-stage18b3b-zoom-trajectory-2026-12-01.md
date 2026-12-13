# MACRO Stage 18B3b — matched zoom trajectory and capture review

Branch: `feature/macro-microgeometry-20261130`; observed parent: `d15273bade4b922f2ee57d6250a8a795bad30c29`.

## User-reported acceptance
User-reported targeted Stage 18B3a Mac run on requested d15273ba: macro_material, macro_renderer_materials_metal and macro_renderer_materials_pooled_metal PASS 3/3, total 2.63 s (CPU 0.89 s, Metal aggregate 1.71 s, pooled 0.42 s). Seven evidence-reader tests OK (0.014 s); catalog validated 310 skills and isolated library mappings. Supplied excerpt omits revision stamp, individual tier/zoom captures and raw JUnit; no Vulkan execution reported.

## Delivered
- Extend the existing real material/STRATA fixture (both Metal allocations,
  shared Vulkan source) with one immutable composite material and fixed
  96x96 viewport, 25 log-spaced positions across 80x zoom and six threshold
  bracket positions. No authored cap changes during the trajectory.
- At each of 31 positions compare native automatic vs full authored
  composite, require exactly one encoded logical material member and three
  ordered tier transitions. Require equal coverage and depth <=2 ULPs.
  HDR per-component error <=0.003 + 1% of larger absolute linear value;
  all samples finite, no averaging away outliers.
- Capture all 31 exact reverse poses and require identical HDR/depth and
  selected tier; no claim about reprojection or untested intermediate frames.
- Actual display PNGs (full/auto/retreat) and metrics.csv with pose, scale,
  selected tier, covered pixels and max HDR/depth/display errors. No fake
  color images, visual pass mark, or performance numbers. Test only relaxes
  full-coverage requirement for far views; all original capture oracles stay.
- Evidence parser requires new trajectory PASS marker. Regression checks
  missing marker; old tests retained.
- Update docs, skill, previous handoff and feature manifest.

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^macro_renderer_materials(_pooled)?_metal$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
```

## Visual evidence
```sh
tar -czf "$BUILD/macro-zoom-review.tar.gz" -C "$BUILD" \
  macro-renderer-materials-metal-captures/zoom-sweep \
  macro-renderer-materials-pooled-metal-captures/zoom-sweep
```
Review PNGs and metrics from a successful run. Upload archive for independent
inspection; do not confuse numeric tolerance with perceptual acceptance.

## Changed paths
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage18b3a-projected-detail-2026-12-01.md`
- `docs/handoffs/macro-stage18b3b-zoom-trajectory-2026-12-01.md`

## Limitations
New source/test integration not compiled or executed here. Fixture threshold
tolerances are chosen diagnostic gates, not measured error or perceptual limits.
Discrete sampled captures with GPU waits, not continuous real-time playback or
timing. No new runtime mode or production rendering change. Full focused
current-revision Metal, physical Vulkan, visual and merge audit remain pending.
release_ready=false; no main merge.

## User-reported clean Metal run — PASS

User-reported clean detached worktree Stage 18B3b run targeting a490db567af5: macro_renderer_materials_metal and macro_renderer_materials_pooled_metal PASS 2/2; 14.04 s wall, 14.01 s aggregate GPU-labelled test time (not GPU execution timing), pooled 4.39 s. The mandatory 31-pose matched zoom and exact retreat oracle is exercised by both successful tests. Pooled automatic STRATA height replay: 4096 encoded samples / 1024 pixels, six draws, 661 changed HDR pixels, 1280 outside preserved; granular parent/leaf: 16384 samples, 455/440 changed, 8192 outside preserved. No replay failures, scratch failures or unsupported cases in supplied excerpt. Archive creation succeeded at $BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean/macro-zoom-review.tar.gz. Exact zoom error maxima, archive bytes/PNGs/CSV, raw JUnit and independently captured revision stamp not supplied. Human visual review, full focused rerun at current code, and Vulkan remain pending.

The original local checkout had an unresolved merge. A separate detached clean worktree was used; no destructive reset or merge resolution was required. The exact revision check was part of the provided fail-fast build script. Do not equate this targeted result with release readiness.

## Archive review — sampled visual parity PASS

Supplied macro-zoom-review.tar.gz inspected, SHA256 760d85d26231b9ffa437e06121c9cf8c2fd41f8d3b64d80854c7cd2bb41b033e. Archive contains exactly 186 expected 96x96 RGBA PNGs and two identical 31-row metrics CSVs. Both modes select tiers 0/1/2/3 for 2/9/7/13 poses, with monotonic transitions at pose indices 2, 11, 18. CSV reports hdr_max_abs=0 and depth_max_ulps=0 at every pose. Independent PNG pixel comparisons: all 93 Dedicated/Pooled corresponding captures identical; each mode auto/full max absolute channel difference 1/255 across 31 pairs; auto/retreat max 1/255 across 31 pairs (one exact PNG pair). Alpha unchanged. All PNG sequences visually inspected through contact sheets; no obvious route-switch pop or coverage loss at the sampled positions, the grain pattern emerges on approach. Near captures show regular spacing, rounded flat-looking grains and low-contrast synthetic yellow material. This is PASS for the sampled fixture's visual parity, NOT a photorealistic sand/material quality signoff, real-time temporal proof, or independent raw HDR/depth verification (raw attachments absent, CSV supplies those metrics). Higher resolution, oblique views and realistic material/light examples remain needed for production appearance review. Vulkan and final regression/merge remain pending.
