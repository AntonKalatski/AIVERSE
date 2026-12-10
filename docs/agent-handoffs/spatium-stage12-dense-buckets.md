# SPATIUM — stage 12 ordered GameCore bucket migration

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: ae2054902574ba630297f2ced46c7621efd0d78c.
Shared backend: 0723e8fa3f28309bc694b11fa5ff210bd64678c3.
GameCore and crowd source migration: 152cf27d02482a31f52ebb8873786edc18c23e90.
Code, fixtures, skills and manifest tip before this handoff: 037a123bfb0031fcb547e448b98bef255ffeb309.

## Delivered
- engine/spatial/DenseBuckets.h: generic bounded broad-phase bucket storage and traversal. Preserves legacy planar truncating division after Fixed flooring, row-major bucket order then insertion order, duplicate IDs, sparse scan threshold and used-bucket-only reset. Explicit topology bucket iteration preserves supplied order and repetitions. Uses widened/saturating arithmetic for extreme query coordinates; invalid grid configurations now reject rather than invoking undefined behavior. This is a candidate backend, not an exact radius query or the unbounded exact integer SpatialHash.
- engine/game/MapGrid.h and MapGrid.cpp: existing game::SpatialHash delegates reset/insert/query to DenseBuckets<Entity>. Surface retains cube-sphere mapping and sorted bucket enumeration. Inherited cell,w,h,buckets,used fields preserve explicit archive shape in unchanged Save.cpp. No new serialized data, no additional ECS authority and no timing-driven selection.
- engine/game/MechCrowd.cpp: uses shared planarCell, planarWindow and row-major rectangle iteration; preserves flat linked-array grid, contact/narrow-phase arithmetic, body insertion/iteration and push order. Spherical movement bypasses this planar path (Units.cpp).
- tests/libraries/spatium_dense_buckets.cpp: old/new ordered vector parity, sparse and dense traversal, duplicate IDs, negative coordinates, reset/resize/copy, explicit topology ordering, extreme inputs and crowd window membership. Registered aiverse_spatium_dense_bucket_tests / spatium_dense_bucket_parity in tests/libraries/CMakeLists.txt.
- tests/tests_world.cpp: spatium_gamecore_ordered_bucket_adapters native regression added for fractional Fixed planar positions and real cube-sphere Surface across all face cells, ordered results and copy/reset behavior. Native execution pending.
- Spatial package version 0.8.0, both spatial skills, migration ledger, feature manifest and API policy updated.

## Actual verification
Isolated exact source files reconstructed from connector text and verified with git hash-object:
- engine/spatial/DenseBuckets.h 54fc55f41825d3ca62c5e1a267fffa59dac7d1c2
- tests/libraries/spatium_dense_buckets.cpp 22996b7dca393ff3e6c31f475aee767725c67f56

Ran the exact checked-in test with GCC and Clang:
`g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_dense_buckets.cpp -o dense-gcc`
`clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_dense_buckets.cpp -o dense-clang`
Then executed both binaries. Also compiled and executed Clang ASan/UBSan with `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I.`. All three returned zero:
`SPATIUM dense buckets ordered parity PASS queries=16000 sparse=6567 crowdChecks=128000`.
No sanitizer report. Ordered results, not just sets, matched. No timing claim.

## Blockers / not run
Retried git ls-remote: DNS could not resolve github.com. Full checkout, full CTest, native GameCore adapter test, MechCrowd generic-vs-optimized movement replay, save/load, rollback, template matches, catalog/layer/feature checks, full migration inventory and Mac quick gate NOT RUN. Connector default-branch search is not exhaustive. Archive compatibility is source-level preservation, not a byte-level saved-game test. The scope does not include A*/HPA*/NavMesh topology/route solvers, which are not equivalent to spatial broad-phase queries. No main merge.

## Next
1. Inspect SpatialWorld, TriangleCollision and collision streaming owners; separate exact narrow-phase ray/triangle/contact behavior from broad-phase lookup and choose shared typed candidate backend with ordered parity tests. Preserve ray-hit distance, tie break, entity generation and replay semantics.
2. Continue PHYSIS, NEREID, TerraWeave/caverns and rendering/VFX/lighting batches per docs/spatium-migration.md. Keep specialized hardware acceleration as appropriate backends; do not introduce a second authority.
3. Full checkout inventory, native parity/replay and merged-tree gates before main. Hardware GPU telemetry and live measured route publication remain pending.
