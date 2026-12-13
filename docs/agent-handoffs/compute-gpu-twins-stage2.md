# compute-gpu-twins — Stage 2 handoff (grid fields)

Owner: ecs. Branch `claude/project-thread-5ds60o`, stage commit 21ad4ecb08bfc3ef0c3ab2a6bb4a837e9596178c.

Done:
- `libraries/include/aiverselib/algorithms/GpuGridFields.h`: bit-identical GPU twins of `gridSquaredDistance`,
  `gridSignedSquaredDistance` (same separable lower envelope per row then per column, exact int32), `gridPropagate`
  (same Jacobi passes), `volumeDistance` / `volumeFloodFill` / `volumeComponents` and `gridComponents`
  (min-relaxation to the unique BFS distance / smallest-index label, per-pass change flags).
- `gridWatershed`: `GPU-TWIN: exempt` (key not monotone under extension; only the CPU priority order defines the
  result). Comment in GridWatershed.h, reason in docs/compute-gpu.md.
- Fixture `tests/render/compute_gpu_grid_fixture.h` (EDT 1x1 .. 4096x64 incl. no seeds, propagate 0..255 passes in
  4/8 connectivity, volumes 24x20x16, 64x48x1, 9x7x30 in 6/18/26 connectivity). Catalog `grid` 0.4.0, skill
  `aiverse-grid`, docs/compute-gpu.md.

Tests (real, on the stage commit):
- docs/evidence/compute-gpu-twins-s2-vulkan.json (lavapipe) and compute-gpu-twins-s2-gles.json (llvmpipe): PASS.
- NOT RUN: Metal, Android, Mac quick gate (requested from the coordinator).

Next: stage 3, BC texture encoding (render/TextureBcEncode.h encodeLevel).
