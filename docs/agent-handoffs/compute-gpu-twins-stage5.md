# compute-gpu-twins — Stage 5 handoff (SDF bake GPU path; Voronoi)

Owner: ecs (engine/bake touched; SpectraFX area note added). Branch `claude/project-thread-5ds60o`, stage commit
2dceb287c1ae557200ccbfd856c5fe8a2bed1b28. No file in engine/spatial or engine/nav changed.

Audit item 5 planned two moves into SPATIUM. What was done instead, and why:

- Mesh SDF bake: the baker is double precision with solid-angle winding, a work budget and stats; SPATIUM MeshSdf is
  float with pseudonormal sign and no budget. Replacing the CPU bake would drop those features and change baked
  values, so the CPU bake stays the reference and the GPU path reuses SPATIUM's existing `GpuMeshSdf` kernel (no new
  distance kernel). `engine/bake/GpuMeshDistanceGrid.h`: prepare / upload / encode / finish.
  `GPU-TWIN: exempt — baked output, not sim state; tolerance-verified` (header, docs/compute-gpu.md,
  docs/agents/spectrafx.md).
- Validation and lattice placement moved into `prepareMeshDistanceGrid` (MeshDistanceGrid.h), shared by both paths.
  The CPU bake was checked against the previous header on 5 meshes (samples, error strings, work stats, budget
  failure path): identical.
- lib `Voronoi.h`: no engine callers, double API; moving it onto integer Delaunay2 would quantize sites and change
  results. Marked `GPU-TWIN: exempt` with the GPU alternatives (Delaunay2/GpuDelaunay2, JumpFlood).

Tests (real): docs/evidence/compute-gpu-twins-s5-vulkan.json, compute-gpu-twins-s5-gles.json PASS. SDF bake max error
<= 2.9e-7 of the lattice extent (tolerance 2e-6) over 8 meshes up to 64^3; stages 1-4 fixtures still pass.
NOT RUN: Metal, Android, Mac quick gate; aiverse_vfx_graph_runtime_tests (CPU bake regression) pending a build.

Next: stage 6, flat fog of war (engine/game/Vision.cpp).
