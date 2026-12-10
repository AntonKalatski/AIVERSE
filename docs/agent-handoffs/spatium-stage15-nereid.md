# SPATIUM — stage 15 NEREID finite water migration

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: f173e8d0c847a380ae4536fe62aa489eb686726e.
Implementation: f5299c68cd057919e8b6da5be8c5d691965edf6b.
Native NEREID fixture extension: 9225d110feeaa4f010f53b54fd6e479ac7f671d2.
Code, tests, catalog, skills and manifest tip before this handoff: c3b6c9575661ac7df1117b0b2f72b24af24d543c.

## Delivered
- engine/spatial/Bvh.h: one common recursive visitor underlies sorted query and allocation-free visitOverlapping/visitPoint. Visitor order is tree-dependent; only order-independent reductions or explicitly ordered consumers may use it. Existing sorted query API and refit remain.
- engine/world/nereid/NereidQueryIndex.h: removed private BodyRef/Node/build/visit hierarchy. Pinned Bvh2D<uint64_t> with leaf size 4, raw Fixed X/Z bounds and packed generation-safe Entity identity. Infinite oceans remain in their separate list. Existing geometry validation, bounds computation (including polygon/spline margins), exact coversWaterBody, graded surface, priority and packed-ID selection and confluence/cascade/obstruction/flood postprocessing unchanged. Traversal order may change but the candidate winner is a total order. No per-query temporary candidate vector; callback internals may have other costs. No new ECS authority, persisted data, or timing-based selection.
- Existing adaptive water policy and read-phase lifetime unchanged. Shared BVH now retains refit metadata; rebuild and memory effects are not benchmarked. This does not migrate sphere-water, flow or shoreline indices, nor alter pre-existing numeric footprint policies.
- tests/libraries/spatium_water_bvh.cpp: BVH2/4/8 visitor and sorted query sets vs exhaustive AABB reference, synthetic water-style priority/surface/packed-ID reduction, sparse refit, invalid bounds and extreme signed coordinates. Registered aiverse_spatium_water_bvh_tests / spatium_water_bvh_parity.
- tests/ecs_nereid_query_index_test.cpp: extended actual NEREID test with finite/infinite overlap, entity generation reuse, higher surface and priority, rebuild after restoring World. Existing reference/sample, native save and COW rollback tests retained. Native execution pending.
- Spatial package version 0.11.0, both spatial skills, NEREID skill, migration ledger and feature manifest updated.

## Actual verification
Reconstructed four exact sources and checked git hash-object equality against connector blob hashes:
- engine/spatial/Bvh.h 7fd49729892fd9d785637a8427ba4e866e48a3ec
- engine/spatial/Spatial.h 847d0977263ae6226c1056ac99c6bdf6e3750dc3
- engine/spatial/IntegerCellRange.h e8f0b6a44ce6035918378e511712b570d5f48bef
- tests/libraries/spatium_water_bvh.cpp 38b44b494efda261729ee758ac215069a21e6876

Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_water_bvh.cpp, and clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. on the same test. All three returned zero:
`SPATIUM water BVH visitor parity PASS queries=2538`.
No sanitizer report. Each scenario compares three query forms and a synthetic order-independent reduction; this is not actual water-value or native ECS parity.

## Blockers / limitations
git ls-remote failed DNS resolution of github.com in this build environment. Full checkout, native NEREID query/geometry/current/flood tests, native save/load/replay, cross-system integration, full CTest, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. No measured latency or memory benefit, no main merge.

## Next
1. Inspect TerraWeaveCavernsSdfSpatialIndex.h and other terrain/cavern broadphase consumers. Migrate candidate lookup where compatible with shared exact integer or conservative float contracts; preserve planet topology, revision invalidation, SDF/ray/contact narrow phase, output ordering and streaming ownership.
2. Continue rendering, STRATA, lighting, VFX and remaining AI/network/picking consumers per docs/spatium-migration.md. Keep hardware acceleration as appropriate backends; do not duplicate authoritative physics.
3. Full inventory, native gates, physical GPU telemetry and live measured route publication remain outstanding.
