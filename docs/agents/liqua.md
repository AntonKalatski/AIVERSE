# Agent rules: LIQUA volumetric liquids

Mandatory reading before changing `engine/fluid/` or anything that feeds it. Newest stage notes at the end.

## Ownership

- LIQUA owns particle liquids: water in vessels, jets, viscous lava, mud. Module `engine/fluid`, CMake target
  `aiverse_fluid` (`AIVERSE::fluid`), namespace `aiverse::fluid`. Roadmap: system `physics`, item
  `liqua-volumetric-liquids` (target 4.2.0). Feature manifest `docs/features/liqua-fluids.json`.
- NEREID keeps surface water (rivers, ocean, height-field buoyancy). LIQUA never re-implements it; liquid that
  reaches a NEREID body is handed over (`engine/fluid/LiquaNereid.h`, stage F6).
- AETHER (gas) and GRANULAR (2D cellular solids) are separate mechanics. Do not merge them into LIQUA.
- Neighbour search is SPATIUM's (`engine/spatial/GpuNeighborGrid.h`: `gpuNeighborReference` on the CPU,
  `GpuNeighborGrid` on the GPU). Do not write a second neighbour grid and do not modify `engine/spatial` from this
  area without the SPATIUM owner.
- Engine code only: no `libraries/` includes, no genre terms.

## Solver contract

- Position Based Fluids in kernel units (length / h). Positions are relative to the container's low corner.
- Scalar is a template parameter (`BasicLiquaSolver<S>`); simulation uses `LiquaSolver` (`Real`). Hash with
  `bits()`; never `Fixed::raw`.
- Each substep: predict (gravity, clamp), neighbour lists on quantised points (`kLiquaGridScale` units per h,
  query radius `kLiquaGridRadius`, a superset of r < 1), `iterations` x (lambda, delta, apply), velocity, XSPH.
  Every pass is per particle and reads only the previous pass's buffers (Jacobi), so the GPU twin maps one pass to
  one dispatch.
- GPU twin rule: the twin must follow each pass's operation order exactly. In the deterministic mode results are
  compared bit for bit; in the float mode by tolerance per step (the flow is chaotic, so never compare long runs).

## Stages

Plan F0-F8: project file `liqua/plan.md` (shared folder) and the roadmap item. F0 roadmap + manifest, F1 CPU
solver, F2 GPU twin, F3 colliders and bodies, F4 materials and emitters, F5 ECS and persistence, F6 rendering and
NEREID hand-over, F7 Studio/MCP/skill/examples, F8 performance.

### F1 (2026-12-12) CPU reference solver

