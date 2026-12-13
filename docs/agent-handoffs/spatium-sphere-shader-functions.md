# Handoff — SPATIUM sphere grids: shared shader functions, faster bakeSphereSteps

Asked 2026-12-12 by the NAV thread (via the coordinator) for planet navigation on stages 48/49.

## Changed
- `engine/spatial/GpuCubeSphere.h`: `gpuCubeSphereFunctions(metal, warp)` exports `cubeSphereCellFromDir`
  (CUBE_SPHERE_TABLES expands to the table argument on Metal, nothing on GLSL). GpuCubeSphere's kernel calls it.
- `engine/spatial/GpuGeodesicSphere.h`: `gpuGeodesicSphereFunctions(metal, centres, faces, first, adj)` exports
  `geodesicCellFromDir` (GEODESIC_TABLES). GpuGeodesicSphere's kernel calls it.
- `engine/spatial/SphereTopology.h`: `bakeSphereSteps` caches centres (one cellCentre per cell);
  `sphereCentreChord`; `sphereIsqrtU128` fast path below 2^52 (double estimate + exact integer correction, same
  result everywhere). Shader bodies unchanged, so existing GPU results are the same.

## Evidence (Linux x64, this container)
- cube(96) bake: 245 ms -> 18 ms, FNV hash of {to, cost} unchanged (628681da41db479b).
- `spatium_topology49` (GCC -Werror, ASan/UBSan): baked table == neighbours + stepChord for every step; isqrt fast
  path == bit-by-bit reference on 200000 values incl. near squares and 2^52 edges.
- `AIVERSE_SPATIUM_GPU_ONLY=48` and `=49` on lavapipe and llvmpipe: PASS, incl. new caller kernel using both
  function sets with renamed tables (20000 directions, cube(96) + geodesic(40)).
- numeric_mode_debt, genre, layers checks: OK.

## Not run
- Metal and Android for the refactored kernels.
