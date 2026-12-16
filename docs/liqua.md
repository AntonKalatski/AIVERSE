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

## Bounded lattice flow (5.0, F13 and F16)

Use the D3Q19 lattice to probe low-speed, single-phase flow through a sealed volume.
One simulation tick advances one lattice interval. Coordinates are zero-based, with x
varying fastest. The sides and static solid cells reflect incoming populations. Choose
a positive BGK relaxation rate up to 1. Smaller rates increase viscosity.
A failed init or seed leaves the prior state unchanged.

```cpp
#include "engine/fluid/LiquaLatticeEcs.h"

void installPulse(aiverse::Simulation& sim) {
    using namespace aiverse;
    using namespace aiverse::fluid;
    installLattice(sim);  // once in setup, including before restoring a save
    LiquaLattice box;
    if (!latticeInit(box, {9, 5, 3})) return;
    box.solid[4 + 9 * (2 + 5)] = 1;
    if (!latticeSeed(box, 2 + 9 * (2 + 5), Real::fromRatio(11, 10))) return;
    const auto id = sim.world().create();
    sim.world().add<LiquaLattice>(id, std::move(box));
}
```

Seed density in [0.5, 1.5], speed up to 0.1 cell per tick. Read density, momentum and
velocity with `latticeMoments(box.cells[i])` on fluid cells. The ECS component holds
19 populations and one solid flag per cell, up to 131072 cells. The CPU pass reuses
a second population array. Saves contain the shape, rate, solid flags and populations.

The same pulse can be run with `liqua_preview` using this complete argument object.

```json
{"lattice":{"size":[9,5,3],"source":[2,2,1],"probe":[3,2,1],"solid":[[4,2,1]],"steps":1}}
```

Inspect the probe density and velocity, total fluid mass and state hash. The default probe
is the source cell. Defaults are 8 steps, density 1.1 at the source, 1 elsewhere, and
omega 1. Preview accepts 0 to 256 steps, up to 128 per axis, 32768 cells and 1048576
cell updates. Supply this argument alone. The preview creates no scene data.

For device execution, initialize `GpuLiquaLattice<S>` from `engine/fluid/GpuLiquaLattice.h`,
upload `latticePack(box.cells)` and the uint32 solid mask, encode `step` during a compute
frame with a distinct same-size output, then swap buffers. Call `shutdown` before device
teardown. An optional `installLattice` runner may return true only after populating the
entire result from that tick. Returning false uses the original input on the CPU.
For passive smoke, set `"smoke":1` inside the example's `lattice` object. Inspect
`smoke` at the probe and total `smokeMass`. In native code call
`latticeSeedSmoke(box, index, Real::fromInt(1))` on a fluid cell. Seeds accept
zero through one unit. The optional mass vector follows the local flow and
diffuses across open cell faces. Closed faces block both processes. Air velocity
is unaffected by the marker. `liqua.lattice` v2 saves the marker and restores
v1 grids with the optional field disabled. CPU callers can pass an extra scratch
vector by pointer to `latticeStep` to avoid allocating on each tick.

On the GPU run `GpuLiquaSmoke<S>::step` with the previous populations, solid mask,
source and destination mass buffers (one packed scalar per cell). Swap both
tracer and fluid buffers after dispatch. The standard ECS runner keeps the
tracer on CPU when a host only supplies a population runner. Smoke here traces
motion in a bounded lattice. Gas chemistry, rendering and free surfaces remain
outside this API.

## FLIP and APIC water volumes (5.0, F14–F17)

Use `liqua_set` with the inner `volume` and add `"solver":"flip"` or `"solver":"apic"` inside it
to save the selection on the map. Omitting the field uses PBF. In Studio open
Liquids, select the set operation and edit the volume JSON. Inspect the active
method with `liqua_list` or the full saved description with `liqua_get`.
Undo, redo, save and reopen keep the chosen method. When using `liqua_preview`,
the outer `solver` argument temporarily overrides the volume selection. Change
it to `pbf` to compare the particle solver without editing the map.

