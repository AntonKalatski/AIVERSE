# Adreno: SDF bake passes and CPU cave meshes for 4.0 — handoff

Branch `claude/project-thread-cj6lt0`, base main 6bdfc10e. Release blocker for 4.0: `compute_gpu_vulkan` lost the
device on Galaxy A05s (Adreno 610) with KGSL timestamp timeouts (dispatch too long), not compile errors.

- SDF bake passes (patch prepared on the phone run): `GpuSdfParams::range` (first, end sample; 0 = all) in
  `engine/spatial/GpuMeshSdf.h`; `GpuMeshDistanceGrid::passCount` / `encode(d, job, b, pass)` with 32,768 samples a
  pass in `engine/bake/GpuMeshDistanceGrid.h`; `tests/render/compute_gpu_bake_fixture.h` submits the passes. The
  SPATIUM mesh SDF test (range 0) is unchanged in behaviour.
- Caves: `GpuCaveMesh::meshSupported` (false when the device name contains "Adreno"); `gridValues`,
  `countTriangles`, `emitTriangles` refuse to encode there. No runtime caller uses `GpuCaveMesh` (tests only), so
  runtime caves already mesh on the CPU. `tests/render/compute_gpu_cave_fixture.h` checks point density and then
  prints `COMPUTE GPU caves PASS (point density only; chunk mesh SKIP on <device>: CPU caves)`.
- Docs: docs/compute-gpu.md (bake passes, Adreno cave note), docs/agents/caverns.md; roadmap item
  `terraweave/caverns-gpu-mobile` (planned, 4.1.0).

Tests (real, Linux): `aiverse_compute_gpu_vulkan` on lavapipe PASS (SDF bake all 8 cases incl. transformed torus 64^3
in passes, caves full mesh path unchanged: 7 chunks bit-identical samples and positions); `aiverse_compute_gpu_gles` on
llvmpipe (EGL surfaceless) PASS. `python3 tools/site/build.py check` 0 errors.
NOT RUN: Android A05s (expected: SDF bake PASS, caves mesh SKIP), Mac Metal gate.

Next (4.1.0): per-edge-vertex emit kernels, int32 fast paths in `cavField`, CPU tie and normal finishing so the mesh
is bit-identical to the CPU; then lift `meshSupported` on Adreno after a phone run.
