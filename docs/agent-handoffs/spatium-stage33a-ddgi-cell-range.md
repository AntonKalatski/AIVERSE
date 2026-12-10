# SPATIUM Stage 33A — shared DDGI cell addressing

Task #341. Code commit 11badf93c527628523dd0ac8fcad63414c9d5191; previous 50ec3ef3.

FloatCellRange.h provides bounded closed AABB double-precision floor cell addressing, signed coordinate limits, per-axis and total reference caps, transactional output. LumaWeaveDdgiSpatialIndex.h uses the helper for surfel support AABBs. Existing hash, traversal order, occupancy/candidate budget, packed cell and indices ABI and GPU shaders unchanged. CMake registers spatium_ddgi_cell_range; feature manifest/policy, migration ledger and both spatial skills updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic and Clang ASan/UBSan compiled and ran PASS (3/3). Test exercises actual migrated DDGI builder versus frozen pre-migration builder, 2000 generated and 12 boundary/refusal cases; exact packed bytes, previous snapshot preservation on failure, both success and refusal populations. Exact local tested Git blobs header f74fa6e5a5c561956dcc6114b4d0405c0d7393be, index 5bb22c310e4ec2301137dbfa8af35b459f8814de, test 3ef7cd72308e0353f66b479edaf7414236abaaed matched committed content; unchanged dependencies Radiance 17ef6f9f741db6b67d8e29c5b582fccc54a5c27f and Materials f8f92946bda90ed41d2ca14b40cb254c2b825709 matched branch. Linux, no xcrun; full checkout DNS exit128. Full CMake, CTest, native DDGI/GPU lookup/lighting, physical speed and catalog generate/check/list NOT RUN.

Limits: only DDGI cell addressing migrated; no change to GPU shader or GI solver. Next migrate bounded SpectraFX packed-cell addressing while preserving shader ABI, audit additional GI spatial structures and obtain Mac native acceptance for Metal route. No production enablement or main merge.