```json
{
  "solver": "flip",
  "seconds": 0.1,
  "volume": {
    "id": "jet",
    "box": {"lo": [0, 0, 0], "hi": [0.6, 0.5, 0.4]},
    "materials": [{"preset": "water"}],
    "fills": [{"lo": [0, 0, 0], "hi": [0.2, 0.4, 0.4]}]
  }
}
```

With a map open, use `id` in place of `volume`. Preview allows 1 through 60 ticks
and 262144 cell steps across all substeps. Use one water material, no terrain,
a closed box and a positive wall clearance. Box dimensions must be integer multiples
of h to within 0.01 cell. Keep each axis within 64 cells, the grid within 16384
cells, and the particle count within 32768. The product of particle and cell
counts must fit 4194304. Unsupported FLIP and APIC previews return an error.

```cpp
#include "engine/fluid/LiquaFlip.h"
#include "engine/fluid/LiquaInstall.h"

void installWater(aiverse::Simulation& sim, aiverse::fluid::FlipWork<aiverse::Real>& scratch) {
    using namespace aiverse::fluid;
    install(sim, [&scratch] { return flipSubstep(scratch); });
}
```

For maps with a saved solver, use ordinary `install(sim)` to honor each selection.
The example hook above opts a host into FLIP even for unmarked eligible volumes.
Keep one scratch object alive per simulation and reinstall the same hook on load.
A refused custom hook batch rolls back and uses the standard PBF path. An explicitly
marked FLIP or APIC volume instead pauses with `solverBlocked` when a batch is refused
(for example a dynamic body is attached). Remove the incompatible input to resume.
The v5 archive stores the choice, blocked flag and affine matrices. A v4 save
retains its FLIP or PBF selection. Versions 1 through 3 resume as PBF.

For explicit control call `flipStep(solver, scratch, iterations)` directly and
check its return value. The default pressure projection uses 24 damped Jacobi
iterations, configurable from 1 through 64. Empty cells have atmospheric pressure.
For GPU execution upload `flipPack(solver)` and initialize `GpuLiquaFlip<S>`. Supply
five distinct buffers with 6 scalars per FLIP particle or 15 per APIC particle in src and dst, four
per cell in grid and one per cell in each pressure buffer. Encode `step` during
a compute frame, then swap src and dst. Call `shutdown` at teardown. The preview
uses the CPU. The opt-in device API requires the host to transfer results back.

### Affine particle transfer

Select `"solver":"apic"` in the same example, then run with `"solver":"flip"` to
compare. FLIP adds the pressure-induced change to particle velocity with a small
PIC damping term. APIC reconstructs the local velocity and its spatial gradient
from trilinear interpolation on staggered grid faces. It carries all nine gradient
coefficients forward, allowing neighbouring particles to describe a rotating or
shearing flow. The same pressure projection and capacity limits apply.

For a native standalone solver, call `solver.setApic(true)` before `flipStep`.
In a programmatically constructed scene set `LiquaVolumeDesc::apic` to true.
The builder enables the pressure-grid batch automatically. New particles receive
zero gradients. Removal moves a particle and its matrix together. The GPU layout
appends nine row-major coefficients after position and velocity. Scratch buffers
are reused across ticks and remain outside save files.

## F18 · shallow water via NEREID flood ports (5.0, native preview)

The [NEREID flood grid](../engine/world/nereid/NereidFloodRouting.h) owns the
ground heights, centimetre columns, signed velocities, obstructions, finite
external reservoir and routing. A LIQUA volume supplies or draws from that
same reservoir. Reuse the host's water bodies and flood ports. Do not run
a separate PHYSIS flood model over those cells.

During setup register the water, flood and LIQUA owners once, then add
the bridge between the particle step and the existing routing step.

