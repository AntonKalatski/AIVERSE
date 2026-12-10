# SPATIUM Stage 40 — new CPU/GPU spatial algorithms

Branch `spatium-exact-metric` (pushed into `claude/friendly-planck-91we2s`), based on main `4f4790e0c5`.

Stage commits:
- `ee651c9c8a` 40a: `GridSegment.h` exact DDA cell walk, `SortedCellGrid.h` CSR grid, `SpatialWorld::cast` long-sweep path (`castCandidates`, cost-model fallback, triangle-extent margin).
- `1a4324714d` 40b: `SweepAndPrune.h`, dual-BVH and self pairs, `DynamicAabbTree.h`, exact kNN (grid shell expansion, BVH branch-and-bound).
- `551fdc0272` 40c: binned integer SAH + `rebuildIfDegraded`, `AdaptiveSpatial` policy, loose quad/octree, `VerletNeighborList`, `parallelQueryBatch`.
- `15d1777286` 40d: workgroup-aggregated flat GPU compaction; grid query one workgroup per block (2-D workgroup grid).
- `b5250e503b` 40e: `GpuRadixSort.h`; Morton build uses it with `radixScratch`.
- `f4496a47b4` 40f: `GpuNeighborGrid.h` (hash → radix sort → cell ranges → 27-cell exact query).
- `77afc6683c` 40g: `RegionClass`, `Bvh::visitVisible/visitVisibilityDelta`, `IncrementalVisibility.h`.

Tests (CTest label SPATIUM): `spatium_segment_cells`, `spatium_world_cast`, `spatium_pairs_knn`, `spatium_trees_lists`, `spatium_incremental_visibility`; GPU fixtures `spatium_gpu_morton_fixture.h` (radix parity, both Morton sorts) and `spatium_gpu_neighbor_fixture.h`, run by `spatium_gpu_vulkan` / `spatium_gpu_gles` / `spatium_gpu_metal`.

Evidence (Linux x64 container, gcc, warnings as errors):
- Bench diagnostics: cast over 400k colliders 778 ms vs 20770 ms before; kNN 100k objects 200×k=16 grid 160 ms vs exhaustive 852 ms, BVH4 2.2 ms; SAH vs median on 200k clustered boxes, 20k queries 1.72 vs 4.62 ms (build 135 vs 79 ms); incremental visibility 200k boxes 4.2 ms vs 11.9 ms full over 28 frames.
- GPU: all fixtures PASS on Vulkan lavapipe and GLES llvmpipe.
- Full CTest result: see the integration commit message / final report.

Not done, by decision:
- HZB occlusion: already owned by STRATA (`GpuTwoPassOcclusion`); a SPATIUM copy would be a competing solver.
- PLOC builder, subgroup wide-BVH traversal: need subgroup ops not available on GLES 3.1; LBVH + radix sort covers the build path.

Not run: Metal compile/tests and the Mac quick gate (no Mac attached), Windows/MSVC (CI).
Next step: Mac quick gate + `spatium_gpu_metal`; optionally wire `GpuNeighborGrid` into crowd/particle owners through their own stages.
