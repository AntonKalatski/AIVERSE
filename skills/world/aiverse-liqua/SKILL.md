---
name: aiverse-liqua
description: Use AIVERSE LIQUA for volumetric particle liquids - water in vessels, jets and fountains, oil, honey, mud and lava flowing over geometry, floating bodies, hand-over into NEREID water, liquid surface rendering.
---
# LIQUA — volumetric liquids

## When to activate
Liquid that has volume and flows: water poured into a cup or tank, a jet or fountain, a dam break, oil or honey,
mud sliding down a slope, lava that cools into crust, bodies floating or sinking in a liquid. Not for rivers, lakes
and the ocean surface (NEREID, `aiverse-nereid-water`), gas and smoke (AETHER) or sand (GRANULAR).

## Canonical code and API
- Solver: `engine/fluid/Liqua.h` (`LiquaSolver`, `LiquaParams`, `liquaPreset`, `BasicLiquaEmitter`, `setSdf`,
  `setBodies`, `bodyImpulse`). Position Based Fluids, deterministic in the fixed-point numeric mode.
- GPU twin: `engine/fluid/GpuLiqua.h` (`GpuLiquaSolver`), bit-exact with the CPU solver in the deterministic mode.
- ECS: `engine/fluid/LiquaEcs.h` components `LiquaVolume`, `LiquaEmitterLink`, `LiquaDrainLink`, `LiquaBodyLink`;
  `engine/fluid/LiquaInstall.h` `install(sim)` once in `Simulation::setup`. NEREID hand-over:
  `engine/fluid/LiquaNereid.h` `installNereidHandover(sim)` + `LiquaNereidLink`. Particle zones:
  `engine/fluid/LiquaZone.h` `installZones(sim)` + `LiquaZone`; camera zones: `GameLiquidCameraZones` (game view).
- Scene data: `engine/fluid/LiquaData.h` — the map's `"liqua"` section (`liquaParseSection`, `liquaSpawn`,
  `liquaRun` headless preview). Format in `docs/liqua.md`.
- Rendering: `engine/fluid/LiquaRender.h` (`LiquaRenderer`: `upload` -> `prepare` outside passes -> `composite`
  inside the scene pass; target `AIVERSE::fluid_render`). Box3D bodies: `engine/fluid/LiquaBox3D.h` (float mode).
- CMake: `AIVERSE::fluid` (header-only core), `AIVERSE::fluid_render`.

## Agent workflow (MCP, open map)
1. `liqua_presets` — material presets and fields that may be overridden.
2. `liqua_set {"volume": {...}}` — add or replace a volume by id; errors name the field, nothing changes on error.
3. `liqua_preview {"id": "...", "seconds": 2}` — run it headless: particles, emitted, drained, frozen, height,
   extent, speed, temperature, hash. Adjust and repeat.
4. `liqua_list`, `liqua_get`, `liqua_delete`. All edits go through the map history (Undo/Redo).
5. Looks and ground: `"terrain": true` makes the game map's ground (heightfield) the liquid's floor (fills stop at
   it; the headless preview has no map and ignores it). `"render": {"walls": true}` draws the container as glass,
   `"resolution": "half"` renders the surface at half resolution (default `auto`: half on the web and phones).
   Drains act once per tick, after the tick's substeps (a GPU game runs those substeps in one GPU frame).
6. No container: `"bounds": "open"` removes the six walls; liquid flows wherever the ground and bodies let it.
   `box` then only places the fills and the origin. Particles past `"limit": {"lo": [...], "hi": [...]}` are
   removed (counted as `lost` in `liqua_preview`); without `limit` the game uses the map size (y: box -16 .. +64 m).
   Use it with `"terrain": true` (or bodies), otherwise the liquid falls until the limit. Not with `render.walls`.
7. Particles only near the camera, NEREID mesh beyond: an open volume with `"zone": {"radius": 3, "depth": 1,
   "follow": "camera"}` and no fills/emitters. The game view runs it view-only (never in the simulation) around the
   camera's ground point, filled from the map's NEREID water (`"terrainWaterSource": "nereidWater"` surfaces) or
   from `zone.level`; particles leaving the zone go back. `"follow": "fixed"` + `"center": [x, z]` puts a zone in the
   simulation (deterministic, `LiquaZone` component; C++ may set `LiquaZone::follow` to an entity). `liquaPreview`
   of a zone uses its `level` (reports `zoneSpawned` / `zoneReturned`). Keep zones small on the web (h 0.5,
   radius 3: about 2500 particles).

```json
{"volume": {"id": "fountain", "box": {"lo": [0,0,0], "hi": [2,1.5,2]},
  "materials": [{"preset": "water"}],
  "emitters": [{"position": [1,0.2,1], "velocity": [0,3,0], "radius": 0.06}],
  "drains": [{"lo": [0,0,0], "hi": [2,0.05,2]}]}}
```

## Minimal C++20 usage
```cpp
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/LiquaInstall.h"
aiverse::fluid::install(sim);                      // in setup
std::vector<aiverse::fluid::LiquaVolumeDesc> vols; std::string err;
if (aiverse::fluid::liquaParseSection(map["liqua"], vols, err))
    for (auto& d : vols) aiverse::fluid::liquaSpawn(sim.world(), d, /*nereidInstalled*/ false);
```

## Do not cross these ownership boundaries
- NEREID owns surface water; LIQUA hands particles over, never simulates a lake. SPATIUM owns the neighbour grid
  (do not write another). Spray and foam are SpectraFX; bloom and full-screen effects are PRISMA.
- LIQUA never moves bodies: their owner applies `LiquaBodyLink::impulse` (Box3D bridge in float mode).
- Rules in `docs/agents/liqua.md` (area file) are binding for engine changes.

## Acceptance checklist
- CTests (run with `ctest -R liqua`): liqua_cpu, liqua_ecs, liqua_nereid, liqua_data, liqua_box3d (physics build);
  GPU twins compute_gpu_vulkan / compute_gpu_gles / compute_gpu_metal; frames liqua_render_vulkan / liqua_render_gles /
  liqua_render_metal.
- Visible changes need real captured frames; never claim an unrun backend.
