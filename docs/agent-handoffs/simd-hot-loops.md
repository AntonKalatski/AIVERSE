# simd-hot-loops — stage 1 handoff (SIMD layer, first kernels, agent rule)

Branch: claude/project-thread-wyewek. Stage commits: 3a5278c7 (layer, kernels, rule), 56736de668 (parity runner,
measurements, manifest), 48fd50201f (parity evidence). Owner: compute (engine/core/simd), with SPATIUM and aiverselib grid
kernels. Roadmap compute/simd-hot-loops, target 5.1.0, stays in-progress (stage 2 next). Details: docs/simd.md.

## What changed
- engine/core/simd/Simd.h, StrictFp.h: the one SIMD detection layer (SSE2; AVX2 via target attribute and
  CPU+OS check at run time; NEON; WASM SIMD128; scalar). `SimdBackend`, `simdResolve`, env cap `AIVERSE_SIMD`.
  Lives in engine/core because engine/ never includes libraries/.
- engine/spatial/SpatialSimd.h: `spatialQueryFlags` / `spatialQueryCollect`, 4 boxes per step (8 with AVX2),
  bit for bit `gpuQueryVisible` / `validGpuBounds` including NaN/inf/inverted bounds and the conservative frustum
  margin. TemporalVisibilityCpu full refresh uses it. SpatialPredicates.h `planeRejectsAabb` now evaluates without FMA
  contraction (no change on x86; on Apple/Android clang it may differ from before by the last bit of the margin,
  which is what the SIMD path reproduces).
- libraries/include/aiverselib/algorithms/GridSimd.h: interior rows of `gridPropagate` and `gridMorphology`
  (dilate/erode, 4/8 neighbours); borders and the Scalar backend keep the per-neighbour reference.
- Rule: AGENTS.md bullet, architecture-common.md section "SIMD path for every computational CPU loop (owner rule,
  2026-12-16)" (contracts index baseline), skill skills/core/aiverse-simd (catalog regenerated), new-feature skill.
- CMake: `AIVERSE_WEB_SIMD` (ON) adds -msimd128 to web compile and link; CTest `simd_spatial_query`, `simd_grid`,
  `simd_bench` (label SIMD). tools/simd/run_parity.sh runs the parity tests on every reachable backend.

## Evidence (cloud container, 2026-12-16)
- docs/evidence/simd-hot-loops-parity.json: run_parity.sh bench, PASS on x86-64 GCC 13 and Clang 18 (scalar, SSE2,
  AVX2), AArch64 GCC 13 and Clang 18 under qemu-aarch64 (NEON), Emscripten 6.0.13 with and without -msimd128 under
  node 24 (WASM128 and scalar).
- docs/evidence/simd-hot-loops-ctest.json: CTest SIMD/SPATIUM/NAV 79/79 and aiverse_library_tests + library_noise 2/2
  (RelWithDebInfo, GCC 13).
- Timings (docs/simd.md table, shared VM, ±30%): SPATIUM 6-plane frustum scan of 65,536 boxes 2,725 µs -> 458 µs
  AVX2 (5.9x), 938 µs SSE2 (2.9x), WASM 5.7x; AABB scan 2.9x AVX2; gridPropagate 512x512x16 9-37x; dilate ~21x.
- Headless (RelWithDebInfo): skirmish, wildfire, planets, fourages seed 7 give the same checksum with
  AIVERSE_SIMD=scalar and auto (9dd61ddbccacd5cb, 4264c576bcccd81b, 33f1df146b9b56f3, 3467887acbf2fe95).
- Web: full Release build of aiverse_client with -msimd128 (966 steps, exit 0; index.wasm 15,645,175 B, 57,910
  SIMD instructions); tools/web/smoke.mjs --ready "first menu frame" cold 4.37 s, repeat 4.01 s, 0 errors.
- Feature gate: check_feature.py --ready simd-hot-loops 0 errors. audit_compliance --base origin/main: the only errors
  are the pre-existing not_run checks of docs/features/spatium-adaptive-queries.json (its note was updated because
  SpatialSimd.h / SpatialPredicates.h / TemporalVisibilityTypes.h are its tracked API).
- Guards: check_layers OK, ecs_only no new debt, numeric mode OK, skills catalog check OK, contracts 0 errors.
- Profile (perf on aiverse_headless): ~45% of simulation time is grid A* (SearchFrontier::pop, MapGrid::canStep,
  MapGrid::passable, MapGrid::stepPath; planets astarSphere/canMoveDir). Not touched in this stage.

## Not run / limits
- Mac (NEON native, Apple clang) and Android arm64 runs: NOT RUN here; requested through the coordinator after
  landing (merged-tree Mac quick gate). NEON timings NOT RUN (qemu timings are not meaningful).
- Web wasm size with SIMD off vs on from the same tree: NOT RUN (only the ON build was made).
- NoiseSimd.h keeps its own SSE2/AVX2/NEON dispatch (pre-rule); WASM path and move to the shared layer: open debt.

## Next (stage 2)
Per-cell 8-direction step masks for grid A*, built with vector rows (passable + level/ramp rule + no corner cutting),
cached per layer and invalidated on every grid edit (writers outside MapGrid such as Settlers, MechWorld, Dungeon must
invalidate explicitly), with a parity test mask == canStep on random maps and equal match checksums. Then
visionFlatFast, game GridFields diffusion (integer, lockstep) and NoiseSimd WASM.