```cpp
namespace nw = aiverse::lib::nereid;
nw::registerNereidWaterPersistence(sim);
nw::registerNereidFloodPersistence(sim);
aiverse::fluid::install(sim);
aiverse::fluid::installLiquaFlood(sim);
nw::addNereidFloodRoutingSystem(sim, "nereid.route", 50);
aiverse::fluid::LiquaFloodLink inlet;
inlet.volume = particles;
inlet.x = 0;
inlet.z = 0;
inlet.lipCm = 50;
sim.world().add<aiverse::fluid::LiquaFloodLink>(sim.world().create(), inlet);
```

See [the two-cell setup](../tests/fluid/liqua_nereid_test.cpp) for the matching
inflow and outflow ports, terrain step, direction switch and replay. Configure
the routing step duration to match the host tick. An inlet takes at most
`maxIntake` liquid particles of material zero below the higher of the level
and the inlet lip. Shared edges belong to the positive-side cell. Disabled
or zoned volumes do not exchange. Avoid overlapping legacy sink links.
For a nozzle set `release=true` and choose an outflow port. It emits at
most one particle per tick above the cell centre using the last NEREID XZ
velocity and `jetCmPerSec`. Keep that point in a clear region of the box.

All flood ports draw from the same external store. Do not expect dedicated
pairing, momentum or heat conservation. The exchange volume per particle
is the cube of rest spacing rounded to the nearest millimetre (1–1000 mm).
A whole column is `gridCm * gridCm * 1000` cubic millimetres. Smaller
balances persist in `carryMm3` on each link. Keep the link alive and the
spacing and grid size unchanged until its balance is settled. Particle
birth and removal are committed in stable order on CPU. For GPU selection,
pass a callback to `installLiquaFlood` that packs solver world positions
as xyz triples, encodes `GpuLiquaFlood<Real>::classify` and reads uint
flags before mutation. Returning false requests the CPU path. No default
GPU scheduling. For authored ports see F26 below.

## F26 · authored NEREID ports

Set an explicit positive integer `id` on an enabled water body in the
map's `nereidWater.surfaces`. Use the Liquids panel or `liqua_set`
on the same map. One closed single-water volume may provide an initially
dry grid. The following example uses a body with ID 17.

```json
{
  "volume": {
    "id": "sluice",
    "box": {"lo": [0,0,0], "hi": [0.6,0.5,0.4]},
    "gravity": [0,0,0],
    "fills": [{"lo": [0,0,0], "hi": [0.2,0.2,0.2]}],
    "flood": {
      "surfaceId": 17,
      "gridCm": 25,
      "cells": [[0,0,0], [1,0,-2]],
      "ports": [
        {"x":0,"z":0,"kind":"inflow","maxCmPerTick":6,"lipCm":25,"maxIntake":25},
        {"x":1,"z":0,"kind":"outflow","maxCmPerTick":1,"jetCmPerSec":20}
      ]
    }
  }
}
```

The square cell size is 10–10000 cm. Optional originXcm and originZcm
default to zero. Supply 1–16384 dry cells as [x,z,groundCm] sorted
strictly by x then z. Coordinates are signed integer grid indices and
ground is a world height. The 1–64 ports must match existing cells.
Order matters because ports share one finite reservoir. At least one
inflow is needed. A cell accepts each direction once. maxCmPerTick
is 1–5000. The defaults are lipCm 10, maxIntake 256, jetCmPerSec 100.
Avoid the static nereid handover on this tank. Use a valid body with
a box, disc or infinite footprint. The authored grid does not follow
terrain edits automatically.

Read back the configuration with `liqua_get`. Call `liqua_preview`
with `{"id":"sluice","seconds":0.1}` to inspect the six-tick transfer.
The flood result reports particles taken and released, moved column cm,
remaining grid waterCm, externalCm and all fractional carryMm3. The
hash covers the particles. Preview uses the standalone grid with rounded
17 ms routing steps and at most 1048576 cell updates. It omits scene
obstructions. GameCore uses the actual tick rate and ECS obstructions.
The game save includes the grid and live links. Map save only stores
the initial configuration.

Native hosts register both persistence owners, install the LIQUA exchange
and NEREID routing systems, then pass the resolved body as the last
argument of `liquaSpawn`. The host must have no existing flood grid.
For existing grids use the direct link API from F18. For a custom
headless run use `liquaRunWith` and supply a bound post-tick callback.
The editor tests cover the existing Liquids operation panel. No dedicated
graph node, viewport brush or new network protocol is required.

