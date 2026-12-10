# SPATIUM stage 43 — every remaining private spatial copy moved

Branch `spatium-stage43` (stage commits `4db601a68f` 43a, `686f2a64a5` 43b, this handoff 43c), based on main
`e564f53ccb`.

## What moved
- `engine/spatial/MedianSplitHierarchy.h` — shared object-median hierarchy builder (preorder nodes, split at
  first+count/2, StableSort/Sort/NthElement). Owners keep node layouts and GPU ABIs. Migrated: `GiGpuBvh` (BLAS
  and source order), `GiGpuChunkBvhCache` TLAS, `GiChunkedGeometry`, `StaticShadowGeometry`
  (`StaticPointShadows.h`), LumaWeave `SdfBvh`, hybrid `SdfBvh`, `SdfCsgIndex`, `MacroSurfaceRayVirtualBvh`,
  `StrataSourceSeams.cpp`, bake `MeshDistanceBvh`, VIVID `SculptPickBvh`, `MorphLodSurface`, `HumanGroom`.
- `engine/spatial/FixedGridRay.h` — `walkFixedGridRay<Fixed>`; voxel picking (`VoxelQuery.h`) uses it with the
  former arithmetic, so replays are unchanged.
- `engine/spatial/SphereCellBins.h` — `StaticLightGrid` light bins.
- `GpuSceneCulling` Metal shader generated from `HomogeneousClipShader.h` (non-finite clip results stay visible).
- Stays with owners: GPU traversal shaders on owner node ABIs, triangle distance/winding/ray narrow phases.

## Evidence (Linux container; real runs)
- Full build `ninja -j2` of the stage tree: OK.
- CTest (non-GPU labels): 775/776 passed; only `aiverse_net_tests` failed (no IPv6 in the container, known).
  Includes `spatium_migrations_render` (verbatim legacy builders: nodes, triangle order, GPU packets, query
  stats, light bins byte-identical), `spatium_migrations_voxel` (20000 rays bit-identical), lighting GI/BVH
  suites, LumaWeave, STRATA seams, bake, VIVID human suites, `library_voxel`.
- Mutation check: splitting at (count+1)/2 makes `spatium_migrations_render` fail across all builders.
- `spatium_migrations_render` also compiled with g++ and clang++ `-Wpedantic -Werror`.
- `aiverse_spatium_gpu_vulkan` (lavapipe) and `aiverse_spatium_gpu_gles` (llvmpipe, `LIBGL_ALWAYS_SOFTWARE=1`):
  PASS, rays 3000/3000 bit-exact, HZB parity.
- `tools/site/build.py check` 0 errors, `tools/skills/catalog.py check` OK, feature gate 0 errors.

## Not run
- Metal (GpuSceneCulling MSL not compiled), Mac quick gate, Android Vulkan.

## Next
- Stage 44 (branch `spatium-stage44`): new algorithms (quadtree LOD, OBB, clustered lights, GPU PLOC/refit,
  CWBVH, JFA, sparse bricks, Delaunay, PVS, kd-tree, Welzl, ray packets, motion BVH, incremental SAP).
