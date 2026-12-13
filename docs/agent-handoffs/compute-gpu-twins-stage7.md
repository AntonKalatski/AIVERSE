# compute-gpu-twins — Stage 7 handoff (cave density and mesh)

Owner: ecs (new render-side file per caverns GPU ownership rule; no Caverns CPU file changed). Branch
`claude/project-thread-5ds60o`, stage commit fde618af5c1d29e12010120d5257339f025314ba.

- `engine/render/TerraWeaveCavernsGpuMesh.h` `GpuCaveMesh`:
  - `field` (points) / `gridValues` (chunk lattice): bit-identical to `caveFieldCmUnchecked` (signed-centimetre
    authority).
  - `countTriangles` -> `gpuCavePrefix` -> `emitTriangles` -> `gpuCaveCompact`: `generateCaveMesh` layout and order.
    `GPU-TWIN: exempt — derived visual/collision geometry, not the authoritative field; tolerance-verified` (header,
    docs/agents/caverns.md, docs/compute-gpu.md): exact rational vertex rounding (CPU: double llround; may differ only on
    exact x.5 ties, flagged), float normals.
- The CPU mesh stays the producer; no streaming/publication path changed.

Tests (real): docs/evidence/compute-gpu-twins-s7-vulkan.json, compute-gpu-twins-s7-gles.json PASS. 8192 field points and
7 chunks (16^3..32^3, 0..32478 triangles): samples bit-identical, vertex positions identical, normals within 6e-8, 4743
tie-flagged candidate triangles (none differed). Stages 1-6 fixtures still pass.
NOT RUN: Metal, Android, Mac quick gate.

Next: stage 8, GPU lightmap baker (float, tolerance, explicit exemption), then stage 9 cloth parity.
