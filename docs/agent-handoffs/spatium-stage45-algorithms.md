# SPATIUM stage 45 — sixteen algorithms with GPU twins, path search moved into SPATIUM

Branch `claude/project-thread-uf8vau`: stage commits `676151a5` (wip 1) … `e1c6a092` (wip 7, geometry),
`e996c820` (wip 8, path search migration), graph fixture fix, merge of main `1bb2572a`, this handoff.

## Added (engine/spatial, header-only; every algorithm has a CPU reference and a GPU twin)
- Shared GPU scaffolding `GpuComputeKernel.h`: one shader body for Vulkan, GLES and Metal, exact `I64` helpers, atomics.
- Queries: `GpuKdTreeKnn.h`; `ShapeCast.h` + `GpuShapeCast.h`; `convexDistance` (aiverselib `GeometryConvex.h`) +
  `GpuConvexQuery.h` (GJK/EPA).
- Visibility: `GpuOcclusionRaster.h`, `GpuPortalVisibility.h`, `CascadedShadowCulling.h` + `GpuCascadedShadowCull.h`.
- Navigation: `GridPathfinding.h` (fields, flow, A*, HPA*) + `GpuGridNavigation.h`; `GpuGraphSearch.h` (graph distance and
  flow fields, bit-identical to `buildGraphFlow`).
- Fields/structures: `MeshSdf.h` + `GpuMeshSdf.h`, `SdfPrimitiveBvh.h` + `GpuSdfPrimitiveBvh.h`, `FloatBoxHierarchy.h`,
  `SparseVoxelOctree.h` + `GpuSparseVoxelOctree.h`, `GpuLooseOctree.h`, `BvhRotations.h` + `GpuBvhRotations.h`.
- Geometry: `ConvexHull3.h` + `GpuConvexHull.h`, `ConvexDecomposition.h` + `GpuMeshVoxelizer.h`, `Delaunay2.h` +
  `GpuDelaunay2.h`. GPU spatial hashing is the existing `GpuNeighborGrid` hashed mode (no new copy).

## Path search moved into SPATIUM (user request: move, do not reimplement)
- `BestFirstSearch.h`: `SearchFrontier` (exact std::priority_queue order), `runBestFirstSearch`,
  `runBestFirstSearchWhile`, `integerDijkstra`.
- Moved from engine/nav: `GraphSearch.h`, `GraphHierarchy.h`, `GraphRegionCache.h`, `NavMesh.h` (namespace
  `aiverse::spatial::navmesh`); the engine/nav headers forward, aiverse::nav names unchanged.
- Switched to the engine (no private search loop left): MapGrid `astarCells`, `astarSphere`, HPA* (`MapHpa.cpp`,
  `MapHpaSphere.cpp`, cluster Dijkstras), flow fields (`FlowField.cpp`, resumable frontier), `RoadGraph::path`,
  `AITerrain::route`, generator repairs (`GenTerrain.cpp`, `GenWorld.cpp`), Lua `game.grid_path`, `core/Graphs.h`
  dijkstra / multiSourceDijkstra, `Traffic.h` sidewalks, tactics grid and levels, `VolumeNav.h`, `VoxelNav.h`.
- Not changed: `core/Graphs.h` topological sort (not a path search), Caverns movement adapters in engine/nav.

## Evidence (Linux container; real runs)
- Full build `ninja`: OK.
- CTest non-GPU labels: 780/781 passed; only `aiverse_net_tests` failed (IPv6 UDP echo, no IPv6 in the container, same
  as stage 44). `aiverse_tests` 279300 checks, 0 failed.
- Path parity: `spatium_path_search_migration_golden` (aiverse_tests) and the planet world hash in
  `gen_planet_world_players` use golden values recorded from the pre-migration game code and pass after the migration;
  `spatium_path_migration45` gave identical hashes compiled against main b8a7edbe headers and the migrated headers
  (5/5 families); `library_voxel` compares the new voxelPath with the verbatim old one; `GEN_GOLD_*` unchanged.
- New CPU tests `spatium_queries45`, `spatium_structures45`, `spatium_path_migration45` pass (also g++ ASan/UBSan).
- `aiverse_spatium_gpu_vulkan` (lavapipe) and `aiverse_spatium_gpu_gles` (llvmpipe, `EGL_PLATFORM=surfaceless`): full
  runs exit 0, every stage 45 fixture PASS (integer twins bit-identical; float twins conservative supersets or within the
  documented tolerance) plus all earlier fixtures.
- Site check 0 errors, skills catalog OK, feature gate 0 errors.

## Limits / not run
- Metal shaders not compiled; Mac quick gate and Android Vulkan not run (no device from the container).
- GPU Delaunay is the per-point fan formulation for up to ~16k points; GPU GJK/EPA returns status 3 (CPU fallback) for
  rare indeterminate pairs; GPU graph fields cover the unlimited-budget case (budgeted partial searches stay on CPU).

## Next
Metal/Android validation by the Mac thread; wire GPU graph fields into MapGrid flow fields where many goals are shared.