`engine/fluid/Liqua.h`, test `tests/fluid/liqua_test.cpp` (CTest `liqua_cpu`): kernels, parameter validation,
resting block, dam break, jet, determinism, Fixed and FloatReal. Known limit: no wall density contribution yet, so
fluid next to walls compresses (a resting block's mean height drops by about a quarter of a spacing); fixed in F3
with boundary terms.

### F2 (2026-12-12) GPU twin

`engine/fluid/GpuLiqua.h` (`GpuLiquaSolver`, six passes plus SPATIUM's neighbour grid) over the new shared shader
scalar `engine/compute/GpuReal.h` (support header, both numeric modes). Catalog row `fluid.liqua_substep`
(BitExact in the deterministic mode; the float mode is tolerance-checked, so switch CPU/GPU only at safe points
there). Fixture `tests/render/compute_gpu_liqua_fixture.h` in the compute GPU runners. Linux lavapipe (Vulkan) and
llvmpipe (GLES 3.1): fixed 504 particles x 40 substeps bit-identical; float one substep max error 8e-7 / 1e-4.
Metal and Android NOT RUN yet. Runners now compile `engine/core/Fixed.cpp`.

### F3 (2026-12-12) walls, static geometry, bodies, buoyancy

- Boundary density: `liquaBoundaryTable` (poly6 sum over a half-space of wall particles, first layer half a spacing
  past the surface, 17 samples) adds the density solids give to nearby particles; walls and SDF use it, so a resting
  block keeps its height (test: mean height 1.000 -> 0.989 kernel units, density 0.999).
- Static geometry: `BasicLiquaSdf` (world-unit grid, negative inside) via `setSdf`; trilinear distance and analytic
  gradient (`sampleSdf`), particles kept `particleRadius` outside. Test cup: no particle leaves the cavity or enters
  the solid.
- Bodies: up to `kLiquaMaxBodies` spheres / oriented boxes per substep (`setBodies`), collision projection in the
  apply pass, per-particle contact (first body touched), per-body reduction (`bodyPush`, `bodyTorquePush`,
  `bodyImpulse`, `bodyAngularImpulse`, world N*s). Buoyancy emerges from the contacts: a 400 kg/m^3 box floats at the
  surface, a 3000 kg/m^3 box sinks (one particle layer can stay under it).
- GPU twin: boundary, SDF, body collision and body reduction passes; deterministic run with the SDF bowl, a moving
  sphere and a tilted box is bit-identical (positions, velocities, body impulses) on Vulkan and GLES; float within
  tolerance. The physics engine bridge (Box3D bodies <-> LiquaBody, impulses back) is part of F5 (ECS host).

### F4 (2026-12-12) materials, emitters, drains

- `BasicLiquaMaterial` (up to `kLiquaMaxMaterials` = 8 in `params.materials`, index 0 default water) and
  `liquaPreset` (Water, Oil, Honey, Mud, Lava). Per-particle material index and temperature.
- Viscosity follows temperature (hot -> cold), walls are resting neighbours in XSPH (no-slip drag, scaled by the
  boundary density), cohesion lowers the density constraint's bound, yield speed stops slow mud, solidifying
  materials freeze below `solidTemp` (frozen particles do not move and drag their neighbours), heat diffuses
  between neighbours and cools toward `ambientTemp`.
- `BasicLiquaEmitter` + `emit` (a disc layer every spacing of travel), `drainBox`, `removeParticle` (swap with last).
  On the GPU path the host re-uploads state after emitting or draining (F8 makes that incremental).
- GPU layout changed: one `state` buffer (x, v, temperature, material), `lam` 7 reals (cohesion slot packed by the
  host via `gpuLiquaPackLam`), `vtmp` 5 reals; new Heat and Material passes. Fixture adds mud and fast-cooling lava:
  fixed bit-identical including temperatures and 36 frozen particles; float temperature error 7e-5 C.
- Tests (CPU): honey and mud mean x after 1 s 3.7 vs water 4.6 kernel units; lava all frozen after fast cooling and
  the crust stays still; emitter/drain counts consistent.

### F5 (2026-12-12) ECS, persistence, Box3D bridge

- `engine/fluid/LiquaEcs.h`: components `LiquaVolume` (solver with params, SDF, particles), `LiquaEmitterLink`,
  `LiquaDrainLink`, `LiquaBodyLink` (pose from the entity's `WorldTransform`, impulse outputs per tick);
  `stepVolumes(World&)`; portable `io` for all of them. `engine/fluid/LiquaInstall.h`: `install(Simulation&)`
  registers `liqua.volume`, `liqua.emitter`, `liqua.drain`, `liqua.body` (v1) and the `liqua.step` system.
  LIQUA never moves bodies: their owner applies `LiquaBodyLink::impulse`.
- `engine/fluid/LiquaBox3D.h`: float-mode bridge to Box3D bodies (`liquaSyncBox3DBodies`,
  `liquaApplyBox3DImpulses`). Deterministic projects drive bodies from their own fixed-point integrator.
- Tests: `liqua_ecs` (save mid-run, load into a fresh Simulation, 20 more ticks with identical checksums; emitter,
  drain, buoyant impulse) and `liqua_box3d` (real Box3D boxes: 400 kg/m^3 floats at 0.245 m, 3000 kg/m^3 sinks).
  Header compiles in the float numeric mode (`-DAIVERSE_NUMERIC_FLOAT=1`).

### F6 (2026-12-12) surface rendering, NEREID hand-over

- `engine/fluid/LiquaRender.{h,cpp}` + `LiquaShaders.h`, target `aiverse_fluid_render` (`AIVERSE::fluid_render`).
  Presentation only (float): render code, outside the compute twin catalog, checked by captured frames. One GLSL ES 3.00 body
  per stage plus MSL (entry points chosen by `#define` per shader). Passes: sphere-impostor depth splat into an
  RGBA16F target with a real depth buffer (linear depth, temperature, material, per-particle seed), additive
  thickness, separable bilateral smoothing (radius from the projected particle size; the seed is smoothed too),
  composite into the caller's pass (normals from the smoothed depth, Fresnel sky, specular, absorption by
  thickness, refraction of an optional scene colour texture, opaque materials, blackbody glow; lava crust is the
  smoothed seed field, so dark plates and glowing veins move with the flow).
- Own targets are read with `texelFetch` at the fragment coordinate and view rays come from the interpolated clip
  position plus its derivatives: no screen-origin or render-target flip convention is assumed.
- `LiquaRenderMaterial` + `liquaRenderPreset` per solver preset (water, oil, honey, mud, lava);
  `liquaRenderParticles(solver, out)` converts solver state to world floats. The composite accepts an RGBA16F
  target, so it runs in the HDR scene before PRISMA (bloom on lava is PRISMA's). Spray and foam stay SpectraFX's.
  Not yet: occlusion by scene depth and the Renderer3D hook (F7), GPU-resident upload from the twin's buffers (F8).
- `engine/fluid/LiquaNereid.h`: `LiquaNereidLink` (`liqua.nereid` v1) + system `liqua.nereid` after `liqua.step`
  (`installNereidHandover`). Particles below a NEREID body's surface inside its footprint leave the solver;
  `handed` and `handedVolume` (m^3) are kept for the body's owner. `BasicLiquaSolver::drainIf(pred)` added
  (`drainBox` uses it).
- Tests: `liqua_render_vulkan` (lavapipe), `liqua_render_gles` (llvmpipe), `liqua_render_metal` (Mac, not run here):
  4500-particle water, mud and lava dam breaks rendered at 640x400 and read back; coverage, speckle, colour and
  glow checks. Vulkan and GLES frames differ by 0.0006/255 on average. Frames: `docs/evidence/liqua-f6-*.png`.
  `liqua_nereid`: 248 of 384 particles handed over in 60 ticks, volume balance, save/load continuity.

### F7a (2026-12-13) scene data, MCP, skill, Studio panel, GameCore

- `engine/fluid/LiquaData.h`: the map's `"liqua"` section (format in `docs/liqua.md`): `liquaParseSection` /
  `liquaParseVolume` (errors name the field; ids unique; limits 32 volumes, 64 fills/emitters/drains),
  `liquaVolumeJson` (stable round trip, only preset overrides written), `liquaBuildVolume`, `liquaSpawn` (volume +
  emitter/drain/NEREID link entities), `liquaRun` (headless deterministic preview with stats and hash). Numbers
  come from the JSON literal (`Json::fx`) in the deterministic mode.
- GameCore loads a map's `liqua` section (`GameCore::setupLiquids`): installs LIQUA only when the map has
  volumes, registers NEREID water persistence if no one did and installs the hand-over when a volume asks for it.
- MCP (`apps/editor/core/LiquaOps.cpp`): `liqua_presets`, `liqua_list`, `liqua_get`, `liqua_set`, `liqua_delete`
  (map history, undoable), `liqua_preview` (read-only). Registry baseline in `tools/mcp/audit_registry.py`.
- Studio: tool panel `liqua` ("Liquids", World group and workspace) over the same ops (`toolPanels.ts`,
  `StudioTools.h`). Skill `skills/world/aiverse-liqua/SKILL.md`; user guide `docs/liqua.md`.
- Tests: `liqua_data`, `liqua_gamecore` (mushrooms template: 672 -> 737 particles in 40 ticks, 20 ticks identical
  after load, invalid section rejected), `liqua_mcp` (built aiversemcp end to end: set/list/get, validation with no
  change, preview hash stable and equal after save/reload, undo/redo, delete). Render tests gained an occlusion
  case (the composite writes the surface depth; 0 px leaked through an occluder on Vulkan and GLES).

### F7b (2026-12-13) game view, demo project

- `engine/view/game/GameLiquids.{h,cpp}` (in `aiverse_game_view`, links `aiverse_fluid_render`):
  `liquidsFromWorld` (const world read: particles of every enabled volume, look per material slot, largest splat
  radius, between-tick placement along the velocity) and `GameLiquidsView` (lazy `LiquaRenderer`, upload + prepare
  during `GameView::draw`, composite registered with `Renderer3D::drawCustom`, RGBA8 pipeline, depth tested).
  `GameScene::liquids` is filled by `sceneFromSim` before the planet early return; GameView draws it as layer
  "liquids" (Effects phase).
- `LiquaLook` (`liqua.look` v1, presentation only, integers): preset per material slot (255 = guess from the
  solver material, `liquidLookGuess`) and splat radius in mm; written by `liquaSpawn`.
- GameCore: liquid time follows the tick (`dt = 1/(tickRate * substeps)`; substeps default `round(120/tickRate)`).
- Renderer: the targets store view depth minus a per-frame reference (nearest particle less two radii, `ref.x`
  uniform), which removed centimetre depth bands at 10+ m in RGBA16F; two rounds of separable bilateral smoothing.
- `fxSqrt` (engine/core/Fixed.cpp): `isqrt64` now starts from the double square root and corrects to the exact
  floor, identical results (checked against the old bit loop on 25M inputs incl. all perfect squares +-3 up to
  2^32 and the edges); it was 37% of the deterministic solver's time.
- Float-mode build fix: `liquaRealJson` is a template (Json::number has no FloatReal overload).
- Demo `demos/liqua-pools` (map data only). Frame: `docs/evidence/liqua-f7b-game-vulkan.png` (AiverseGame, Vulkan
  lavapipe, 14 s of game time).
- Tests: `liqua_game_view` (sceneFromSim frame: all 1968 particles, look water/lava/mud per slot, authored radius,
  half-tick shift 2 cm, no frame without the section; guesses for all five presets), `liqua_gamecore` updated
  (6 substeps of 1/120 s at 20 ticks/s, look recorded).
- Not yet: GPU-resident stepping in the game (F8), terrain as a liquid boundary, drawn container walls, a web build
  of the demo (no Emscripten in the cloud container).

### F8a (2026-12-13) GPU stepping of live volumes in games

- `engine/fluid/LiquaGpuStep.h`: `LiquaGpuStepper::substep(device, profiler, key, solver)` - per-volume device
  buffers (grow 1.5x, reused), state/lam/SDF+bodies upload, `GpuLiquaSolver::step`, synchronous readback of state and
  body pushes, `BasicLiquaSolver::adoptSubstep` (new: takes x, v, T and push/moment sums; contacts read empty).
  All buffers default usage (state and lam are written by the GPU and read back; no Dynamic rings).
- `stepVolumes(world, LiquaSubstep)` and `install(sim, provider)`: a host-supplied substep runner per tick.
  GameCore passes one that asks its compute policy per substep (`fluid.liqua_substep`, feedsSimulation), runs the
  stepper on the GPU path (refusal: CPU and twin unavailable) and times the CPU path (`ComputeScope`). `setCompute`
  drops the stepper with the device and reports availability (`setLiquaCompute`).
- Tests: live stepper case in the LIQUA compute fixture (Vulkan lavapipe + GLES llvmpipe: 48 substeps, 367..564
  particles with a jet and a drain, hash and body impulses bit-identical). AiverseGame on demos/liqua-pools with
  `AIVERSE_COMPUTE=gpu` (lavapipe): stepper called from liqua.step (gdb backtrace), liquids move and render.
- Not yet: batching substeps without emitters/drains into one GPU frame, GPU-resident render upload from the twin's
  state buffer, Metal run.

### F8b (2026-12-13) Web demo performance

- User report: liquids very slow in the web demo. Measured: the deterministic CPU step in wasm took ~63 ms per tick at
  start (budget 50 ms at 20 ticks/s, growing with the lava), headless Chromium 1.3-1.8 FPS in game vs 7.5 for a demo
  without liquids (software GL).
- `BasicLiquaSolver`: per neighbour slot caches (`pairW_`, `pairG_`): `deltaPass` reuses poly6 and spiky/r from
  `lambdaPass` of the same iteration, `heatPass` reuses poly6 from `viscosityPass`. Same operations on the same
  positions, so results are bit-identical (hashes of the demo map equal before/after); ~20% faster natively. The GPU
  twin is unchanged.
- `demos/liqua-pools`: h 0.35, 2 substeps, render radius 0.154, wider emitters, smaller mud fill, closer lava drain and
  coolRate 0.03 (lava no longer piles up): ~1500 particles at 60 s, ~5 ms per tick natively, ~15 ms in wasm.
- Evidence: liqua ctests 9/9, compute_gpu_vulkan / compute_gpu_gles (lavapipe / llvmpipe) passed; headless Chromium
  (lavapipe Vulkan ANGLE, 960x600) 5.1 FPS in game vs 1.8 before (7.5 baseline demo).
- Not yet: half-resolution liquid targets for low-end GPUs, GPU step on the web (no compute device in WebGL2).

### F9 (2026-12-14) Terrain boundary, glass walls, half resolution, batched GPU substeps

- Terrain: volume key `"terrain": true`; `LiquaVolumeDesc::sdf` (not JSON) + `liquaHeightSdf(params, height)`
  (LiquaData.h): height(x, z) sampled every h/2 over the container (coarser past 1M samples), value
  (y - ground) / sqrt(1 + |grad|^2), empty when the ground stays below the box. `liquaBuildVolume` sets the SDF
  before fills and drains fill particles closer than particleRadius to it. GameCore::setupLiquids fills it from
  `groundHeight` (heightfield corners or planet surface; deterministic). Uses the existing SDF path, so the GPU twin
  and saves already cover it.
- Look: `LiquaLook` v2 adds `resolution` (0 auto, 1 full, 2 half) and `walls`; migration from v1
  (`ioLiquaLookV1`). Map keys `render.resolution` (auto | full | half) and `render.walls`.
- Renderer: `LiquaRenderer::setResolutionScale(1..4)`: own targets at 1/scale, `ref.y` = divisor; smoothing radius
  in target pixels, composite fetches at fragCoord/scale with neighbour steps scaled, refraction still at full
  resolution. GLSL and MSL edited together (Metal not run here). Auto = half on __EMSCRIPTEN__, Android, iOS.
- Walls: `GameLiquidsView::drawWalls` draws a unit box mesh per slab: glass (kDrawTransparent, alpha 0.16) floor and
  four walls outside the container, opaque dark frame on the top rim and vertical edges. Empty containers are drawn.
- Batching: drains now act once per tick after the substeps (stepVolumes and liquaRun), so a tick is one batch.
  `LiquaSubstep` hook takes (volume, solver, count, before); `LiquaGpuStepper::substeps` runs the batch in one GPU
  frame: full upload once, `before(k)` (emitters) appends particles whose state/lam rows go up with
  `updateStorageBufferChecked` between dispatches, one readback. Reserve headroom per volume (64, grows after an
  overflow; overflow = refusal with `retry()`), stepVolumes drops appended particles and restores emitters on any
  refusal, then steps on the CPU. Volumes with bodies keep count 1 (per-substep impulses).
- Evidence: compute_gpu_vulkan (lavapipe) and compute_gpu_gles (llvmpipe): new batched case 12 ticks x 4 substeps,
  11 GPU frames, 1 reserve retry, hash bit-identical; old cases unchanged. liqua ctests 9/9 (data test: slope SDF,
  200 particles, 0 below ground after 60 ticks; render keys round trip; look v2 recorded). AiverseGame
  demos/liqua-pools under Xvfb + lavapipe: map 1 glass walls (`docs/evidence/liqua-f9-walls-vulkan.png`, with
  AIVERSE_COMPUTE=gpu; gdb hit `LiquaGpuStepper::substeps` from liqua.step), map 2 slope
  (`liqua-f9-slope-vulkan.png`), half resolution (`liqua-f9-half-vulkan.png`).
- Not done: GPU-resident render upload. The compute device is a dedicated device of the host, not the window's
  render device, and gfx has no cross-device buffers; the CPU stays the authority (drains, NEREID, saves,
  checksums), so the state is read back anyway and the render upload is 16 bytes per particle per frame. It needs the
  sim to step on the render device (or shared buffers) first; left for later.

### F10 look pass (2026-12-14, user: "красивой ... зернистость видно ... шейдер реалистичным")

- Composite normals over a step of half a splat radius (min 1, max 6 px): 1-pixel differences of the RGBA16F depth
  drew contour bands. Smoothing: narrow-range filter, neighbours clamped to d + 1.5 r, radius 2.5 splat px, 6 passes.
- Refraction of the opaque scene through `Renderer3D::requestOpaqueCapture()` / `opaqueCaptureColor()` (main view
  only; reuses NEREID's opaque capture). Water: Beer-Lambert by thickness, Fresnel sky, two-lobe specular.
- Thickness overlap correction `liquaThicknessScale(spacing, radius)` (cfg.z); metaball-like edge from a 13-tap
  thickness average (lone splats shrink to droplets).
- Surface cut to the volumes' boxes (`setClipBoxes`, U0.boxes[16], count in ref.z): depth and thickness splats
  clip their chord to the nearest box, so liquid meets glass/floor flat. Glass floor slab moved under the box
  (it z-fought with the ground).
- Opaque materials: world-space Voronoi plates (`cells`): lava crust with cracks widening with temperature and a
  dark red..yellow ramp (replaces per-particle seed spots); mud gets soft colour variation.
- Evidence: liqua_* + compute_gpu ctests on Linux (Vulkan lavapipe, GLES llvmpipe); frames from AiverseGame with
  AIVERSE_CAM close-ups in `docs/devlog/media/2026-12-14-liqua-look/`. MSL updated in lockstep; Mac Metal PASS on 826a2a04 (liqua_render_metal, compute_gpu_metal).

### F10b edges and lava (2026-12-15, user: "края жидкости всё ещё сферами", "лава вообще странная")

- Surface alpha is now coverage (depth pass writes 1, valid depth = r > 0). Each smoothing pass also blurs coverage
  (sigma 0.35 splat px, so about 0.6 after three rounds) and fills empty pixels with the gaussian mean of valid
  neighbours' depth; the composite cuts at bilinear coverage 0.5 and anti-aliases 0.5..0.62. Thickness edge removed.
- Temperature (g) smoothed with the depth weights (same material only): no per-particle discs on lava crust.
- Lava: melt = smoothstep(0.62, 0.9, hot + fbm jitter) glows throughout; below it a dark crust with thin broken
  Voronoi cracks (fbm-warped, width 0.015 + 0.09 hot, masked by fbm). Value-noise fbm added (GLSL + MSL).
- Evidence: liqua_* + compute_gpu ctests 11/11 on Linux; frames docs/devlog/media/2026-12-15-liqua-edges-lava/.

### F11 open bounds (2026-12-15, user: "ограниченное пространство ... можем сделать неограниченным?")
- `LiquaParams::open` + `limitLo/limitHi`: no six walls (CPU `boundaries()` and GPU `lqBoundaries` skip them,
  GPU constant slot 6 = open flag). Positions stay relative to `boxLo` (kernel units); the clamp range is the limit
  plus one kernel length, `removeOutsideLimit()` (ECS step and `liquaRun`) removes what is past the limit and counts
  it in `LiquaVolume::lost`. Limit checked against `kLiquaOpenReach` (grid points within ±2^30).
- Neighbours: SPATIUM `GpuNeighborGrid` hashed mode (origin.w = 1, dims {table,1,1,table}); its query filters by
  exact cell coordinates, so results are independent of the table size and bit-exact with
  `gpuNeighborReference`. No change to engine/spatial. Table grows with the particle count
  (`neighborParamsFor(n)`: 1024 doubling up to 2n, below kGpuNeighborMaxCells/2); the batched stepper reserves
  for the batch's maximum count and retries when the table outgrows the reservation.
- Data: `"bounds": "box"|"open"`, `"limit"` (open only, must contain the box), `render.walls` refused with open.
  GameCore: no limit -> map size, y box-16 .. box+64. Terrain SDF over the limit's x/z, y from the lowest ground.
  Game view: open volumes are not clipped to their box.
- Persistence: `liqua.volume` v2 (open, limits, lost); v1 saves migrate.
- Tests: liqua_cpu `testOpen` (open == far-walled box by hash in fixed mode, dam spreads, run-off removed, bad
  limit refused, float too); liqua_data (errors, open slope: SDF spans the limit, liquid leaves the box, removed at
  the limit, none below ground; open puddle in a Simulation: save/load + checksum); compute_gpu `runOpenBatched`
  (hashed grid, batched substeps with emitters, bit-identical, reserve retry exercised).
- Not done: floating origin recentring, sleeping still particles, a faster CPU hashed reference (std::map).
- Next (user asked): particles only in a zone around the camera, NEREID heightfield beyond (spawn from the
  heightfield, give volume back on exit, seam blend; view-only under lockstep).

### F12 particle zone near the camera (2026-12-15, user: "у камеры делать частицы, а дальше просто меш?")
- Solver: `LiquaParams::zone` (open only) + zoneX/Z/Radius/Top/Bottom. Boundary: floor plane and the cylinder side
  below zoneTop (the rim = water surface + h) through the same boundary-density table as walls (ghost water at rest),
  plus a hard clamp in `clampBox` (floor + side to radius - particleRadius). GPU twin: constants 123..127
  (kLqZone), `lqBoundaries` zone branch and `kZoneClamp` in Predict and Apply. `setZone` moves it without
  reconfiguring; `setState` clamps to the box only (saved particles may sit just past a moved zone).
- `LiquaZone.h`: `BasicLiquaZone<S>` / `liquaZoneUpdate<S>` (template so the view can run a FloatReal copy):
  give back particles past radius - particleRadius + h/64 below the rim, past radius + margin above it, or 2 h
  below the floor; fill lattice cells (spacing * h, world-aligned) that entered the zone, skipping ground (SDF);
  water from the highest-priority NEREID body covering the centre or `level`; floor = max(body bottom, top - depth).
  `installZones(sim)` adds the system "liqua.zone" and component "liqua.zone" v1; NEREID hand-over skips zoned
  volumes. liqua.volume v3 (zone params), v1/v2 migrate.
- Data `"zone"`; `follow: camera` volumes are skipped by GameCore and run by `GameLiquidCameraZones` in GameView
  (water = the map's NEREID presentation manifest, ground = view heightAt, 20 ticks/s, at most 3 ticks per frame).
  Fixed zones: GameCore spawns WaterBodyComponents from `nereidWater.surfaces` when `terrainWaterSource` is set.
- Tests: liqua_data (errors, round trip, still pond keeps 100% of its water over 40 ticks, moving zone fills ahead /
  gives back behind, zone over a NEREID body in a Simulation with save/load checksum), compute_gpu `runZoneBatched`
  (moving zone, batched substeps, bit-identical), liqua_mcp zone preview.
- Limits: still water only (no NEREID flow carried in), surface ~0.1 m below the mesh level, camera zones CPU only.

## F13 · Local D3Q19 lattice · 5.0 in progress

`liqua-lattice-boltzmann` is separate from the particle solver. The entity holds the
only authoritative post-collision state. `liqua.lattice` v1 runs in simulation.fluid
and serializes no derived buffers. Lattice units, closed stationary boundaries, BGK
relaxation in (0,1]. Each cell pulls its previous neighbours or opposite populations
at walls. Restore rounded momentum on axial directions and remaining mass at rest.
If collision would produce negative populations keep the streamed distribution.
Both arithmetic paths must match that rule in `GpuLiquaLattice.h`. The catalog twin
`fluid.liqua_lattice` uses three buffers, one dispatch, no atomic operations.
Fixture acceptance compares all populations at every tick, bitwise for Fixed and
absolute error at most 2e-5 for FloatReal. Check `liqua_lattice`, the shared GPU
fixture and `tests/liqua_mcp.py`. A probe via `liqua_preview` has stricter limits than
native runtime. It cannot change a map, NEREID water, an AETHER field or PBF particles.
See `docs/agent-handoffs/liqua-lattice-boltzmann-initial.md` before extending it.

## F14 · Bounded FLIP for boxes · 5.0 in progress

`engine/fluid/LiquaFlip.h` reuses `BasicLiquaSolver` and the existing substep
hook. The transient MAC grid holds positive faces and cell occupancy. Linear normal
weights and piecewise constant tangential weights in both transfer directions.
No through-flow on container faces, zero air pressure, damped Jacobi pressure solve,
95% FLIP and 5% PIC damping. No separate heat, viscosity or body pass. No APIC yet.
A failed host batch restores positions and velocities before the normal emitter
rollback. No persistent grid or second particle store. Reinstall the same runner
after loading. `liquaRunWith` lets headless previews exercise the same emit/drain
sequence. The preview rejects unsupported input before reporting a FLIP result.

`fluid.liqua_flip` has three shaders in `GpuLiquaFlip.h`. Stable particle-order
gather trades traversal time for deterministic results. Keep the product cap in
`flipGrid` until a sorted particle index replaces this gather. Use `liqua_flip`,
the shared GPU fixtures (Fixed exact and float absolute 2e-5 in kernel units)
and `tests/liqua_mcp.py`. See `docs/agent-handoffs/liqua-flip-apic.md`.

## F15 · Native Studio and solver persistence

`liqua.volume` v4 persists flip and solverBlocked. The v1–3 readers restore PBF.
Use `install(sim)` for scene-controlled FLIP. Explicit FLIP volumes run the CPU
reference, with reuse of the simulation scratch. Refused batches are restored
and paused for a retry without advancing emitters or tick counters. The existing
host hook remains the PBF execution path. Map `volume.solver` selects pbf or flip.
A preview override never edits that field. Keep `liqua_flip`, `tests/liqua_mcp.py`
and `studio_liqua_session` together for mutation and save/reopen coverage.

## F16 · Passive smoke marker

`liqua.lattice` v2 stores optional smoke mass and migrates v1 as marker-free.
`latticeSeedSmoke` opts a grid into an additional scalar and scratch vector.
Transport reads the previous velocity and mass on each side of the six axial
faces. Only open faces exchange flux. Diffusion is 1/32 per face per tick and
outward advection is capped at 1/8, bounding total outgoing flux by 9/16.
Preserve the operation order in the four-buffer `fluid.liqua_smoke` twin. Tests
compare the full mass vector, require exact Fixed conservation and verify no
transport across an obstacle partition. AETHER remains the gas simulation owner.

## F17 · APIC

`liqua.volume` v5 appends the affine flag and nine gradient coefficients per
APIC particle. The v4 reader retains the FLIP choice and has no matrix. V1–3
remain PBF. The pressure-grid path is selected by `LiquaVolume::flip`, with
`solver.apic()` selecting affine transfer. Keep the matrix aligned on particle
insertion, removal, rollback and save/load. GPU packing is 15 scalar values
for APIC and 6 for FLIP. `fluid.liqua_apic` reuses the MAC pressure solver.

The transfer interpolates each face component on its own staggered lattice,
with zero normal wall velocity and constant tangential extension. The derivative
of that basis updates all nine components. The GPU gathers in particle order.
Compare the analytic affine field on an interior face, tangential derivative
at the wall, state and matrix parity across odd/even pressure sweeps.

### F18 · particle and heightfield exchange

`engine/fluid/LiquaFlood.h` adds an opt-in ECS adapter to the existing NEREID
flood resource. `GpuLiquaFlood.h` classifies the half-open intake volume in
one shader for Metal, Vulkan and GLES. The fixture compares 385 selected
and rejected positions in both numeric modes. Single-port reservoir
reservations and entity mutations are serial ownership operations, exempt
from a GPU twin. Existing NEREID routing remains CPU-owned. See
`docs/agent-handoffs/liqua-shallow-water.md` before extending it.

### F19 · mesh reconstruction

`engine/fluid/LiquaMesh.h` and `GpuLiquaMesh.h` evaluate a velocity-aligned
anisotropic density, its analytic gradient and marching cubes in render
floats. Two device kernels use the same generated face-connectivity table
as the CPU. The mixed-particle fixture requires identical triangle indices
and summed position plus normal error at most 2e-4 per active edge.
The CPU test checks all 256 masks, renderer mesh assembly, winding and
closure. This preview does not replace the splat path. See
`docs/agent-handoffs/liqua-mesh-surface.md`.

### F23 · resident scene mesh

`engine/fluid/GpuLiquaSurface.h` reuses F19, then packs the indexed
streams in a single GLSL/MSL body. Match every index (including zero
padding) and packed color exactly. Sum of position and normal errors
per referenced vertex must stay at or below 2e-4. See the shared
`tests/fluid/liqua_surface_fixture.h` and the game view range test.
Never suppress the original particles on a failed upload or dispatch.
The refractive mesh remains opt-in. See docs/liqua.md for its caps and limits.

### F25–F26 · scene settings and ports

The Liquids operation panel and GameCore share the volume parser.
liqua.look v3 stores mesh selection. Versions 1 and 2 use splats.
LiquaFloodScene.h is bounded map I/O, validation and resource setup,
outside the compute catalog. Use the existing LIQUA
classification twin and NEREID routing owner. Never bind a surface
by array index. Only the live ECS grid stores water and fractional
carry after setup. See docs/agent-handoffs/liqua-authoring-f25.md.

F29 uses the indexed surface for optical depth and keeps the original
particle positions for thickness. Depth splats of other volumes coexist.
The mesh stays in reflection and shadow passes via the conventional View
packet. The renderer suppresses its duplicate main colour draw. See
`demos/liqua-optics` for the CPU extraction / WebGL2 renderer comparison.
