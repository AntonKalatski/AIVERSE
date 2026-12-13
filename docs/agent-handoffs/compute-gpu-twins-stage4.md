# compute-gpu-twins — Stage 4 handoff (map generation)

Owner: ecs (engine/game/gen touched). Branch `claude/project-thread-5ds60o`, stage commit adc34427b9b339723960c353f152883970d6422b.

- `engine/game/gen/GpuGen.h`: `GpuGenNoise` (GenNoise valueNoise2, gradNoise2, gradNoise3, fbm2, fbm3 with
  octaves, gain, ridged mix, domain warp, value basis) and `GpuGenDistance` (capped 8-neighbour distance). Both
  bit-identical; one kernel body for Vulkan, GLES 3.1 and Metal.
- `distanceTo` moved out of GenTerrain.cpp unchanged into `engine/game/gen/GenDistance.h` (`distanceToSources(w, h,
  src, cap)`); GenTerrain calls it. Checked against the old function on 2000 random grids (sizes 1..90, cap 0..39):
  identical. GenTerrain.cpp object rebuilt; maps unchanged by construction (same code, same order).
- Generic int64 GPU helpers moved from GpuNoise.h into `engine/core/GpuInt64.h` (`kGpuInt64Functions`), shared by
  both noise twins (engine code cannot include libraries).
- Limits (gpuGenNoiseParams / gpuGenNoiseFits): octaves 0..30, gain <= 65536, |coordinate| < 2^32.
- Docs: docs/compute-gpu.md "Map generation"; skill aiverse-map-generation.
- Not twinned (out of scope or rare): the rest of the generator's stages (erosion, rivers, lanes, city layout) are
  control-heavy sequential passes run once per map; the planet faces call fbm3, which the twin covers.

Tests (real, on the stage commit): docs/evidence/compute-gpu-twins-s4-vulkan.json, compute-gpu-twins-s4-gles.json
PASS (22784 noise points over 14 configurations, 6 distance grids, all bit-identical; stages 1-3 fixtures still pass).
NOT RUN: Metal, Android, Mac quick gate, full aiverse_tests gen golds (build in progress at handoff time).

Next: stage 5, moves of the baker's MeshDistanceGrid into spatial MeshSdf and lib Voronoi onto Delaunay2 (needs the
SPATIUM thread's agreement through the coordinator).
