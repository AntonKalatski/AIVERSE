# SPATIUM — stage 16 Caverns authored influence hybrid

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: f4eeb9831177b9a378c532b479385acfe94bda53.
Shared backend: f90b57e3650fb020ba0804a0075d72150decfa9c.
Caverns source migration: cb1a65af49b1f180e179dd32ffd99006b7b97ea5.
Code, tests, catalog, skills and manifest tip before this handoff: 8596fd270d09adad62bcf381eea5e61704d95a2e.

## Delivered
- engine/spatial/BudgetedPointBvh.h: generic immutable grid plus exact BVH overflow point backend. Reuses bounded integer cell range and BVH visitor. Preserves input-order budget assignment and whole-cell local candidates; over-budget or large influences go to exact AABB overflow tree, not unconditional global list. Separate posting/per-influence limits, unique IDs, checked config and transactional staged build. Cell/posting/overflow stats, allocation-free candidate traversal. Visitor order tree-dependent; only order-independent reductions or explicitly ordered consumers may use it.
- engine/world/TerraWeaveCavernsSdfSpatialIndex.h: replaces private grid/overflow tree implementation with two shared BudgetedPointBvh<3,uint32_t> indices, retaining distinct stamp and entrance budgets, original legal-world clamp and conservative entrance radius tail. Snapshot pointer/revision, source validation, candidate counts and public API retained. Exact integer field evaluation and separate entrance/Carve/Fill reductions unchanged. Existing mesh, raycast, nav and streaming consumers inherit new backend. No new state owner, serialization or GPU changes.
- engine/world/TerraWeaveCavernsRaycast.h: dirtyCaveChunks uses shared boundedCellRange and visitCellRange after half-open to inclusive conversion; X-fastest output, budget/refusal semantics and safe extreme signed arithmetic. Ray stepping/bisection and procedural field unchanged.
- tests/libraries/spatium_caverns.cpp: real Caverns headers, hybrid stats/overflow/duplicate checks, four index configurations, exact field/ray/mesh parity and dirty-chunk order/extreme refusal. Registered aiverse_spatium_caverns_tests / spatium_caverns_parity.
- Spatial package version 0.12.0, spatial and Caverns skills, API policy, migration ledger and feature manifest updated.

## Actual verification
Reconstructed eleven exact repository files and verified git hash-object equality:
- engine/spatial/BudgetedPointBvh.h 7b4989d5360c1dc3efa8d4ae8bbf88269cc474cb
- engine/spatial/Bvh.h 7fd49729892fd9d785637a8427ba4e866e48a3ec
- engine/spatial/IntegerCellRange.h e8f0b6a44ce6035918378e511712b570d5f48bef
- engine/spatial/Spatial.h 847d0977263ae6226c1056ac99c6bdf6e3750dc3
- engine/world/TerraWeaveCaverns.h b1ecabfbe01f8c423b7e5d7c89a3b0cab592d045
- engine/world/TerraWeaveCavernsEntrances.h 6544dfc79052cd17b3366eccea022cec3e4afa81
- engine/world/TerraWeaveCavernsMesh.h 3406ceb767f8c0e4aa5bec8f709f34ec29c97128
- engine/world/TerraWeaveCavernsRaycast.h 923b80b80dd341a12dea918f4c0daba470bb69c4
- engine/world/TerraWeaveCavernsSdfSpatialIndex.h fc024e0d9fa60e0ff4f0a0589be3046a62418cdf
- engine/world/TerraWeaveCavernsVolumeSnapshot.h 3736d1e623d81cfb90ba24a0993a9d6e82b6b0ad
- tests/libraries/spatium_caverns.cpp 3f857b0a6ff4443eae272d9c155df328f8ab83d6

Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_caverns.cpp; also clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. on same fixture. All three returned zero:
`SPATIUM Caverns parity PASS fields=7040 rays=100 meshes=8`.
No sanitizer report. Actual authored density with procedural background, 100 stamps (including mixed Carve/Fill and large overflow), two entrances, four independent configs, direct reference field, ray distance/point/sign and generated vertex positions/normals/index vectors matched. Hybrid candidate fixture covers mixed grid/overflow, duplicate rejection and preserved old index; dirty chunks cover exact order and extreme refusal.

## Blockers / limitations
git ls-remote failed DNS resolution of github.com. Full checkout, native streaming/navigation/planet/editor/Box3D/GPU acceptance, full CTest, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. No measured latency/peak memory benefit. Shared BVH refit metadata and staged construction may increase rebuild cost. Not a migration of all TerraWeave indices: planar foliage exclusion, terrain streaming and other terrain-specific queries remain. Planet chart transforms and physics/nav ownership unchanged; no native planet integration claim. No main merge.

## Next
1. Inspect TerraWeave foliage exclusions and terrain streaming spatial candidates. Preserve half-open building bounds, exact road/polygon masks, planetary chart/body ownership, revision/lifetime and deterministic output. Migrate remaining compatible terrain indices, then STRATA/render/lighting/VFX and AI/network/picking.
2. Run full inventory and native gates before main; physical GPU telemetry and live measured route publication remain outstanding.
