# NAV stage 3 — sparse 3D volumes and planets (integration handoff)

Branch: claude/project-thread-c2bfou. Stage handoffs: nav-stage3a.md (hierarchy + SVO adapter), nav-stage3b.md
(3D flow fields), nav-stage3c.md (volume Theta*), nav-stage3e-planet.md (planets). Foundation and plan:
nav-stage3-volume-initial.md.

## What landed
- engine/nav/SparseNavVolume.h: shared sparse brick walkability source (+ sparseNavFromOctree, sparseNavChangedBricks).
- SparseVolumeHierarchy.h / GpuSparseVolumeHierarchy.h, SparseVolumeFlowField.h / GpuSparseVolumeFlowField.h,
  SparseVolumeAnyAngle.h / GpuSparseVolumeAnyAngle.h.
- SphereNavigation.h / GpuSphereNavigation.h over spatial::SphereCellTopology (CubeSphereTopology, GeodesicSphere);
  CellRouteGraph.h (route bakers moved unchanged out of GpuCellSearch.h).
- Tests: tests/libraries/nav_sparse_hierarchy.cpp, nav_sparse_flow.cpp, nav_sparse_anyangle.cpp, nav_sphere.cpp;
  GPU fixtures tests/render/nav_gpu_sparse_{hierarchy,flow,anyangle}_fixture.h, nav_gpu_sphere_fixture.h.
- docs/nav.md sections "Large sparse 3D volumes" and "Planets"; skill aiverse-nav; roadmap nav-sparse-volume and
  nav-planet done (Linux / Vulkan / GLES verified, Metal and Android ahead).

## Evidence (merged tree d216f1c4, includes origin/main as of the merge; Linux x64 GCC Release, cloud container)
- `ctest -L NAV -j4`: 100% tests passed, 0 failed out of 16 (incl. nav_sparse_hierarchy, nav_sparse_flow,
  nav_sparse_anyangle, nav_sphere, nav_volume, nav_gpu_vulkan on lavapipe, nav_gpu_gles on llvmpipe).
- GPU runner lines: sparse hierarchy parity PASS (125 queries), sparse flow parity PASS (22 fields, bit-identical),
  sparse any-angle parity PASS (200 searches, 2464 line walks), sphere PASS (A* 80, flow 12, HPA* 32, line walks 1933,
  smoothing 24 identical).
- Genre check: exit 0 (only the pre-existing debt entry).

- Numeric mode gate (main 86a30a2b): SphereNavigation.h uses Fixed::fromRatio(v, 2^16) (exact) instead of fromRaw;
  check_numeric_mode.py ok, ctest numeric_mode_debt passed; ctest -L NAV 16/16 again on the re-merged tree.

## Not run / limits
- Metal (aiverse_nav_gpu_metal), Mac quick gate, Android: pending, requested via the coordinator (Mac thread).
- Game golden tests not rebuilt: engine/game untouched; the moved route baker is used by the GPU cells fixture, which
  passes.
- Limits per stage handoffs: GPU flow field about 8191 bricks and needs a bounded region; HPA* not voxel-optimal
  (mean x1.11); sphere HPA* graph rebuilt fully after any change; skipping is per 8^3 brick.
- SPATIUM requests (from the planet stage): expose cube-sphere / geodesic cellFromDir as GLSL functions; cache cell
  centres in bakeSphereSteps (step baking dominates the cube-sphere bake time).

## Next
Mac gate on main after the squash; then MCP/Studio exposure if the user wants it.

## Follow-up: fused sphere line kernels (after SPATIUM main 37c4c1fd)
- GpuSphereLines: kernels LineCube / LineGeodesic (encodeCube / encodeGeodesic) replace Samples + SPATIUM cellFromDir
  dispatch + Walk; one thread per query calls gpuCubeSphereFunctions / gpuGeodesicSphereFunctions inline, no sample
  slot buffers. The geodesic kernel reuses the cell-centres buffer as the geodesic centres table (fixture checks
  packGpuGeodesicSphere centres == packGpuSphereCentres); 7 storage buffers.
- Evidence (Linux, lavapipe / llvmpipe): ctest -L NAV 16/16, numeric_mode_debt passed; sphere fixture line walks
  1933 and smoothing 24 identical. Metal not compiled here (macro CELL_FROM_DIR uses the *_TABLES argument macros).
