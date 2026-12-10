# SPATIUM — stage 17 TerraWeave exclusion and residency traversal

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: d2656507476f75b409c27c7b5734a97c42a2481e.
Core migration: be4b6ebfd9b8f0d8148182a43e45fc3b2f6af89b.
Forest synchronous/asynchronous/recruited traversal: df032dfe5bbbf9aff41400b34b4db8bb7258312f.
Code, tests, catalog, skills and manifest tip before this handoff: 8d827d64cd4419fee675b5806661aec608d07b9c.

## Delivered
- engine/spatial/BudgetedPointBuckets.h: allocation-free short-circuit anyCandidate predicate visitor; global first, local next. Original ordinal-ordered forEachCandidate unchanged.
- engine/world/TerraWeaveExclusions.h: rectangular building masks use the common budgeted point backend; 6400 cm cell span, 256 postings per building as before, new 4,000,000 total posting cap. Convert half-open RectCm to inclusive max-1. Oversized or over-budget buildings fall back to global candidates, exact contains remains. No dropping masks. Owner must discard/rebuild partial masks on allocation failure, as with previous nontransactional construction. Exact road and polygon scans remain unchanged; duplicate polygon edges can accept arbitrary points in the existing predicate, so applying ordinary geometric AABB culling would change behavior. Fix and index those shapes in a separate reviewed migration.
- engine/world/TerraWeave.h: shared signed floor and checked cell range/visitor for scatter. One-million-cell cap, RNG, traversal order, species, age and placement policies retained.
- engine/world/TerraWeaveStreaming.h: shared integer cell range enumeration with original 65536 candidate tiles per observer limit, existing exact disc/tile distance, ranking, hysteresis, grass snap and publication policies. Widen tileRect endpoint addition before multiplication. No change to ownership or actual IO.
- engine/world/TerraWeaveForestScene.h: synchronous and asynchronous residency candidate loops and recruited presentation neighborhood traversal use shared cell visitor. Sorting/limits, worker and publication lifecycle unchanged. This source is not part of the isolated fixture; native compilation and forest scene behavior unverified.
- tests/libraries/spatium_terraweave.cpp: real TerraWeave mask/scatter/streaming headers. Exhaustive rectangular mask oracle, half-open boundaries, large masks, copy isolation, legacy road/polygon behavior, scatter full region versus independent ordered per-cell subdivision (all placement fields), streaming ranking versus independent legacy enumeration, moving/empty/reordered observer inputs, hysteresis, overflow accounting, short-circuit fallback and refusal preserving residency state. Registered aiverse_spatium_terraweave_tests / spatium_terraweave_parity.
- Spatial package version 0.13.0; spatial and TerraWeave skills, migration ledger and manifest updated.

## Actual verification
Reconstructed nine exact repository files, checked git hash-object equality:
- engine/world/TerraWeave.h 3bed8346433eac0a61c706531df0c24d442a5007
- engine/world/TerraWeaveStreaming.h 0fe1bb4ea1c34c35311d86d6365ddecc70d40bb2
- engine/world/TerraWeaveExclusions.h b0d9e0023cae8aac8b7572616f87c52256840065
- engine/spatial/BudgetedPointBuckets.h f83a638d9adb50ca9300a8e45f953785165615a1
- engine/spatial/Spatial.h 847d0977263ae6226c1056ac99c6bdf6e3750dc3
- engine/spatial/IntegerCellRange.h e8f0b6a44ce6035918378e511712b570d5f48bef
- engine/world/SpatialWorld.h 795f272e3edc30349490f699dbd5719687c78b36
- engine/core/Fixed.h b2be0a7ffdeacd730d0c61c1bbb1abdd8c22cdb6
- tests/libraries/spatium_terraweave.cpp dc8c8f55e8af934030282af367e89dc2f88183db

Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_terraweave.cpp, and clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. on the same source. All three returned zero:
`SPATIUM terrain parity PASS maskQueries=13204 placements=2079 plans=100`.
No sanitizer report. Scatter comparison verifies partition/order invariance of actual new code, not an independently compiled old scatter implementation. Streaming reference verifies ordered pinned tiles, overflow and enter/leave; observer reversal checks grass rectangle and flags. No full 4M posting stress or performance claim.

## Blockers / limitations
git ls-remote still fails DNS resolution of github.com. Full checkout, full CTest, native ForestScene/async worker/render/Box3D/planet integration, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. No measured latency/VRAM gain. Road/polygon indexing, nearest-tree/rectangle lookup, specialized terrain indices and planar-to-planet owner integrations remain. Main advanced independently: at stage scope commit the branch was 216 ahead and 18 behind; overlapping changes include CMakeLists.txt, feature policy, roadmap, tests/tests_world.cpp and GameTerrainRender.cpp. Reconcile at integration, do not overwrite concurrent work or force push. No merge to main.

## Next
1. Continue terrain-specific candidate migration: road/polygon exact-predicate admission and forest resident/recruited selection, preserving half-open and degenerate behavior, stable tree identities and owner snapshots. Then move to STRATA and rendering, LumaWeave, VFX and remaining AI/network/picking.
2. Complete full inventory and review owner-specific exclusions. Reconcile latest main, run native gates and full acceptance; physical GPU telemetry and live measured route publication remain outstanding.
