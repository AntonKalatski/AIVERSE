# compute-gpu-twins — Stage 6 handoff (flat vision)

Owner: ecs (engine/game touched). Branch `claude/project-thread-5ds60o`, stage commit
d7b6fa397c8353e9b90c75fe21863cb6682ef342.

- `engine/game/VisionLos.h`: `visionFlatLineOfSight` is the flat line-of-sight march moved out of Vision.cpp
  unchanged; `visionFlatRef` and the fast path's large-radius fallback (r > 96) call it. `visionFlatViewerCells`
  returns one viewer's seen cells in the reference's visiting order (LOS mode and cliff-level mode).
- `engine/game/GpuVision.h` `GpuVisionFlat`: one thread per sight-box cell, flags in the reference's order, so a caller
  replaying them viewer by viewer reproduces `vision` and the ordered `visibleCells`. Int64 heights on uvec2; C++
  truncating division written out (GLSL leaves negative division to the driver). Bit-identical.
- The vision system itself still runs on the CPU (fast path unchanged apart from the shared function). Planet vision
  has no twin yet (its walk is SPATIUM CubeSphere's).
- Docs: docs/compute-gpu.md "Flat vision", docs/terrain.md Vision section; skill aiverse-stealth-senses pointer.

Tests (real): docs/evidence/compute-gpu-twins-s6-vulkan.json, compute-gpu-twins-s6-gles.json PASS (720 viewers, 963588
box cells over 5 maps incl. heights beyond 32 bits, ellipses, cliff-level mode; stages 1-5 fixtures still pass).
Engine tests on the stage tree (aiverse_tests, Linux Release): `vision` filter 30 checks PASS (incl.
vision_fast_equals_reference_flat / _planet), `gen_` 388 checks PASS (map golds incl. planet world gold), `map` 538 checks
PASS; aiverse_vfx_graph_runtime_tests PASS (stage 5 CPU SDF bake regression). NOT RUN: Metal, Android, Mac quick gate,
full CTest.

Next: stage 7, caves density and marching tetrahedra (engine/world/TerraWeaveCavernsMesh.h).
