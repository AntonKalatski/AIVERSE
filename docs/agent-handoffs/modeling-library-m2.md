# modeling-library — Stage M2 handoff (GPU surface extraction + mesh operations)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commits `dd0e2cd7` (M2a, GPU surface extraction) and
`4c0bc0f2cced3523933580d2741c66510bd88d30` (M2b, mesh operations). Target 4.1.0; landing held until 4.0.0 is tagged.

## What changed

- `libraries/include/aiverselib/modeling/GpuVolumeMesh.h` (new): GPU twin of volume surface extraction (catalog
  `modeling.volume_mesh`, Tolerance). Reuses the Caverns GPU mesh kernels (`kCount`, `kEmit`) unchanged, with an exact
  integer `quantize` kernel (float bits → llround(double(v)·1e6)) and the volume's trilinear lattice probe substituted
  for the cave-field normal probe (the substitution refuses to build if the Caverns body changes shape).
  `GpuSdfField` gained per-axis step and closed-boundary nodes; `sampleSdfLattice` matches.
- `VolumeCsg.cpp`: meshing split into `meshFieldProgram` (dense / bricks), mesh field baking into `bakeMeshField`;
  new `remeshVolume`.
- `libraries/include/aiverselib/modeling/MeshOps.h` (new, header-only CPU references): welded topology (CSR, boundary,
  normals), Taubin smoothing, displacement / offset along normals. `libraries/modeling/MeshOps.cpp` (new): modifiers
  `weld`, `smooth`, `displace`, `solidify`, `decimate` (meshoptimizer, linked when `aiverse_meshoptimizer_lod` exists,
  default on), `remesh`. `GpuMeshOps.h` (new): twins `modeling.mesh_smooth`, `modeling.mesh_displace`; decimate is
  `GPU-TWIN: exempt` (`modeling.mesh_decimate`, reason in MeshOps.cpp and docs/modeling.md).
- Catalog `modifiers` list, Studio web modifier defaults, docs/modeling.md modifier table, docs/compute-gpu.md, skill.

## Tests (real, Linux GCC Release, container)

Record `docs/evidence/modeling-library-m2-4c0bc0f2.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog|compute_gpu_vulkan|compute_gpu_gles` 11/11 PASS: modeling_mesh_ops (30 checks: determinism, closed
seams, Taubin keeps size vs Laplacian shrink, pinned boundary, solidify closes a sheet with area × thickness volume,
weld box → 8 corners, decimate ratio + volume, remesh volume, rejected parameters, catalog), modeling_volume_fields
(27), modeling_authoring, compute_gpu_vulkan (lavapipe) and compute_gpu_gles (llvmpipe): volume mesh samples and
positions bit-identical for dense 40/48/64 and 16-cell bricks, normals ≤ 1.8e-7, whole GPU volume area ≤ 1.8e-6;
smooth/displace/solidify offsets error 0. studio-web `tsc --noEmit` passes. Static: twin catalog OK (75), layers OK,
check_feature 0, contracts 0, genre/numeric guards unchanged.
NOT RUN: compute_gpu_metal (Mac gate via coordinator), Android, Windows, full suite.

## Next

M3: document v2 operation graph and parts library (reusable parametric parts, instancing, selection-based edits such
as face extrude / inset / bevel on selections).
