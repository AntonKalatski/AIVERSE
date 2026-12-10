# SPATIUM — stage 13 fixed-point world collision migration

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: ff9e5c5b481713a19ff696eff48acd3f2a1183be.
World collision implementation: 613979af98fb1428d0754f74b10abcbe311fa3e6.
Final tested fixture: 8db9181acb877ede5345efcb1a2fc0688a333ff1.
Code, fixtures, catalog, skills and manifest tip before this handoff: 2ccb1b8a5f20a28a36a58cc9b0843ad5ef61ae64.

## Delivered
- engine/spatial/Spatial.h: existing generic sparse SpatialGrid gains a compile-time OrderedBuckets policy and OrderedSpatialGrid alias. Shared floor division, range and overflow cap, membership traversal, upsert/remove and exact inclusive query contract. Ordered buckets use set membership and set candidate accumulation as legacy SpatialWorld did; default vector-backed grid/hash behavior and aliases remain unchanged. cellOf exposes shared integer cell conversion.
- engine/world/SpatialWorld.h and SpatialWorld.cpp: replace private per-cell map/set and oversized set with pinned OrderedSpatialGrid<3,uint32_t>. Raw Q47.16 integer coordinates, 4096-cell cap, ascending ID query order, no float conversion. Keep existing collider/triangle owners and generation/mutation/copy publication protocol. Bounds retained by the index are derived copies, not second authoritative data. No timing-driven route.
- The valid-coordinate admission check now uses direct signed comparisons (avoids abs(INT64_MIN)); wide query keys retain int64 rather than narrowing to int32. The public streaming Cell adapter retains the legacy int32 type. Inverted query intervals scan the authoritative map with the legacy literal overlap predicate, not the generic grid's rejection. These are explicit edge-case handling decisions.
- Box/slab and TriangleCollision SAT narrow phase, blocked/castCollider/cast semantics, equal-fraction ties by ascending ID, Streamer and CollisionStream API unchanged. Existing consumers of SpatialWorld now reach the shared broad phase through that interface. Box3D dynamic-body acceleration and its vendor solver are not migrated here.
- tests/libraries/spatium_collision.cpp: actual linked world fixture. Registered aiverse_spatium_collision_tests / spatium_collision_parity in tests/libraries/CMakeLists.txt. Tests default vector vs ordered cell policy, broad phase against authoritative linear scan and actual narrow-phase result parity, mutations, boundary/oversized cases, generation checks and staged publication.
- Spatial package version 0.9.0; skills, migration ledger and feature manifest updated.

## Actual verification
Reconstructed seven exact repository source files in an isolated build directory and verified git hash-object equality:
- engine/core/Fixed.h b2be0a7ffdeacd730d0c61c1bbb1abdd8c22cdb6
- engine/core/Fixed.cpp 631b39cdff7fcfea154f31a055054e8a30c67809
- engine/spatial/Spatial.h dd25b4e0e442cf125dbd3d172a86fbc7f38426dc
- engine/world/SpatialWorld.h 795f272e3edc30349490f699dbd5719687c78b36
- engine/world/SpatialWorld.cpp f109789af81e8a231230695f4159470f1b1d2f8c
- engine/world/TriangleCollision.cpp ccfec9ba8be20af5ca2f9e3c5aa67db94e02ceb2
- tests/libraries/spatium_collision.cpp 575526ac434768273348d3074be5dba89b221d3e

Executed:
`g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_collision.cpp engine/world/SpatialWorld.cpp engine/world/TriangleCollision.cpp engine/core/Fixed.cpp -o collision-gcc`
and the identical command with clang++ and collision-clang. Ran both binaries. Also compiled and ran the same source list with clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I.
All three final binaries returned zero:
`SPATIUM collision parity PASS queries=1800 casts=1800 hits=820 misses=980 blocked=957`.
1800 blocked checks total; 257 additional vector/ordered grid queries. Includes add/replace/remove, generation rejection, independent copy and publication, stale publication refusal, exact tie and swept fraction, raw-unit boundary, wide query, invalid extreme collider, clear. No sanitizer report. This fixture uses real Fixed and triangle collision code, not a stand-in. The full linear scan reference uses the same unchanged exact narrow-phase predicate, so it checks candidate selection and result reduction, not independent mathematical proof of SAT.

## Blockers / limitations
Retried git ls-remote; github.com DNS resolution failed in build environment. Full repository checkout, committed-tree CTest, CollisionStream/actor/terrain/cavern/Box3D integration, replay, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. No performance claim: the new grid stores a derived bounds map, which increases storage and may affect copy/build overhead; benchmark before selecting alternatives or refactoring storage ownership. Existing allocation-failure behavior is not a strong transactional guarantee. No main merge.

## Next
1. Inspect PHYSIS spatial index and diagnostics, preserve exact signed coordinate and deterministic candidate/order contracts, choose shared backend and add actual consumer parity tests.
2. Continue NEREID, TerraWeave/caverns, renderer/lighting, VFX and remaining AI/network/picking consumers per docs/spatium-migration.md. Review Box3D adapters separately; do not replace vendor internal broad phase or narrow phase with a second physics authority.
3. Full checkout inventory, native gates and physical GPU calibration/live route publication remain outstanding.
