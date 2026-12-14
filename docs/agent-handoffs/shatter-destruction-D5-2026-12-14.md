# SHATTER D5 handoff — runtime Voronoi split (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commit `733582dcf62f0cff67b06366e828400193a7b850` (code). D0–D4 are in main (6b4c7e5a); main is
frozen until the v4.1.0 tag, so D5+ stays on the branch until then. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `engine/destruction/Split.h`: CPU reference. Grid sampling (G 2..32) of the chunk box, nearest of 2..32 sites
  (anisotropic int32 distance, ties to the lower index), per-cell count / sample bbox / bottom flag, shared sample
  faces per cell pair; `splitSites` (SplitMix64 from the break event key, optional focus).
- `engine/destruction/GpuDestructionSplit.h`: GPU twin, two passes (label, stats with integer atomics), catalog
  `destruction.runtime_split` BitExact.
- `engine/destruction/Destruction.h`: `RuntimeFracture` (on a destructible: pieces, grid, maxLevel, minSize,
  bondPerFace), `SplitPiece`, `SplitRecord`, `runtimeSplit` called from `applyStage` for a breaking chunk
  without authored children; persistence ids `destruction.runtime_fracture`, `destruction.split_piece`,
  `destruction.split_record`.
- Tests: `tests/destruction_split_test.cpp` (ctest `destruction_split`), split parity in
  `tests/render/compute_gpu_destruction_fixture.h` (grids 2/12/32/16, 2..32 sites, extreme weights, duplicate sites).

## Evidence (real runs, Linux, commit 733582dcf62f0cff67b06366e828400193a7b850)

- `docs/evidence/shatter-destruction-d5-tests-2026-12-14.json`: destruction core, load, debris, Box3D bridge, split,
  FRACTURE structure test, layers and numeric guards — exit 0.
- `docs/evidence/shatter-destruction-d5-gpu-vulkan-2026-12-14.json` (lavapipe) and
  `...-d5-gpu-gles-2026-12-14.json` (llvmpipe, `EGL_PLATFORM=surfaceless`): "... runtime split: bit-exact" — exit 0.

## Not run / known

- Metal, Windows, Mac quick gate (also still owed for D0–D4), float numeric build, full `aiverse_tests`.
- `check_twin_catalog.py` on the branch reports `engine/net/lockstep/TimeTravel.h` (another thread's file; fixed on
  newer main); no destruction rows fail.
- Piece boxes are the cells' sample bounding boxes (they overlap a little where cells interlock); area damage and
  load use them. Exact cell polyhedra, interior faces and UVs are D6.
- Damage beyond the breaking hit is not passed on to the new pieces.
- No asset/MCP field for RuntimeFracture yet (D8).

## PR #565 decision

Take `engine/geometry/fracture` (float) as the mesh layer for D6 and float-mode visual shards; do not take its demo
prop destruction / shard pool / collider sync (duplicates SHATTER and the Box3D bridge). Told the PR triage thread.

## Next

D6: interior faces and UVs of split pieces from `SplitRecord` sites, using `engine/geometry/fracture` once #565 is
merged (tolerance check). Until then D7 (adapters: StructureDestruction, Breakables, BuildingDestruction, PHYSIS
outbox -> SHATTER inbox) does not depend on #565.