## F19 · bounded marching cubes (5.0, native preview)

Use `engine/fluid/LiquaMesh.h` with the existing particle solver and
`render::MeshBuilder`. The output is a render snapshot. Build a fresh
builder each frame and let the view own the uploaded mesh.

```cpp
using namespace aiverse::fluid;
LiquaMeshGrid g{25,25,25,{-0.1f,-0.1f,-0.1f},0.05f,0.3f};
const auto points = liquaMeshParticles(solver,0.12f,0.45f,0);
LiquaMesh surface;
aiverse::render::MeshBuilder builder;
if (buildLiquaMesh(g,points,surface) && surface.append(builder,0xffeeeeffu) &&
    !builder.empty()) {
    // builder.upload(device) produces the standard render::Mesh.
}
```

Grid dimensions count samples. Leave a ring below the isovalue around
the liquid to close the surface. The particle adapter filters one material,
with positions and radius in metres and velocity in metres per second.
Stretch is measured in seconds per metre. Zero gives an isotropic compact
cubic kernel. Motion lengthens its support along velocity by at most 2×.
The weight is divided by that factor to preserve the integral. The normal
follows the negative gradient. Neighbouring cells share one vertex per
crossed grid edge. Alternating saddle faces always connect around each
high corner, with no imported lookup tables.

For the opt-in GPU path, initialize `GpuLiquaMesh` once. Upload
`liquaMeshCases()` to a storage buffer once, then upload validated particles
each frame. `liquaMeshNodes(g,count)` returns the required node count n,
or zero on an invalid grid or excessive work. Bind five distinct buffers
to `encode` during the frame, outside render passes.

| Buffer | Elements |
|---|---|
| points | count × LiquaMeshParticle, minimum 16 bytes |
| table | sizeof(liquaMeshCases()) bytes |
| field | n × LiquaMeshSample |
| vertices | 3n × LiquaMeshVertex |
| triangles | n × LiquaMeshTriangles |

Both density and extraction run on the device. Read vertices and triangles
into `LiquaMesh::vertices` and `LiquaMesh::cells` after completion to use
the same `append` path. Each cell starts with a triangle count followed by
global index triples. See `tests/render/compute_gpu_liqua_mesh_fixture.h`
for the actual dispatch. Never feed this float result back to simulation.

This baseline examines every particle at every sample. Limits are 2–64
samples per axis, 65536 particles and 2²⁵ sample-particle pairs. A view
must handle refusal, for example by retaining the current splat renderer.
## Resident mesh in the game view (F23 and F29)

Run the client with `AIVERSE_LIQUA_MESH=1` on map 0 of `demos/liqua-pools`.
The first eligible closed water volume supplies indexed surface depth. The
other volumes keep their existing materials. With the variable unset
the map selects the tank. Set `render.surface` to `"mesh"` on one closed
single-water volume via the Liquids panel or `liqua_set`. Missing or
`"splats"` uses the default. Explicit `AIVERSE_LIQUA_MESH=0` forces
splats, and `1` forces the first eligible tank. Native callers can pass an
explicit final boolean to `game::liquidsFromWorld`. This presentation
override does not change the simulation. The authored choice is saved
with liqua.look v3. Reading v1 or v2 selects splats. The headless
`liqua_preview` returns the requested surface and the particle hash.
Use the real client log to verify successful GPU dispatch.

The frame holds interpolated world positions and velocities in metres per
second. The stationary lattice uses 0.75 times the rest spacing, support
radius 1.7 spacings, stretch 0.12 s/m and isovalue 0.42. In addition to
the extraction limits above, the view accepts up to 32768 samples.
`GpuLiquaSurface::encode` runs both F19 passes and packs the results
into the renderer's 28-byte vertex and uint32 index layout. View submits
the mesh at identity. Each sample reserves ten triangles. Unused slots
have zero indices, so the submitted index count includes degenerate
triangles. No CPU readback is needed for drawing. The device test checks
all index slots and compares positions and normals against the CPU
reference with a combined error bound of 2e-4.

