# Caverns GPU mesh for mobile GPUs, bit-identical (4.1.0) — handoff

Branch `claude/project-thread-cj6lt0` (after the 4.0 fallback squash, main 76fcc921). Lands in main after the 4.0
tag and an A05s run (user: GPU cave fix goes to 4.1).

- `engine/render/TerraWeaveCavernsGpuMesh.h` rebuilt:
  - `cavField`: int32 paths for the chance roll (2^32 % 1000 = 296), jitter, floor division, the Q16 projection
    (16-step division) and the final division by 2r; int64 fallback otherwise. Shared coordinate mixes per cell.
  - Kernels: Points, Grid (window), Count, EdgeMask (per node, 7 directions), EdgeVerts (per crossing edge,
    window; position, tie flag, integer gradient), Emit (per cube, references only). Max 4 buffers (GLES).
  - Host: `gpuCaveEdgeTable`, `gpuCaveCompact(field|settings, key, resolution, spacing, edges, tris, total, &ties)`,
    `kGridPassSamples` 8192, `kEdgePassVertices` 2048, `passCount`. `meshSupported` = `supported` again (no Adreno
    exclusion) — confirm on the A05s before landing.
- `engine/world/TerraWeaveCavernsMesh.h`: `kCaveCorners`, `kCaveTetra`, `caveMeshVertex`, `caveEdgeVertex`,
  `caveFacetDegenerate` extracted from `generateCaveMeshSampled` (no behaviour change).
- `tests/render/compute_gpu_cave_fixture.h`: mesh compared with memcmp per vertex; windows exercised; one-dispatch
  32^3 chunk added; point field also beyond int32 on x / z; per-chunk timing printed.
- Catalog `caverns.mesh` BitExact; docs/compute-gpu.md, docs/agents/caverns.md, caverns skill, feature manifest note.

Tests (real, Linux):
- `aiverse_compute_gpu_vulkan` lavapipe PASS (all twins). Cave part alone: old 101.7 s, new 4.5 s (one more chunk).
  Every sample, vertex and normal identical; 8,534 tie vertices finished on the CPU.
- `aiverse_compute_gpu_gles` llvmpipe (EGL_PLATFORM=surfaceless) PASS, whole runner 8.1 s.
- `terraweave_caverns_mesh_test`, `terraweave_caverns_entrances_test` PASS; FNV hash of 14 CPU chunks equal before
  and after the CPU extraction. `check_twin_catalog.py` OK, `check_feature.py` 0 errors.
- Android A05s (Adreno 610), 13e3d6bd, via coordinator: `compute_gpu_vulkan` exit 0, all twins PASS, caves
  bit-identical. Per chunk (CPU reference included): dense 16^3 806-938 ms, dense 32^3 in 9 edge windows 5814 ms,
  default 24^3 727 ms, dense 32^3 at {1,0,-1} in one dispatch per stage 5213 ms (no device loss). The "one
  dispatch" chunk is a different chunk from {0,0,0}, hence other counts. Window defaults kept.
- Mac M3 Ultra (x86_64 Rosetta Debug), 13e3d6bd, via coordinator: `compute_gpu_metal` MSL compiled, exit 0, twins
  PASS, caves bit-identical with the same counts as the A05s (32^3 windowed 6574 ms incl. Debug CPU reference).
All gates run; lands after the 4.0 tag.

Next: Mac Metal + A05s via coordinator; tune the window sizes from the phone timings; squash to main after 4.0 tag;
flip roadmap `terraweave/caverns-gpu-mobile` to done with a devlog entry.
