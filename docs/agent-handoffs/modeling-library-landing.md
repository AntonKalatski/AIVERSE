# Modeling library M0-M8: landing into main (4.1.0)

- Branch `claude/project-thread-c1zkqs`. Merged `origin/main` after the v4.0.0 tag (35391c0a, then f4b9c000).
- Main's Caverns GPU mesh rewrite (edge-vertex pipeline, 4.1 Adreno work) removed the emit kernel that
  `GpuVolumeMesh` reused. Commit cb5003fe on the branch ports it: `quantize` -> Caverns `kCount` / `kEdgeMask` ->
  CPU `gpuCavePrefix` / `gpuCaveEdgeTable` -> Caverns `kEdgeVerts` with the gradient probe on the volume lattice
  (`mdlProbe`) and samples beyond +-2e7 um flagged as ties -> Caverns `kEmit` -> `gpuVolumeMeshCompact` (CPU sampler
  `volumeMeshSample`, the same as `volumeCsgGeometry`). Paths: `libraries/include/aiverselib/modeling/GpuVolumeMesh.h`,
  `tests/render/compute_gpu_modeling_fixture.h`, `docs/compute-gpu.md`, `docs/modeling.md`.
- Evidence: `docs/evidence/modeling-library-landing-f7c869e4.json` (16/16: 13 modeling ctests plus surface proxy,
  `compute_gpu_vulkan` on lavapipe, `compute_gpu_gles` on llvmpipe). The volume mesh now measures identical to the CPU
  (positions and normals 0 error) on both; catalog check stays Tolerance.
- `compute_twin_catalog` fails on main itself (`engine/render/ModelTextureBudget.h` exempt marker not in the catalog,
  from 92fec565); not part of this branch.
- Devlog `docs/devlog/entries/2026-12-12-modeling-library.json` with frames from `aiverse_cpu_capture` on the example
  GLBs (`AIVERSE_MODELING_DUMP_DIR` now also writes `.glb`). Roadmap `modeling-library` done; nine 4.1.0 directions
  planned in the studio system.
- Not run: Metal (compute_gpu_metal for modeling.sdf_field / volume_mesh / mesh ops), Android, Windows, Studio
  native host build.
- Next: squash into main on the user's card, then M9 curves, M10 bevels/symmetry/snapping, M11 joints.
