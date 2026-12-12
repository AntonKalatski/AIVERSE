# modeling-library — Stage M1 handoff (SDF volumes + GPU twin of field evaluation)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commits `7b94a73b` (M1a, CPU) and
`cb1069ed292a8652d65eca192f8005d61b013643` (M1b, GPU twin). Target 4.1.0; landing held until 4.0.0 is tagged.

## What changed

- `libraries/include/aiverselib/modeling/SdfField.h` (new): the compiled volume field program (`SdfProgram`,
  `SdfOp`, `evaluateSdf`, CPU twin reference `sampleSdfLattice`). Legacy sphere/box/cylinder/density/noise/hard
  booleans keep their exact formulas; new exact primitives `roundedBox`, `capsule`, `torus`, `cone`, `ellipsoid`
  (bound), `plane`, `mesh` (baked with `engine/bake/MeshDistanceGrid.h`), smooth booleans (radius `k`), `shell`,
  `offset`; frames `rotation`, `mirror`, `repeat`, `twist`, `bend`.
- `libraries/modeling/VolumeCsg.cpp`: compiles fields into the program; resolution 4–512. Up to 64 cells the dense
  path is unchanged (legacy documents verified bit-identical against main with a side-by-side harness: 22986 and
  31050 vertices identical). Above 64: 16-cell bricks, Lipschitz skipping (`skipEmpty`), vertex welding.
- `libraries/include/aiverselib/modeling/GpuSdfField.h` (new): GPU twin (Vulkan / GLES 3.1 / Metal, one body),
  catalog `modeling.sdf_field` Tolerance (`2e-4 + 2e-5 |v|`). Noise uses GpuNoise `latticeSample` (bit-identical
  lattice). Scratch buffer instead of dynamically indexed private arrays (Adreno). Surface extraction is
  `GPU-TWIN: exempt` (catalog `modeling.volume_mesh`, reason in `VolumeCsg.cpp` and `docs/modeling.md`); a
  field-agnostic GPU mesher moves to M2.
- Studio web volume editor lists the new operations; Document catalog `volumeFields` / `volumeFieldFrame`.
- Docs: `docs/modeling.md` (M1 table, GPU twin, plan row), `docs/compute-gpu.md` (modeling section).

## Tests (real, Linux GCC Release, container)

Record `docs/evidence/modeling-library-m1-cb1069ed.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog|compute_gpu_vulkan|compute_gpu_gles` 10/10 PASS — includes `modeling_volume_fields` (27 checks:
volumes vs closed forms, smooth booleans, frames, mesh fields, skip == full at 160, 120/200-cell volumes),
`compute_gpu_vulkan` on lavapipe and `compute_gpu_gles` on llvmpipe (modeling field parity 260924 nodes, max error
1.2e-6). Static: check_twin_catalog OK (72), check_layers OK, check_feature 0 errors, check_contracts 0, genre and
numeric guards unchanged. studio-web `tsc --noEmit` passes.
NOT RUN: `compute_gpu_metal` (Mac gate via coordinator), Android, Windows, full suite.

## Next

M2 mesh operations (bevel/chamfer, extrude, loop cut, solidify, remesh, decimate) and a field-agnostic GPU surface
extraction twin (marching tetrahedra on float samples, normals from samples) so `modeling.volume_mesh` gets a twin.
