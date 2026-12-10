# SPATIUM — stage 14 PHYSIS field-index migration

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: c4c8a6abe39ebadea0a44fa49e14b33c8a0522c3.
Shared backend implementation: faa8ba9f382941f43b956ab13ef65d523b63f933.
PHYSIS adapter implementation: 8a5943146b41ee742d410aa7a4183fd6a10290ef.
Code, fixtures, catalog, skills and manifest tip before this handoff: 48912bc8f81a03b0c3714c50b9f39ae778d62918.

## Delivered
- engine/spatial/IntegerCellRange.h: shared signed floor division, capped inclusive cell counts using unsigned differences and overflow-safe traversal. SpatialGrid reuses the same helpers; existing vector and ordered-set bucket policies retain their contracts.
- engine/spatial/BudgetedPointBuckets.h: build-then-read, dimension-generic ordinal candidate buckets. Per-volume and aggregate reference cap, explicit and overflow/oversize/budget global fallback. Point queries merge two sorted ordinal streams without scratch allocation. Whole-cell candidates (not exact AABB/radial results); precise filtering and payload ownership stay with caller. Partial allocation failure requires discarding the derived build.
- engine/physis/PhysisSpatialIndex.h: FieldBuckets delegates to BudgetedPointBuckets<2> and retains typed payloads. One validated configuration per table; internal FieldBuckets constructor/add/at/candidates signatures simplified, public FieldSpatialIndex and stats APIs unchanged. Wind, shelters, gravity, storms each retain independent caps; ECS iteration order, exact Fixed field policies, COW snapshot and rebuild lifecycle unchanged. No new persisted state, no float/GPU simulation or climate/water authority changes.
- tests/libraries/spatium_budgeted_buckets.cpp: independent legacy bucket policy reference, ordered candidate parity and counts, budget/global cases and extreme integer endpoints, 3D generic smoke and existing grid policies. Registered aiverse_spatium_budgeted_bucket_tests / spatium_budgeted_bucket_parity.
- tests/physis_spatial_index_test.cpp: expanded existing native PHYSIS sampling fixture with actual typed FieldBuckets ordinal order, exact references and budget fallback. Native build/run pending.
- Spatial package version 0.10.0, both spatial skills and PHYSIS skill, migration ledger and API policy updated. No other owner branch modified.

## Actual verification
Reconstructed four exact sources and checked git hash-object equality against connector blobs:
- engine/spatial/IntegerCellRange.h e8f0b6a44ce6035918378e511712b570d5f48bef
- engine/spatial/BudgetedPointBuckets.h 380dfbbd9910f07e74bc0930c3a53beae9328d01
- engine/spatial/Spatial.h 847d0977263ae6226c1056ac99c6bdf6e3750dc3
- tests/libraries/spatium_budgeted_buckets.cpp cb081dfa7e53c05e874ae613d9bd9919f5076880

Compiled and executed exact standalone fixture with g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. and with clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I.
All three returned zero:
`SPATIUM budgeted bucket parity PASS cases=36 appends=7200 queries=9000`.
No sanitizer report. Ordered candidate sequences, counts, reference budgets and global counts match old PHYSIS bin policy across tested cases. Not full PHYSIS field-value or ECS replay acceptance.

Re-ran exact stage 13 collision fixture plus actual Fixed.cpp, SpatialWorld.cpp, TriangleCollision.cpp with new shared Spatial.h / IntegerCellRange.h, GCC -O2 strict warnings and Clang ASan/UBSan; both PASS:
`SPATIUM collision parity PASS queries=1800 casts=1800 hits=820 misses=980 blocked=957`.
Unchanged six collision source blobs verified as in stage 13 handoff.

## Blockers / limitations
Retried git ls-remote; github.com DNS resolution failed. Full checkout, native PHYSIS sampling/diagnostics/rollback, full CTest, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. No performance measurement or main merge. Generic candidate parity is not proof of full PHYSIS runtime equivalence.

## Next
1. Inspect NereidQueryIndex.h and exact WaterSample candidate reduction. Migrate its existing finite-water BVH to the shared integer BVH while preserving infinite oceans, geometry margins, priority/tie semantics and flow/flood policies. Verify actual NEREID indexed/unindexed sampling.
2. Continue TerraWeave/caverns, renderer/lighting, VFX and remaining AI/network/picking consumers per migration ledger. Keep authoritative ECS deterministic and specialized owner-specific physics backends.
3. Full inventory, native gates, physical GPU telemetry and live route publication remain outstanding.
