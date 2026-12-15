# LIQUA — volumetric liquids

LIQUA simulates liquid that has volume: water poured into a vessel, jets and fountains, oil and honey, mud sliding
down a slope, lava that cools into a crust, and bodies that float or sink in it. Rivers, lakes and the ocean stay
NEREID's; liquid that reaches a NEREID body joins it.

- Solver: Position Based Fluids on particles (`engine/fluid/Liqua.h`), deterministic in the fixed-point numeric
  mode, with a GPU twin (`engine/fluid/GpuLiqua.h`) that matches it bit for bit there (Vulkan, GLES, Metal).
- Materials: presets `water`, `oil`, `honey`, `mud`, `lava`; viscosity follows temperature, lava freezes below
  its solid temperature, mud stops below a yield speed.
- Geometry: the container box, static solids as a signed distance grid, moving spheres and boxes that receive
  buoyancy and drag impulses (Box3D bridge in the float mode).
- Rendering: smooth screen-space surface with refraction, absorption, opaque mud and glowing lava crust
  (`engine/fluid/LiquaRender.h`).

## Scene format: the map's `liqua` section

```json
"liqua": { "volumes": [ {
  "id": "vessel",
  "box": { "lo": [0, 0, 0], "hi": [0.8, 0.6, 0.4] },
  "h": 0.1, "spacing": 0.5, "substeps": 2, "iterations": 3,
  "gravity": [0, -9.81, 0], "ambient": 20, "density": 1000,
  "materials": [ { "preset": "water" }, { "preset": "lava", "coolRate": 0.3 } ],
  "fills":    [ { "lo": [0, 0, 0], "hi": [0.3, 0.3, 0.4], "material": 0 } ],
  "emitters": [ { "position": [0.7, 0.45, 0.2], "velocity": [-1, 0, 0], "radius": 0.05, "material": 1, "temperature": 1150 } ],
  "drains":   [ { "lo": [0, 0, 0], "hi": [0.05, 0.05, 0.4] } ],
  "nereid": true,
  "render": { "radius": 0.03 }
} ] }
```

| Field | Meaning |
|---|---|
| `id` | unique name, `A-Z a-z 0-9 _ -`, up to 48 characters |
| `box` | container in world metres; particles never leave it |
| `h` | kernel radius in metres (default 0.1); particles sit `spacing * h` apart (default 0.5 -> 5 cm) |
| `substeps` | solver steps per simulation tick, 1..8. In a game the steps always add up to one tick, so liquid keeps game time; without the field the count keeps a step near 1/120 s (6 at 20 ticks/s). The headless preview uses 2 steps of 1/120 s |
| `iterations` | density constraint iterations per step (default 3) |
| `materials` | up to 8; `preset` plus optional overrides `viscosity`, `viscosityCold`, `hotTemp`, `coldTemp`, `cohesion`, `coolRate`, `diffusion`, `solidTemp`, `yieldSpeed`, `solidifies` |
| `fills` | boxes filled with liquid at rest spacing at start (`material`, `temperature`) |
| `emitters` | nozzles: `position`, `velocity` (also the direction), `radius`, `material`, `temperature` |
| `drains` | boxes that remove liquid; they act once per tick, after the tick's substeps |
| `nereid` | hand liquid over to NEREID water bodies it reaches |
| `terrain` | `true`: the game map's ground (heightfield) is the liquid's floor; fills stop at it. The game samples the ground over the container every h/2 into a distance field (`liquaHeightSdf`). The headless preview has no map and ignores it |
| `render.radius` | particle radius for rendering, metres (default 0.6 * spacing * h) |
| `render.resolution` | `auto` (default: half on the web and phones, full elsewhere), `full` or `half`: resolution of the surface passes; the finest one asked for by a visible volume wins |
| `render.walls` | `true`: draw the container as glass (four walls and a floor) with a dark frame |
| `bounds` | `box` (default): the box is a closed container. `open`: no walls; the box only places fills and the origin, liquid flows over the ground and bodies wherever they let it. Neighbours are found in SPATIUM's hashed grid, so space is not limited by a grid size |
| `limit` | only with `open`: `lo`/`hi` in metres, must contain the box; particles past it are removed (`lost`). Without it the game uses the map size, y from box −16 m to box +64 m. The terrain distance field then spans the limit |
| `zone` | only with `open`, no `fills`/`emitters`: particles only in a vertical cylinder (`radius`, `depth` of water below the surface, `margin` for splashes) around `center` [x, z] (`follow: fixed`, in the simulation) or the camera's ground point (`follow: camera`, view-only: the game view runs it, the simulation never does). Filled from the NEREID water covering the centre (the map's `nereidWater` surfaces with `terrainWaterSource: nereidWater`) or from `level`; the zone's side and floor act as water at rest outside, particles that leave it are given back |