Open volumes, zones, mixed materials, excessive grids and refused device
work retain splats. WebGPU can execute the two extraction kernels in the
compute test. Its storage buffer lacks index usage for this draw path.
The main pass takes depth from the indexed water surface. The other
materials still use depth splats. The optical pass integrates particle
thickness, refracts the captured opaque scene and computes Fresnel sky
reflection from the filtered depth normals. This is a screen-space
approximation. Hidden surfaces cannot contribute to refraction.
The same indexed geometry remains in the conventional shadow and planar
reflection lists. Secondary camera packets retain the lit proxy. Neither
transparent shadow attenuation nor a separate reflection probe is implied.
No binning or index compaction is applied.

`demos/liqua-optics` is a small WebGL2 comparison using the CPU extraction
reference, fixed PBF steps and the same LiquaRenderer GPU passes. See its
README for the build and browser test. The browser does not need WebGPU
to display that scene.

## Native LIQUA 5.0 GPU checks

The shared compute runners accept `--liqua-5` to execute just the LIQUA 5.0
fixtures. Running without arguments keeps the full suite. On Linux, configure
a test-enabled build with Vulkan, EGL and GLES 3.1 or later. Then run

```sh
cmake --build "$BUILD_DIR" --target aiverse_compute_gpu_vulkan aiverse_compute_gpu_gles
python3 tools/compute/check_liqua_gpu.py "$BUILD_DIR"
```

The checker selects a surfaceless EGL context for GLES. Both processes must
return zero, identify the requested backend and report all nine comparisons.
A missing backend, exit 77, a skipped or repeated fixture, a malformed error
or a threshold violation fails the check. This explicit command leaves the
regular CTest exclusions unchanged. Mesa results describe the tested driver.
Device results require execution on the target hardware.

For macOS, configure with `AIVERSE_SPATIUM_METAL_GPU_TESTS=ON`, build
`aiverse_compute_gpu_metal` and pass the binary directory and `--metal`
to the same checker. For a native ARM64 Android harness, invoke the Vulkan
and GLES runners with `--liqua-5` on the device. Both use offscreen contexts.
The test requires no game, APK, screen capture or input.

| Fixture | Required comparison |
|---|---|
| NEREID flood port | Exact selection of 385 masks in each mode |
| D3Q19 and smoke | 105 cells, 24 exact fixed steps and 6 float steps within 2e-5 |
| Anisotropic marching cubes | 184 active edges, exact index topology, combined position and normal error at most 2e-4 |
| FLIP and APIC | Each uses 288 particles, 12 exact fixed steps and 4 float steps within 2e-5 |

[The F22 report](evidence/liqua-gpu-f22-device.json) contains the numeric
results from Galaxy A05s Vulkan and GLES and macOS Metal. The flood fixture
covers intake selection. The full NEREID simulation, frame passes and game
performance require separate acceptance.

### Bounded PBF neighbours

The solver reuses its own SPATIUM scratch. Stable counting sort preserves cell
and particle order, including truncated rows. Consecutive x cells form one
span for four- or eight-wide integer rejection before the sphere test. Scatter,
prefix sums and survivor compaction depend on earlier writes or indirect indices.
The unbounded sparse map still uses scalar, non-contiguous buckets.

Apple M3 Ultra, Clang -O2, 1,000 particles, ten warmup and 120 measured steps,
median of five interleaved runs. F27 / reused scalar / reused NEON median step
times in ms were 3.084 / 3.039 / 2.926 (Fixed) and 1.186 / 1.168 / 1.053
(FloatReal). Median p95 with NEON was 3.820 and 1.225 ms respectively. The
ordinary new/new[] counter fell from about 595 calls per step to zero after
warmup in this tank. Resizing and open volumes can still allocate. The benchmark
covers the solver only. See the F28 handoff for peak and thread-time checks.
