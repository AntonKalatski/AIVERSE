# Handoff — SPATIUM stage 47: R-tree, multi-level grid and CCD GPU twins

Asked 2026-12-10 after the NAV split: R-tree, multi-level hash grid, CCD / swept queries. Spatial only.

## Inventory first (move, don't duplicate)
- Multi-level hash grid already existed: `engine/spatial/HierarchicalSpatial.h` (CPU). Added `visitEntries` and a GPU twin.
- CCD already existed: `engine/spatial/SweptBroadphase.h` (`sweptContacts`, exact rational TOI). Added a GPU twin.
- Physics CCD in Box3D (engine/physics) belongs to the physics owner and is out of scope.
- No R-tree existed: new `engine/spatial/RTree.h`.

## Added
- `RTree.h`: N = 1..3, int32 bounds, fan-out M (default 8); R* choose-subtree and split, erase with condense and
  reinsertion, STR bulkLoad, sorted query, `valid()`. Exact 128-bit volumes (ExactU128).
- `GpuRTree.h`: packGpuRTree into the GpuLooseOctree box-tree packet; GpuRTreeQuery reuses that kernel.
- `GpuHierarchicalGrid.h`: per-level sorted cell tables, lower-corner reporting, scan list.
- `GpuSweptContacts.h`: movers and statics as two packed R-trees, exact TOI, gpuSweptGather.
- `GpuLooseOctree.h` kernel: overflowing rows now keep the maxResults smallest ids (was: first found). Same
  results when rows do not overflow; loose octree parity still passes.

## Evidence (Linux x64, this container)
- `spatium_structures47`: GCC and Clang -Wall -Wextra -Werror, GCC ASan/UBSan: PASS (R-tree 2D/3D/1D, M 4/8/16,
  random upsert/erase, bulk load + mutations, edge cases; grid kernel CPU replay = HierarchicalSpatial::query).
- `AIVERSE_SPATIUM_GPU_ONLY=47` on lavapipe (Vulkan) and llvmpipe (GLES): R-tree, multi-level grid, CCD (3614
  contacts) all PASS bit-identical. Stage 45 loose octree parity still PASS on both after the kernel change.

## Not run
- Metal (`spatium_gpu_metal`), Mac quick gate, Android. Merged first per the user's rule; tests on main follow.

## Next
- Mac thread: spatium_gpu_metal on main. Possible follow-ups: GPU R-tree build, swept shape casts against BVH.
