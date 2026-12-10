# SPATIUM — stage 18 terrain selection and remaining exclusion masks

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: adbd07b362e670d260e6aa642544b77380b767e3.
Implementation: 82ef517fe54befaee7dd80bfe9f31300435e3f69.
Native ForestScene regression: c7b3be9a5a7671b11d599b78739904cea610aae3.
Code, tests, catalog, skills and manifest tip before this handoff: a8effccee23086290fb2522bd1d07f9f6edf51cf.

## Delivered
- engine/spatial/OrderedCellMap.h: generic borrowed map traversal of half-open integer rectangles; local cell enumeration or bounded scan over stored X interval, lexicographic X/Z order on both paths. No new cache, allocations by visitor itself or owner writes. Callback must not mutate map.
- engine/world/TerraWeaveExclusions.h: road, water and footprint candidates use BudgetedPointBuckets<2> with 6400 cm cells, 256 postings per shape and 4M postings per category. Together with buildings, aggregate maximum is 16M local postings; global list remains proportional to authored shapes. One-centimetre expanded bounds at supported coordinates, exact old road/polygon predicates unchanged. Zero-length polygon edges use explicit unconditional global fallback to preserve the legacy predicate (which can return true everywhere). This is a compatibility decision, not a fix for invalid polygon authoring. Owner must discard a partially built mask after allocation failure.
- engine/world/TerraWeaveForestScene.h: nearestTreeAt and treesInRect use shared ordered resident cell traversal and existing recruitedByChunk_ for local regions. Local recruited candidates sorted by original ForestTreeIdentity before exact filtering; wide region keeps original full ordered scan. Existing tie rules, result order and budgets, presentation filtering and snapshot lifecycle unchanged. Local temporary ID vector bounded by 65536 recruits. No new persistent state or duplicate index.
- tests/libraries/spatium_terrain_selection.cpp and CMake target aiverse_spatium_terrain_selection_tests / spatium_terrain_selection_parity: legacy road/polygon predicate comparison, concave/degenerate/large/zero-width masks, endpoint cases and copy behavior; ordered cell traversal vs full scan at small/large ranges and extreme endpoints.
- tests/terraweave_forest_scene_test.cpp: authored native regression for local/large recruited regions outside resident patches, nearest tie, half-open boundary, result budget, hide/restore and replacement. Native test not run.
- Spatial package version 0.14.0, shared/terrain skills, feature manifest, API policy and migration ledger updated.

## Actual verification
Reconstructed five exact repository files, verified git hash-object equality:
- engine/spatial/OrderedCellMap.h 7eb57ba542969367297a2202489979ba2071b06f
- engine/spatial/BudgetedPointBuckets.h f83a638d9adb50ca9300a8e45f953785165615a1
- engine/spatial/IntegerCellRange.h e8f0b6a44ce6035918378e511712b570d5f48bef
- engine/world/TerraWeaveExclusions.h ef96eb5225c3ba0f466c18cf879ffc57386cc005
- tests/libraries/spatium_terrain_selection.cpp a7c3f79079d33207b58e45537daeffd1e49f5620

Dependency engine/world/TerraWeave.h was NOT reconstructed in full: the isolated compilation uses only the extracted RectCm definition and kWorldLimitCm from the actual header (unchanged source blob 3bed8346433eac0a61c706531df0c24d442a5007). The mask and shared headers themselves are exact; the dependency subset is not a full native integration test.
Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_terrain_selection.cpp; clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I.; and GCC -mlong-double-64 with strict optimized flags. All four executions returned zero:
`SPATIUM terrain selection PASS masks=52350 cellQueries=4000`.
No sanitizer report. The 64-bit long-double mode is a local compiler configuration, not Apple Silicon acceptance. These comparisons do not prove all possible floating-point edge cases or test the actual native ForestScene class.

## Blockers / limitations
git ls-remote still failed DNS resolution of github.com in the build environment. Full checkout, full CTest, actual ForestScene compilation and regression, async/physics/planet/GPU acceptance, full catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. Main advanced independently: at catalog/policy tip branch was 234 ahead and 23 behind; reconcile concurrent changes before integration. No force push, no main merge. No measured latency/peak memory improvement. Specialized terrain/planet indices and full source inventory remain outstanding, despite completing this batch of core planar masks and selection.

## Next
1. STRATA / rendering: inspect existing homogeneous clip, CPU/GPU visibility and hierarchy contracts; migrate compatible shared predicates and candidate backends with parity gates. Preserve specialized STRATA LOD/residency and hardware RHI ownership.
2. Continue LumaWeave, VFX, AI/navigation, network interest, Studio picking and remaining specialized terrain/water queries per ledger.
3. Reconcile main and execute native gates; physical GPU measurement producer/live route publication remain outstanding.
