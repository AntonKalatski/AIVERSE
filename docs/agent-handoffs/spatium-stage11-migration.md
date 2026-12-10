# SPATIUM stage 11 — first consumer migration

Branch: `feature/aiv341_spatium`. Issue #341. Previous stage: `cf03552b27d084bc9862612fe8ccc2bad849cd6d`. Stage 11 code and documentation before this handoff: `20f4564121cc22ec36315476af76bc092894ee69`.

## Delivered
- Atomic relocation `f7594ed2f3395c9c16c3b0f8e62154e6367c518c`: canonical integer Spatial, Bvh, SpatialTree, AdaptiveSpatial and HierarchicalSpatial headers in `engine/spatial/`. Removed old paths, no forwarding copies. Preserved namespace and library target; package version 0.7.0. Discovered includes, package metadata, skill generator and generated source mappings updated. Full catalog generation/check pending.
- EVOLVE's existing spatial index uses AdaptiveSpatial2D explicitly pinned to deterministic BVH2, with unchanged half-open conversion and ordered results. Explicit BVH build avoids redundant facade validation/copy/sort.
- Shared exact AABB/sphere support-plane predicates and separate conservative presentation mode. Existing View four-side-plane frustum API uses exact predicates; CPU oracle for GPU presentation uses conservative mode. No change to shader code, camera semantics or simulation authority.
- Registered `spatium_migration_parity` CTest fixture; expanded native View frustum regression. Added `tools/spatial/audit_queries.py` and `docs/spatium-migration.md`. Audit is lexical, not proof of exhaustive coverage; standalone obsolete-include gate is not wired into CI.

## Actual verification
Isolated byte-matched source fixture: `g++` and `clang++` with `-std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_migration.cpp`; Clang with `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I.` on the same fixture. All three builds and runs PASS; no sanitizer report. Each run reported `SPATIUM migration CPU parity PASS integerQueries=2025 planeQueries=51005`. Verified exact Git blob hashes for all seven headers and fixture:

| Source | Blob SHA |
|---|---|
| engine/spatial/Spatial.h | 99a8f312929795d0bba89b6c37a7757f93b110d3 |
| engine/spatial/Bvh.h | 673341e8eb0007bb24ad64a32a4263214b0cc52e |
| engine/spatial/SpatialTree.h | 1a94c1940cd5b3bec4eaebe4d6351d30f14b6a71 |
| engine/spatial/AdaptiveSpatial.h | 02aa74624458540b22ac5139a0463360b5ce5f12 |
| engine/spatial/HierarchicalSpatial.h | ae37a9faab6e974d1723027a52a9548bb98b5f91 |
| engine/spatial/SpatialPredicates.h | a8a1dc6bfd72f7e5a7932654caed812ef6fa343b |
| engine/spatial/GpuQueryTypes.h | 621979dce917c5ed3c747e80f82aed7efd250eb4 |
| tests/libraries/spatium_migration.cpp | 02f3dd539bb6bc2251efa86292233b2626e3fb16 |

Python audit script blob `f36d1944d0df6cacb2338333c5b02cf5cc270ec3`: syntax compilation and synthetic Git fixture PASS. JSON inventory found legacy path at correct line, detected raycast/Bvh candidates, ignored historical docs, handled path with spaces. Legacy gate exit 1 before migration, exit 0 after replacement.

## Blockers and limits
`git ls-remote` failed DNS resolution of github.com in the build environment. Connector writes and inspected Git trees succeeded, but complete local checkout, native CTest, expanded View regression, EVOLVE replay, catalog/layer checks and physical GPU acceptance NOT RUN. Connector default-branch search is not exhaustive. No engine-wide parity claim, no performance gain claimed, no merge to main.

## Next stage
Complete checkout inventory with `python3 tools/spatial/audit_queries.py --json` and `--check-legacy-includes`. Start GameCore MapGrid/SpatialHash migration: preserve exact row-major bucket and insertion ordering, fixed-point radius expansion, sparse traversal and separate spherical topology. Compare ordered candidate vectors and deterministic replay before switching authority. Continue collision, PHYSIS, terrain/water/caverns, renderer/lighting and VFX batches per ledger. Preserve specialized narrow-phase and hardware acceleration backends as appropriate; no competing authority. Full acceptance on merged tree before main.