Up to 32 volumes per map and 64 fills, emitters and drains per volume. Invalid data is rejected with a message
that names the field.

## In the game

The standard game view draws every volume (`engine/view/game/GameLiquids.h`): `sceneFromSim` copies the particles
into `GameScene::liquids`, the view renders the surface inside the main pass and the scene depth hides liquid behind
geometry. Each material slot keeps the look of its preset (water, oil, honey, mud, lava); a slot without a preset
is drawn by its properties (solidifies: lava, yield speed: mud, cohesive and very viscous: honey, viscous: oil,
otherwise water). Between ticks particles move along their velocity, so liquid does not stutter at 20 ticks/s.
Example project: `demos/liqua-pools`: map 1 water fountain, mud dam and lava flow in glass containers, map 2
water and mud running down a heightfield slope (`terrain: true`), map 3 the same slope with `bounds: open`:
water and mud run out of their box down the whole slope.
Map 4 is a lake: the water is the NEREID surface, and only around the camera it becomes particles
(`zone.follow: camera`), so a lake of any size costs a few thousand particles.

## Studio and agents (MCP)

`liqua_presets`, `liqua_list`, `liqua_get`, `liqua_set`, `liqua_delete` edit the open map's section (undoable);
`liqua_preview` runs a volume headless for up to 10 seconds and reports particles, emitted, drained, frozen,
height, extent, speed, mean temperature and a state hash. Skill: `skills/world/aiverse-liqua/SKILL.md`.

## C++

```cpp
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/LiquaInstall.h"
#include "engine/fluid/LiquaNereid.h"

void setup(aiverse::Simulation& sim, const aiverse::Json& map) {
    aiverse::fluid::install(sim);
    aiverse::fluid::installNereidHandover(sim);       // optional, needs NEREID water persistence
    std::vector<aiverse::fluid::LiquaVolumeDesc> volumes;
    std::string error;
    if (!aiverse::fluid::liquaParseSection(map["liqua"], volumes, error)) throw std::runtime_error(error);
    for (const auto& v : volumes) aiverse::fluid::liquaSpawn(sim.world(), v, true);
}
```

Rendering each frame (presentation only):

```cpp
std::vector<aiverse::fluid::LiquaRenderParticle> particles;
aiverse::fluid::liquaRenderParticles(volume.solver, particles);
liquid.upload(particles);                 // after beginFrame
liquid.prepare(camera);                   // outside render passes
// inside the scene pass (its depth buffer hides liquid behind geometry):
liquid.composite(sceneFormat, sceneColorForRefraction);
```

Look knobs: `setClipBoxes` cuts the surface to world boxes (the volumes' bounds; the game view passes them), so
liquid stands flat at container walls; `setThicknessScale(liquaThicknessScale(spacing, radius))` corrects the
absorption for overlapping splats. In a `Renderer3D` scene call `requestOpaqueCapture()` before rendering and pass
`opaqueCaptureColor()` from the custom draw to refract the opaque scene. Opaque materials get world-space plates:
crust with glowing cracks on hot materials (lava), soft colour variation on cold ones (mud).

Bodies: add `LiquaBodyLink` (sphere or box) to an entity with a `WorldTransform`; after each tick apply
`impulse` / `angularImpulse` to the body (LIQUA never moves bodies itself).

## Limits

- One container box per volume (or `bounds: open` with a removal limit); liquid does not pass between volumes.
- Camera zones run on the CPU in the float mode in the game view (about 2500 particles at h 0.5 and radius 3 is
  fine on the web). The zone shows still water: the NEREID body's flow is not carried into the particles yet, and
  the particle surface sits slightly below the mesh level (PBF rest compression).
- Open volumes keep `box.lo` as their origin: positions must stay within about ±250 000 kernel lengths of it
  (h = 0.35 m: about 87 km), the limit is checked against that. The terrain distance field over a large limit is
  coarsened to about one million samples.
- The surface renderer needs a GPU with float render targets (RGBA16F); spray and foam are not drawn yet.
- In a game with a compute device (the standard client; `AIVERSE_COMPUTE=auto|cpu|gpu`) the solver steps run on
  the GPU twin when the compute policy finds it faster, with identical results in the deterministic mode; otherwise
  on the CPU. A tick's substeps run as one batch in one GPU frame (state uploaded once, emitted particles
  appended in command order, state read back once); volumes with floating bodies step one substep per frame.
- Up to about 100 000 particles per volume on the GPU path; the CPU path is meant for small vessels and tests:
  in a game it handles a few thousand particles per tick (about 1 ms per 1000 particles per step in the float mode,
  several times that in the deterministic mode).
- One splat radius per frame in the game view: the largest `render.radius` of the visible volumes.
