---
name: aiverse-terraweave
description: Implement, configure or extend AIVERSE genre-independent procedural terrain, biomes, trees, vegetation placement and ecosystem streaming without breaking existing terrain or deterministic ECS rules.
packages: terrain-pbr, vegetation-pbr
---

For every game/world creation task, first follow `skills/workflow/aiverse-terra-first/SKILL.md`. Use native Terra capabilities before custom environment implementations; vegetation routing is `skills/world/aiverse-terra-vegetation/SKILL.md`.


# TerraWeave — AIVERSE procedural world

Read these in order:
1. `AGENTS.md` (engine contract; determinism and RHI).
2. `docs/terrain/TERRAWEAVE.md` (API, units and compatibility).
3. `docs/terrain/AGENT_HANDOFF.md` (latest verified stage, commits and next tasks).
4. `docs/terrain.md` and `skills/world/aiverse-terrain/SKILL.md` (existing terrain renderer/editor).
5. `docs/ecs-agent-handoff.md` when modifying ECS or parallel scheduler.

> **Current implementation:** Horizon source is at Stage 22; **TWH8** is the latest archive. Earlier TWH6/TWH7 sections below are historical. Feature source commits exist, but CMake/CTest/GPU benchmarks have **NOT RUN** in this stage; PR #24 must stay Draft pending a separate testing agent.

## First decisions
- Identify whether work is generation (`engine/world/TerraWeave.h`),
  existing heightfield rendering, editor operations, tree geometry, foliage
  instancing or gameplay simulation. Never silently mix ownership.
- Preserve the X/Z horizontal, Y-up convention. TerraWeave elevation and
  world positions are signed integer **centimetres**; existing RTS heightfield
  uses 1/16 map units. Conversion belongs to an explicit adapter.
- For gameplay-affecting state use deterministic integer or Fixed, seeded
  stable hashes, and proper rollback/replay/save integration.
- Cosmetic foliage belongs in patches/instance buffers; only interactable
  trees/plants require full entities. Per-blade ECS entities are prohibited.
- Workers evaluate pure generation jobs; ECS structural writes and GPU uploads
  use their owning thread/stage. Check generation revision before commit.
- GPU work only via `gfx::Device`. Every shading change includes GLSL+MSL
  and a mobile/web quality fallback.

## Working phase 1 recipe

```cpp
#include "engine/world/TerraWeave.h"
using namespace aiverse::terraweave;
TerrainSettings settings;
BiomeSettings biomes;
TerrainChunk chunk = generateChunk(settings, biomes, {2, -1}, 32, 100);
FoliageSpecies oak; oak.id = 1; oak.biomeMask = biomeBit(Biome::Forest);
auto foliage = scatter(settings, biomes, {}, {6400, -3200, 9600, 0}, {oak});
```

Ensure species IDs unique; bounds half-open; output positions in cm.
Existing maps must remain unchanged when TerraWeave is disabled.

## Verification and documentation
- Run `aiverse_terraweave_test` and CTest; record exact outcomes.
- For terrain integration, test legacy RTS/FPS sample games, checksums,
  headless/replays, scene screenshots, neighbour tile seam continuity,
  negative coordinates, changed chunk revisions and frame budgets.
- **After every implementation phase**, append accurate status to
  `docs/terrain/AGENT_HANDOFF.md` with SHA, API/files, actual tests,
  limitations and next agent instructions. Never claim tests pass without
  running them. This is part of the deliverable, not optional.


## Arbor BranchLOD and final billboard (Stage 2g–2h)

- Near geometry: use `makeArborBranchLodModel(profile, prototypeSeed, BranchLodSettings)`
  for one shared `render::Model` per species. Each `render::Node` is the
  original trunk/branch with an independent `MeshDef::lods` chain.
  `LeafCluster::parentBranch` associates foliage with its structural branch.
  Never regenerate complete trees per LOD or create ECS entities per branch.
- `buildArborBranchMesh(tree, branchIndex, BranchDetail)` builds local Full,
  Reduced and Minimal meshes. Default transition diameters are 96px / 30px
  *per branch*. Keep high-detail bark where visible while individually
  reducing nearby twigs and distant foliage.
- Far representation: `makeArborBillboardModel(profile, prototypeSeed)`
  generates a transparent RGBA8 tree silhouette and one camera-facing quad.
  This is a real alpha-masked impostor model, but single-view / low fidelity;
  a multi-angle texture atlas with normals is not implemented.
- `ArborForestAdapter::addPrototype` registers and reuses both models per
  species; `uploadModels` and `releaseModels` operate on both on the
  render thread. Use `buildFloraBatches` and `submit` to switch to the
  billboard only for `TreeLOD::Impostor`. Existing Renderer3D chooses
  individual branch mesh LODs and handles normal model batching.
- `ForestRenderOriginCm` and `ForestCameraCm` use integer centimetres;
  `forEachDraw(batches, origin, callback, camera)` can inspect the selected
  near/far model on the CPU. Pass the real camera position for accurate
  impostor yaw when calling directly. `submit` derives it from Renderer3D.
- Verify `aiverse_terraweave_model_test` on GCC+Clang and on real RHI.
  Do not assert CI passed before inspecting logs; use
  `docs/terrain/AGENT_HANDOFF.md` for the exact current verification state.
  The adapter is not yet connected to any editor/game WorldScene automatically.

## Editor and MCP operations (Stage 3a)

When the game uses a **flat RTS grid map**, open the editor's
`Рельеф → TerraWeave` section or use the shared Workspace/MCP tools:

1. `terraweave_preview` with `{"seed":42,"reliefCm":5000,"basePeriodCm":6400,"octaves":5}`.
   It samples 9x9 heights; map contents/revision remain unchanged.
2. `terraweave_generate` with the same arguments to bake the current
   heightfield using existing `MapDoc::corners` and create an Undo step.
   By default refuses to replace authored corners or detail surfaces.
   Set `"overwrite":true` **only** when replacement is explicitly intended.
3. Generator metadata is stored under map `terraweave` with
   `version:1`, but is not automatically re-evaluated on map load.

Do not invoke flat MapDoc operations for world-space (`data.worldSpace`) or planet maps (map formats, debt G2). The
generic C++ generation API works across genres but those formats
need separate scene adapters. Preview is currently numeric, not
a GPU screenshot. Before reporting success, verify the map can undo,
redo, save, reload, and display updated terrain; log all actual test
results in `docs/terrain/AGENT_HANDOFF.md`.


## Stage 3b–3e: multi-view Arbor and opt-in native WorldScene host

- Use `makeArborImpostorAtlas(profile, seed, settings)` for 4/8/16
  camera azimuth slices in **one atlas texture** and **one Model**.
  `ArborForestAdapter` selects the tree-local view via stable
  per-species `Material` overrides and `ModelDraw::materials`;
  preserve those vectors until Renderer3D finishes its frame.
- To reduce forest-wide pop without per-tree transparent overdraw,
  set `FloraView::impostorBlendWidthCm` to an allowed nonzero band;
  the radius is deterministic for each instance. This is **not** a
  per-tree fade.
- Native users can opt in via `TerraWeaveForestScene`: add species
  before first stream/upload, update with `streamAt(cameraCm)`,
  then use `uploadModels(gfxDevice)`, `submit(renderer, originCm)`
  and `releaseModels(gfxDevice)` on the GPU-owning thread.
  `setExclusions` invalidates cached patches.
- `WorldScene` now accepts an OPTIONAL root `terraweaveForest`
  JSON block (see `docs/terrain/TERRAWEAVE.md`) and handles
  chunk cache/update/model lifecycle/draw when explicitly enabled.
  Never apply it silently to existing maps; the legacy RTS
  MapDoc editor is a separate path.
- Scatter work is bounded across the entire scene; invalid density/
  spacing or excessive resident candidate budgets are rejected.
  This initial forest scene is still **synchronous** and uses the
  first observer only. Do not claim worker async streaming, authored
  heightmap matching, navmesh/collision, or GPU validation.
- **No tests ran at user request.** Record every implementation stage
  and exact unverified status in `docs/terrain/AGENT_HANDOFF.md`.

## Scene forest preview (Stage 4, opt-in)

In the editor Terrain window, generate a TerraWeave terrain (recipe
`map.extra.terraweave.version=1`) and enable
`Показывать процедурный лес в «Сцене»`. This previews two shared
Arbor species in the editor's existing `Renderer3D`, including
branch LOD and multiview impostor selection. It does **not** add
gameplay trees to the map, ECS world, collision or save data.
Close the toggle to release GPU resources.

Implementation: `apps/editor/TerraWeaveForestPreview.h` (bounded
camera-relative scatter) and `TerraWeavePlacementMask.h` (editor-only
road/structure/water exclusions and unit conversion).
Renderer callback: `Editor::renderScene()`, after
`Renderer3D::beginScene` and before `render`.
Legacy map cells are always one metre in editor display even if
the generation recipe's source cell size differs from 100 cm; use
the conversion helpers rather than directly multiplying raw
generator positions by 0.01.

DO NOT claim this is async streaming or ECS gameplay. The preview
may stutter on first prototype upload or camera tile changes.
Scene screenshots and GPU benchmark measurements must be collected
before considering this feature production ready. Report tests
actually run in `docs/terrain/AGENT_HANDOFF.md`.

## Authored world terrain and exclusions (Stage 5)

When a native project/WorldScene forest must sit on an already-authored
heightfield, do not rewrite TerraWeave terrain noise or duplicate a
genre's collision data. Use the optional generic ForestScene hooks:

- `forest.setHeightSource(fn)`: `fn(worldXcm,worldZcm)->int32 heightCm`.
  Use a **snapshot** from the project's terrain/physics provider,
  not direct unsynchronised ECS state.
- `forest.setPlacementFilter(fn)`: `fn(const FoliageInstance&)->bool`.
  Reject roads, water, structures and unsafe slopes as necessary.
  The filter receives final sampled tree height.
- Both callbacks invalidate cached forest chunks; call
  `forest.streamAt(observer)` on the safe owning CPU stage.
  Reuse stable per-instance keys for persistence.
- The callbacks are **visual**, not a substitute for deterministic
  authoritative gameplay placement or collision. `scatter` still
  uses its own procedural noise for initial biome/height/slope
  checks; explain this limitation in agent handoff.

See `docs/terrain/TERRAWEAVE.md` and the latest
`docs/terrain/AGENT_HANDOFF.md` stage. Verify on real scenes
before claiming trees match ground physics.


## Authored WorldScene terrain + persistent tree state (Stage 6)

- When a forest is hosted by `WorldScene` with the optional
  `terraweaveForest` block, the world-streamed authored
  `ChunkCollision::terrain` samples are converted to integer cm and
  interpolated along the **same diagonal** as its actual physics
  terrain triangles by `AuthoredWorldHeightSnapshot`. Do not
  re-interpolate a bilinear heightfield for forest positions.
- `WorldScene::update` publishes one immutable snapshot of resident
  authored height tiles and collision box footprints through
  `forest.setLandscapeSources(height, mask)`. That single operation
  invalidates async work once and preserves previously published
  snapshots through shared ownership for pending worker jobs.
  An absent/unloaded tile falls back to procedural TerraWeave height;
  document potential seam/pop when streaming.
- Collision boxes are projected to XY-free world X/Z exclusion
  footprints. `FoliageExclusionMask` uses 64 m buckets for building
  rectangles; roads/water/polygons still use their existing policies.
  Standalone `setPlacementMask` is now applied even when no other
  callback is provided, in both sync and async scatter paths.
- Gameplay interactions should use
  `ForestTreeIdentity { key, speciesId }` plus
  `removeTree` / `restoreTree` /
  `setRemovedTrees` / `removedTrees`. The forest only filters
  presentation; a native game owns versioned persistence,
  server authority, ECS health/resource mechanics, physics/navmesh
  and replication. Do not allocate ECS entities for every branch or
  blade of grass.
- No stage-6 compilation/GPU/CTest was run, at user request. Cite
  `docs/terrain/AGENT_HANDOFF.md` for exact commits, limitations
  and verification status.

## Kilometre-scale Horizon HLOD (new)

Use `terraweaveHorizon` in the **WorldScene manifest** only when the
project needs a visibly distant forest/mountain skyline. It is opt-in.
Read `docs/terrain/TERRAWEAVE.md` § TerraWeave Horizon before changing
limits, CPU generation or renderer integration.

- **Near** detailed tree models, **mid** 128m forest cluster cards,
  **far** 512m cluster cards; do not allocate individual tree ECS
  entities or individual tree impostor draw calls beyond the near
  forest streaming range.
- The Horizon CPU baker samples terrain/biome masks and creates one
  shared atlas. `makeHorizonModel` creates two material primitives
  (coarse terrain + forest clusters). The existing `Renderer3D` and
  `gfx::Device` remain the only render paths.
- `TerraWeaveHorizonScene` uses the existing `AsyncChunkStream` for
  one staged region at a time; publish/upload only on the owning render
  thread, keep the old model displayed until the next completes, and
  discard a canceled cell result. Never start an unbounded future per
  camera move.
- `estimateHorizonBudget` is a **theoretical** atlas/geometry bound;
  do not confuse it with measured GPU draw calls or frame times.
  Default maximum: ~7.75 MB RGBA atlas, <8k triangles, 832 cluster
  slots. Distant trees are implied by the atlas, not generated.
- `distantTerrain` creates a coarse terrain ring outside
  `terrainBeginCm` and must not overlap an independently authored
  far-ground renderer without an ownership/clipping policy.
- Verify CTest `terraweave_horizon`, a running WorldScene and near/mid/
  far screenshots on Metal and GL/Vulkan, shadow consistency, memory,
  camera snapping and transition popping before moving Draft PR to
  review. Document untested limitations in `AGENT_HANDOFF.md`.

Known limits: crossed silhouette cards approximate the forest but are
not baked photorealistic multiview normal/depth impostors; alpha
overdraw, atlas uploads and visible transitions are not literally free.

## Horizon LOD/canopy quality (Stage 8)

`terraweaveHorizon` accepts `crownDetail` (1–3),
`orientationViews` (1–2), `nearBlendCm` (default 6000)
and `tierBlendCm` (default 16000). Default 1-view
is the inexpensive fallback for mobile; 2 views bake
separate 90-degree silhouettes into one ~14.77 MiB
RGBA atlas before mipmaps and keep the same number of
cards/triangles. The one-view atlas remains ~7.39 MiB.
Never allocate per-tree cluster draw calls for this mode.

The HLOD transition is stable **spatial atlas pixel dithering**,
not true continuous camera-time alpha fade. If both
`terraweaveForest` and `terraweaveHorizon` are
enabled, the close distance defaults to the existing
ForestScene's `view.cullRangeCm` rather than a
mismatched constant.

Use `TerraWeaveHorizonScene::runtimeStats()` to
inspect the actual running region's CPU prepare/upload
time, atlas bytes, vertex/triangle counts and pending
job state. These numbers become meaningful only
after execution on a real GPU and do not substitute
for frame-capture screenshots or render-pass statistics.
See Stage 8 of `docs/terrain/AGENT_HANDOFF.md`
for exact unverified checks and next tasks.


## Horizon asset baking, authored surfaces and quality control (Stages 9a–9e)

The implementation agent should focus on shipping function/API changes;
a separate test agent owns all actual build/CTest/GPU verification
for these stages. Update `docs/terrain/AGENT_HANDOFF.md` on each
implementation stage, stating `NOT RUN` explicitly.

- Use `HorizonSurfaceSources` with snapshot-owned
  `heightAtCm`, `biomeAt` and `allowsCanopyAt`
  to align far trees/ground with authored surfaces and
  exclude roads, structures and water. In `WorldScene`, use
  `setSurfaceSources(shared_ptr<const...>)` only on
  landscape snapshot changes, not on every frame. Existing
  `AuthoredWorldHeightSnapshot` supplies resident height tiles,
  procedural height is the fallback outside resident tiles.
- `maxCachedRegions` (0–4) keeps bounded immutable CPU
  Horizon bakes and reports `cacheHits` in `runtimeStats()`.
  `regionHysteresisCm` reduces back-and-forth rebuilds at a
  camera grid boundary. CPU retention does not eliminate GPU
  upload cost.
- Select the `HorizonQualityPreset` minimal/mobile/balanced/high
  or `terraweaveHorizon.quality` manifest string, then override
  individual fields as appropriate. All presets reuse one
  standard renderer and **do not** spawn distant tree ECS
  entities.
- Static worlds can `encodeHorizonArchive(bake, fingerprint)`
  and `decodeHorizonArchive(bytes, fingerprint)` using
  `TerraWeaveHorizonArchive.h` (format `TWH3`,
  explicit little-endian, bounded bytes, source hash and
  noncryptographic payload checksum). Default runtime has
  NO filesystem access; optionally set `HorizonArchiveStore`
  before update, or use manifest `archivePrefix` for
  **read-only** assets `<prefix>/<cellX>_<cellZ>.twh`.
- For authored terrains/masks, archive loading requires
  `authoredContentHash` / `archiveContentHash` to be
  nonzero and to change whenever the authored source
  content changes. Never silently use a procedural archive
  for a newly sculpted terrain. Missing/stale/corrupt
  archives must fall back to bounded CPU regeneration.
- Stage 9e handoff lists concrete race/round-trip/corruption,
  Metal/GL/Vulkan and FPS/RTS tests for the **testing agent**.
  The feature agent must not claim measured FPS or validation
  without those results.

## Horizon offline bulk bake and selective updates (Stage 10)

When a static game needs many Horizon regions, **do not write a new
baker** for each project. Use the host-only
`aiverse_horizon_bake` CMake tool or the reusable
`engine/world/TerraWeaveHorizonBatch.h` API:

```sh
aiverse_horizon_bake --manifest content/world.json \
  --out content/world/horizon-cache --cells -4 -4 4 4
```

The runtime will look up `<x>_<z>.twh` using its opt-in
`terraweaveHorizon.archivePrefix`. For custom authored worlds
call `bakeHorizonBatch` with your immutable terrain/mask
`HorizonSurfaceSources`, build-system writer callback, and
a stable nonzero `authoredContentHash` bound to terrain/road/water
content; the generic CLI is for procedural worlds only.
Archive format is now **TWH2**, not TWH1, because fixed atlas
slots were introduced. Always invalidate and regenerate old files
when the baker format or generator fingerprint changes.

For edit-time terrain modification, call
`TerraWeaveHorizonScene::setSurfaceSources(snapshot, editedRects)`
with world-centimetre half-open rectangles; this allows selective
CPU atlas/terrain sample regeneration when an eligible previous
bake matches. `WorldScene` already passes loaded/unloaded
authored collision/obstacle tile bounds to the Horizon adapter.
Maintain a previous immutable CPU bake only for configured
`maxCachedRegions>0`, keep GPU model until publish, and let
the existing `AsyncChunkStream` own cancel/staging/thread
lifecycle. No new ECS entities or dedicated rendering backend.

**Testing is assigned to another agent** by the user.
The function-implementation agent updates
`docs/terrain/AGENT_HANDOFF.md` after each stage and records
`NOT RUN`; do not add/invoke tests or state a pass without
external executed logs.

## Horizon incremental GPU atlas updates (Stage 11b)

When editing the Horizon GPU path, reuse
`engine/render/TerraWeaveHorizonGpuPatch.h`, not
new device APIs. The pure CPU
`horizonCanReuseModelGeometry` must gate all atlas
subregion updates; `planHorizonAtlasUpload` returns
a bounded plan or nullopt; only `gfx::Device` on
the render owner thread may apply the plan.
Geometry or terrain height/colour changes must
fall back to ordinary model upload; keep the old
proxy until the replacement has uploaded.
Do not claim partial **geometry** GPU updates:
this implementation changes texture subregions
only. The separate testing agent owns CTest,
GPU row-pitch/mipmap validation, screenshots and
performance benchmarks. Log all outcomes in
`docs/terrain/AGENT_HANDOFF.md`.

## In-place GPU Horizon terrain updates (Stage 12)

When an authored distant terrain tile changes, first try the
CPU partial Horizon bake and the **existing** GPU atlas patch path.
For a terrain vertex-only or mixed atlas+terrain edit, use
`engine/render/TerraWeaveHorizonVertexPatch.h`:

- The Horizon Model MUST have
  `batching.allowGeometryPool=false` prior to GPU upload.
  Never update a shared pool page using model-relative offsets.
- `planHorizonVertexUpload` rejects changed topology/index
  streams, altered cluster card geometry, relocated UV slots
  and any increase beyond existing conservative model/mesh/
  primitive bounds. It limits work to 20 contiguous ranges
  and 35% of terrain vertices by default.
- Check `horizonCanApplyVertexUpload` on the RHI-owning
  thread, then apply planned `gfx::Device::updateBuffer`
  calls. If the planner rejects the edit, do the safe full
  model upload rather than forcing an in-place change.
- Track `vertexPatchCount`, `vertexPatchBytes`,
  `vertexPatchRanges` and `fullUploadCount`. They do
  not establish measured performance until tests run.
- GL/Vulkan/Metal updateBuffer has a void return and GPU
  device loss isn't transactional. Test agent must validate
  offsets, bounds/culling and driver synchronization.

**Testing ownership:** Another agent runs all build/CTest,
GPU and performance checks. The current feature agent should
update `docs/terrain/AGENT_HANDOFF.md` with implementation
commits and `NOT RUN`, but must not claim success.

## GPU Horizon region cache ownership (Stage 13)

For forests spanning many kilometres, opt into
`HorizonSettings::maxCachedGpuRegions`
(0–3) and `gpuCacheBudgetMiB` (8–96)
to retain recent fully uploaded `render::Model`
regions without copying GPU resources. Use
`HorizonGpuRegionCache` from
`engine/render/TerraWeaveHorizonGpuCache.h`;
do not create per-species or per-tree GPU page
caches.

All cache `take`, `retain`, `prune`, and
`clear(device)` operations run on the
RHI owner thread. Do not cache a model from
an old authored `sourceRevision_`; never
submit a cached model after a terrain/mask
revision that could affect it. Keep the
last visible model while the new region
bakes and uploads, then retain the old
one if within the bounded LRU budget.
Always drain `AsyncChunkStream` canceled
results even when a GPU cache hit returns
without a new worker submission.

`WorldScene::shutdown(device)` MUST release
the active GPU model and every inactive
cached GPU model before the device dies.
Use `HorizonRuntimeStats` GPU cache fields
to diagnose retention; estimated GPU bytes
are NOT driver measured or GPU performance.
Build, sanitizer/CTest, Metal/GL/Vulkan,
WebGL, and benchmark execution are assigned
to the dedicated test agent. Record
`NOT RUN` until that agent provides logs.


The inactive GPU LRU also reports `gpuCacheEvictions`
alongside `gpuCacheHits`, `gpuCachedRegions` and
`gpuCachedBytes`. High eviction counts during
back-and-forth camera movement indicate an overly small
budget or frequent authored-source invalidations; adjust
`maxCachedGpuRegions`/`gpuCacheBudgetMiB` only after
the test agent collects real FPS and memory evidence.

## Horizon region crossfade (Stage 14)

The same `TerraWeaveHorizonScene` can use
`regionTransitionMs=0..1000` to interpolate
between two *already GPU-uploaded* Horizon
regions using standard `Renderer3D` model
tint alpha and its existing transparent pass.
Neighbor transitions are 240ms by default
in Balanced/High and OFF by default in
Minimal/Mobile. The old model must consume
an inactive GPU residency slot and fit
`gpuCacheBudgetMiB`; do not add an
unbounded transition buffer.

Call `finishTransition(device)` on the
owner RHI thread, keep authored-source
revision checks, and release the outgoing
model or return it to the GPU LRU when
the fade finishes. Fast teleports and
terrain revisions intentionally skip
blending. `WorldScene::shutdown(device)`
must also release any pending outgoing
model.

`HorizonRuntimeStats` tracks
`transitionStarts`, `transitioning`,
and `transitionProgressPermille`.
Tests and GPU screenshots remain the
separate testing agent's responsibility;
the feature agent must label results
NOT RUN until actual evidence exists.

## Filtered far-ground / canopy transition (Stage 15)

When modifying Horizon transitions, never blend two
full combined distant terrain meshes. Use the engine
generic `ModelDraw::primitiveMaterialFilter`:

- `-1` is the normal entire model (steady-state);
  default native project behavior remains unchanged.
- Source material `0` is one **opaque incoming**
  far-ground layer during crossfade; draw it only once.
- Source material `1` is the forest cluster canopy:
  fade outgoing/incoming models using existing
  `Renderer3D` transparent tint alpha. Partial draws
  bypass aggregate shadow/material batches and
  static cache; don't add a GPU model copy or
  separate GL/Metal/Vulkan implementation.
- Transient material-filtered draws use no persistent
  scene identity or static light-bake capture. The
  steady state returns to full unfiltered static draw.
- A→B→A while fading should reclaim the old GPU
  model directly from transition ownership; don't
  force it through a one-slot LRU that could evict it.
  Teleports outside the old far-footprint skip
  stale proxy submission until a new one arrives.
- The existing GPU cache/revision/budget checks and
  render-thread release remain mandatory.
  Document alpha/skyline limitations and leave
  CMake/CTest/device validation to the testing agent.

## Horizon far-terrain global lattice and outer skirts (Stage 16)

Never return to camera-local height sampling with
`origin + x*side/resolution`; that changed height
sampling phase between neighboring 512m camera regions
for High 64×64 terrain and non-dividing resolutions.
Always use the globally anchored signed rational
grid `floorDiv(globalIndex*regionSide,resolution)`,
also for negative world positions.

`HorizonTerrainVertex` now records
`slopeXPermille/slopeZPermille` sampled from
both neighboring globally aligned height values,
including ghost samples beyond the current patch.
For authored edits, invalidate an extra grid-step
band so dependent border normals are refreshed.

`HorizonSettings::terrainSkirtDepthCm` (0..5000)
adds a downward-facing outer skirt **inside
material slot 0** and without a new draw call.
Minimal quality disables it; Mobile defaults to
600cm and Balanced/High to 1200cm. Include
the added 4(N+1) vertices / 8N triangles in
analytic geometry budgets; changing skirts can
trigger safe full-GPU-model fallback.

Current static-content archive is **TWH3**;
TWH1/TWH2 files are obsolete and must be
rebuilt via `aiverse_horizon_bake` or runtime
fallback. World-origin agreement only holds
when the two bakes sample the same immutable
authored terrain snapshot. No CMake/CTest/GPU
results are claimed in this stage; the dedicated
testing agent owns regression and visual checks.

For standalone native terrain/HLOD producers, call
`makeHorizonTerrainLattice(settings,cameraXcm,cameraZcm)`
and `worldX(i)/worldZ(i)` (including ghost indices)
instead of duplicating grid arithmetic. The same helper
is used internally by `bakeHorizon` and protects against
invalid zero-resolution division.

## Horizon near-ground ownership and TWH4 (Stage 17)

Do not delete far Horizon quads just because
they are within a hard-coded radius. Prefer
`HorizonSurfaceSources::ownsNearTerrainRect`
when resident near-ground geometry is
available. `WorldScene` uses immutable
`AuthoredWorldHeightSnapshot::coversRect`
to assert **full** half-open rectangle
coverage. Missing near terrain must retain
far-ground geometry; a partial overlap must
not be falsely classified as fully covered.

`HorizonBake::nearOwnedQuads` carries
one 0/1 flag per far cell. `makeHorizonModel`
removes fully owned quads, and optionally
adds a short `innerTerrainLipCm` (0–200cm,
default 40cm), bounded to 512 seam
segments and **no extra material or
draw call**. Incomplete coarse cells can
still overlap near meshes; don't claim
exact polygon clipping.

The far-terrain lattice uses
`terrainGridSnapSteps` (1..16, default 4)
and nearest signed global-grid alignment
to reduce mountain silhouette movement
during 128m forest-atlas updates.
Minimal=1, Mobile=2, Balanced/High=4.
The distant forest radius must remain
inside the guaranteed terrain coverage
for those snap offsets (roughly 5+ km).

Current archive is **TWH4**. Near ownership
maps, inner seam depth and snapped grid
settings must be reflected in archive
version and fingerprint; old TWH1–TWH3
assets must be rebaked. Keep settings
and bake extensions trailing so native
C++ aggregate initializers stay usable.
GPU index topology changes invalidate
partial VB/atlas reuse and trigger
full upload. All validation is owned
by another test agent; mark NOT RUN.

## Exact near-ground rectangle clipping — TWH5 (Stage 18)

For `WorldScene` worlds with loaded near terrain,
implement `HorizonSurfaceSources::ownsNearTerrainRect`
AND `collectNearTerrainRects` using a single immutable
height snapshot. The second callback returns sorted,
non-overlapping half-open world-centimetre rectangles;
the core accepts at most 1024 per far region.

`planHorizonNearGroundClipping(bake)` in
`engine/render/TerraWeaveHorizonClip.h` uses only CPU
polygon subtraction, preserves the two original coarse
triangle planes and their winding, and emits no more
than `maxNearClipTriangles` partial triangles. The
`makeHorizonModel` stage interpolates vertex height,
normal, UV and colour barycentrically on those planes.
All geometry remains on material slot 0, and the
existing forest material remains slot 1. Do not
create one material/model/draw per near tile.

Quality caps: Minimal 0 (feature off), Mobile 512,
Balanced 2048, High 4096; manifest accepts 0..8192.
A geometric budget overflow triggers a complete
fallback to coarse Stage 17 full-quad ownership,
not partially applied clipping. UI diagnostics:
`nearClipQuads`, `nearClipTriangles`,
`nearClipFallback`. In-place GPU patch reuse
MUST compare stored clip rectangles/settings and
fall back to a full model upload on topology changes.

Current static atlas archive is **TWH5**. It stores
bounded near coverage rectangles and a cap with a
new fingerprint; TWH1–TWH4 must be regenerated,
not silently interpreted as current data. The cut
is exact in X/Z, not a height-aware vertical weld;
keep that documented until real GPU tests prove
a stitched seam. Separate test agent owns all
build/CTest/platform rendering/performance work.

## Height-aware Horizon near/far seam welding (Stage 19 / TWH6)

For authored near terrain, supply **all three callbacks from the same
immutable snapshot**: `ownsNearTerrainRect`,
`collectNearTerrainRects`, and
`nearGroundHeightAtCm` (optional signed-centimetre surface
height, nullopt outside resident near-ground tiles).

The CPU worker or offline `bakeHorizonBatch` must call
`populateHorizonNearSeamSamples(bake,source)` after
`bakeHorizon` and before converting to a render Model,
caching or archiving it. Do not query mutable collision/ECS
data from `makeHorizonModel` or the renderer. The sample
table uses Q16 world-centimetre X/Z keys and max 4096
unique near-edge positions; a missing required height
must disable the *whole* optional height-weld table rather
than leaving a half-welded seam.

`makeHorizonModel` replaces only exact clipped-edge Y
with the baked near-tile surface height and retains the
far-source plane on interior clipped vertices. This is
still the **same** bounded triangles and single
material-0 terrain primitive. Observe
`weldedNearVertices` and `maxNearWeldDeltaCm`
in `HorizonRuntimeStats` when deciding whether extra
normal/slope smoothing is needed.

The current archive is **TWH6**, not TWH5. It persists
all bounded seam samples and changes the generator
fingerprint; TWH1–TWH5 static assets must be
rebaked. Tests, CPU clipping fixtures, CTest, MSVC/Clang,
Metal/GL/Vulkan captures and benchmarks belong to the
dedicated testing agent; do not mark them passed from
source code review alone.

## Horizon seam slope and normal policy (Stage 20 / TWH7)

When building precise near/far terrain cuts, use
`maxNearWeldSlopePermille` (0–8000, default 2500)
and `nearSeamNormalBlendPercent` (0–100, default 65)
from shared `HorizonSettings`. Both are configured
in the opt-in `terraweaveHorizon` manifest.

`populateHorizonNearSeamSamples` must preflight the actual
3D triangle wedge BEFORE committing any near-height samples.
If a weld newly exceeds the slope limit, **clear the entire
near-height sample table** and set
`HorizonBake::nearWeldSlopeFallback`. Preserve the accurate
X/Z near rectangle clipping; do NOT silently clamp a seam
vertex's Y and describe it as welded. A large near/far
height difference may need a future wider transition mesh.

`makeHorizonModel` groups clipped corner positions by
world X/Z plus resulting Y and uses area-weighted repaired
face normals. Only the existing clipped vertex normal
attributes are blended; the near collision or authoritative
terrain never changes. Avoid extra tree draws or new GPU
geometry solely for normal shading.

`HorizonRuntimeStats::smoothedNearNormals` and
`nearWeldSlopeFallback` survive GPU model cache reuse.
Current archive is **TWH7**; all previous TWH1–TWH6 assets
must be rebaked after the new version/fingerprint. Keep
the per-stage handoff and explicitly mark tests NOT RUN
until the separate test agent supplies compiler, CTest,
and real Metal/GL/Vulkan evidence.

## Q16 authored seam normals and TWH8 (Stage 21)

Use `AuthoredWorldHeightSnapshot::sampleQ16` for precise
fractional near-terrain X/Z, preserving the old `sample`
API for integral world-centimetre callers. Provide
`HorizonSurfaceSources::nearGroundHeightAtQ16Cm` from
the SAME immutable authored source as
`collectNearTerrainRects` and `nearGroundHeightAtCm`
where possible. Native games may omit the Q16 callback
to retain legacy integer-centimetre seam behavior.

`populateHorizonNearSeamSamples` samples exact clipped
seam positions (Q16), clamps high half-open tile
boundaries by only one Q16 unit, and computes optional
bounded slope X/Z with a +/-200cm tile-local stencil.
Missing derivative input marks `nearNormalValid=false`;
never fabricate a normal or partially weld a missing
height. The Stage 20 `maxNearWeldSlopePermille`
all-or-none safety guard remains mandatory.

In `makeHorizonModel` use authored near-surface
normal targets at welded edges when available; use
Stage 20 area-weighted face normals otherwise.
`HorizonRuntimeStats::matchedAuthoredNearNormals`
reports actual authored-normal matches; it is distinct
from `smoothedNearNormals`. Neither changes GPU
geometry allocations or draw calls.

**TWH8 is the current archive version.** It stores two
signed normal slopes and a validity bit alongside each
height sample; existing TWH1–TWH7 binaries are stale.
Atlas-only patch eligibility must compare all seam
normal/height fields; a vertex patch can apply if the
index layout and bounds are still safe. The test agent
owns all CMake/CTest, archive roundtrips, cross-platform
GPU screenshots and profiling. Label them NOT RUN
until logs exist.


## Stage 22 — current Horizon seam and diagnostics recipe

These rules apply when implementing **or consuming** TerraWeave
Horizon in native C++ games, the generic WorldScene adapter or editor
preview. Do not introduce genre-specific FPS/RTS dependencies.

1. **Capture one immutable authored height snapshot per bake.**
   Keep `HorizonSurfaceSources::nearGroundHeightAtCm` and optional
   `nearGroundHeightAtQ16Cm` from the SAME snapshot used by
   `collectNearTerrainRects`. If available, also supply
   `nearGroundContinuousSlopeAtQ16Cm` with signed Q16-centimetre
   arguments and an `optional<pair<int32_t,int32_t>>` result.
   `WorldScene` already wires these callbacks. Native providers may
   omit optional callbacks without breaking older terrain.

2. **Use neighbor-aware normals only across continuous authored tiles.**
   `AuthoredWorldHeightSnapshot::continuousSlopeQ16` uses a bounded
   200cm default radius and 1cm default boundary-height tolerance.
   It returns signed X/Z permille slopes, or nullopt when a tile is
   missing or has a real seam discontinuity. In
   `populateHorizonNearSeamSamples` prefer the callback, then the
   existing tile-local Q16 derivative, then
   `makeHorizonModel`'s area-weighted face-normal fallback.
   Never invent missing normals; do not alter authoritative physics,
   collision, triangle topology, weld slope limits or RHI layouts.

3. **Read `HorizonRuntimeStats` as a state machine, not as raw numbers.**
   It is returned by `TerraWeaveHorizonScene::runtimeStats()`.
   Use these conditions:
   - `requestedRegionPresent` before reading `requestedCellX/Z`.
   - `activeRegionResolved` before reading `activeCellX/Z`.
   - `activeRegionEmpty` means an accepted no-model bake, not a job still running.
   - `activeRegionPresent` means drawable model only.
   - `requestedRegionPending` means selected target is unresolved,
     different from active cell or at an old source revision; consult
     `preparing` separately for actual CPU worker activity.
   - `staleProxy` means `activeRevision != sourceRevision` for a resolved
     active cell, including resolved empty cells; it does not by itself
     report a wrong-camera-cell teleport.
   - Cell X/Z values are middle-tile grid coordinates, not centimetres.
     A requested region is chosen after camera hysteresis.

4. **Never interpret unknown provenance as zero.**
   Only present `continuousNearNormalSamples` and
   `localFallbackNearNormalSamples` as measurements when
   `nearNormalProvenanceAvailable` is true. They count **unique seam
   sample points**, not pixels, GPU vertices or draw calls.
   `matchedAuthoredNearNormals` is a **render-vertex** count.
   TWH8 archives store sampled slopes/validity but intentionally do NOT
   store provenance; archived bakes can report unknown counters.
   A fresh bake may legitimately have valid zero counters.
   GPU LRU retention/restoration propagates provenance and availability.

5. **Preserve lifecycle and patch semantics.**
   The CPU worker produces bounded immutable bakes; only the owning
   render thread may change RHI state. The Horizon scene may retain
   the previous GPU proxy when the authored source revision advances.
   `shutdown(device)` clears active/requested cells and diagnostic
   stats. Atlas-only patch checks must reject altered seam normal/height
   fields; use the existing compatible partial vertex update or full
   upload fallback. The current **TWH8** layout/fingerprint must remain
   unchanged unless a deliberate format migration is documented.

6. **Handoff after every code or documentation stage.**
   Record the exact branch and source commit hashes, files/API touched,
   actual verification (do not claim CTest/GPU validation from a GitHub
   commit), limitations and the next implementation/test task in
   `docs/terrain/AGENT_HANDOFF.md`. Keep PR #24 Draft until separately
   verified.

### Practical host-side status check

```cpp
const auto stats = horizon.runtimeStats();
if (stats.requestedRegionPending) {
    // Not resolved for selected camera cell/revision. Check stats.preparing.
}
if (stats.activeRegionResolved && stats.activeRegionEmpty) {
    // Resolved empty region: do not keep requesting a mesh just because
    // activeRegionPresent is false.
}
if (stats.staleProxy) {
    // Rendered/resolved result reflects an older source revision.
}
if (stats.nearNormalProvenanceAvailable) {
    reportSeamNormalSamples(stats.continuousNearNormalSamples,
                            stats.localFallbackNearNormalSamples);
} else {
    reportUnknownSeamNormalProvenance();
}
```

The reporting functions above are pseudocode host callbacks, not
AIVERSE APIs. For the exact field semantics and source callback
contracts, see `docs/terrain/TERRAWEAVE.md` Stage 22.

### Required independent test-agent acceptance

- C++20 build for target platforms; no transitive include assumptions.
- Q16 negative coordinates, integer/fractional heights, adjacent
  continuous/discontinuous/missing tiles and half-open corners.
- Source-revision changes while GPU proxy remains, cache hit, partial
  VB/atlas/full GPU paths, empty model, teleport, camera hysteresis
  and shutdown.
- TWH8 archive hit vs newly generated provenance availability,
  exact old-format rejection and never asserting unknown counts
  as observed zeros.
- Verify unchanged draw/index/triangle budget, capture real
  Metal/GL/Vulkan screenshots and benchmark overdraw/frame time.

**Feature-agent validation state: NOT RUN** (code/docs committed only).

## Stage 24 — forest harvesting and regrowth lifecycle rules

**Source feature committed; tests intentionally deferred.** Native projects can use the existing `ForestTreeIdentity{key,speciesId}` and the new sparse `ForestRegrowthSchedule` to restore harvested decorative trees without allocating one ECS entity per tree, rebuilding scatter patches or uploading new models.

- `TerraWeaveForestScene::removeTree(id)` hides a tree and cancels its regrowth schedule. `restoreTree(id)` clears both hidden and scheduled state; `setRemovedTrees(ids)` replaces saved removal data and overrides any matching schedules.
- `scheduleRegrowth({id,regrowAtTick,matureAtTick,initialScalePermille})` atomically replaces that key's schedule and clears its explicit removal. The tree is not rendered until `regrowAtTick`; thereafter its *presentation-scale copy* interpolates from 1..1000 permille to the generator's full scale. `matureAtTick==regrowAtTick` is instant.
- `setPresentationTick(gameplayTick)` uses authoritative simulation/replay time; do **not** use wall time, worker elapsed milliseconds, global RNG, floats or genre-specific components. Tick changes do not invalidate async chunks. Persist sorted `regrowthSchedules()` separately from `removedTrees()` in native save/replication; `setRegrowthSchedules` validates/restores bulk schedules.
- Bounded max 1,000,000 records and max 1e12 tick interval prevent unbounded work and integer arithmetic overflow. Duplicate saved keys, invalid scales/ticks and zero species must be rejected.
- `world::WorldScene::forestScene()` returns the optional generic forest pointer (null when the world manifest did not opt in). For host-side manipulation include `engine/world/TerraWeaveForestScene.h` explicitly; avoid genre adapters in engine/world.
- `ForestSceneStats::scheduledRegrowth` and `presentationTick` are trailing diagnostics. Regrowth is **visual**: the gameplay authority owns resources, collision, destruction, navmesh, persistence and replication. Far Horizon cluster HLOD does not yet reflect per-tree removals; do not claim forest-wide harvest parity.

**Next functional work** before the separate test phase: add bounded harvested-area masks / multi-tree clearings in Horizon from authoritative world patches, or a compatible seasonal growth/dormancy source shared by Flora and Horizon. Do not add tests or run CTest in this feature-first phase unless the user changes priorities. Always append an exact per-stage handoff record after coding.

## Stage 25 — authoring runtime forest clearings across LODs

Use `world::WorldScene::setVegetationClearings(std::vector<terraweave::RectCm>)` to opt in to whole-area forest removal or restoration. This is **not** the same as the sparse per-tree regrowth overlay in Stage 24: rectangle clearings are incorporated into a shared, immutable `FoliageExclusionMask` used by both `TerraWeaveForestScene` and `HorizonSurfaceSources::allowsCanopyAt`. Changed and removed clearings must rebake only via the existing async source-revision invalidation, not by mutating GPU models or a worker-captured callback in place.

- Coordinates: signed world centimetres, half-open min/max X/Z. Rectangles must be nonempty, within `kWorldLimitCm`, <=4096 input shapes. The setter sorts and deduplicates, making unchanged calls no-ops.
- Keep previous **and new** rectangles in the Horizon edited bounds when changing/clearing masks. Otherwise older canopy atlas cards can stay visible after restoring an area. Use the existing bounded full-rebake fallback for oversized edits.
- `WorldScene::update()` is the source publication point. Native hosts call the setter on the scene-owning update thread, never concurrently with a renderer draw or async callback.
- Save `vegetationClearings()` and restore via the setter; gameplay still owns authoritative construction, resource harvesting, collision/navmesh, network and save versioning. Do not introduce RTS/FPS-specific dependencies or per-tree cosmetic ECS entities.
- The far HLOD atlas currently samples mask positions rather than tracking every individual generated near-tree identity. Rectangular clearings suppress far canopy; Stage 24 individual regrowth is near-only. Fully empty cluster cards and visual alpha transitions still require future optimization, not an unverified claim of perfect GPU performance.

**User preference:** finish functional features before running builds/CTest. After each coding stage append an agent handoff with exact commits, changed paths, public API, *actual* checks, limitations and next feature. All GPU/CI tests remain assigned to the later testing stage.

## Stage 26 — native tree selection without per-tree ECS entities

For gameplay interactions that require identifying a nearby planted tree, call `TerraWeaveForestScene::nearestTreeAt(xCm,zCm,radiusCm)` or `treesInRect(RectCm,maxResults)`. They query *already-resident* CPU foliage patches and share the exact removal/regrowth filtering of `visibleBatches()`. Avoid rebuilding procedural chunks merely to select one tree. Use `ForestTreeIdentity{key,speciesId}` as the stable handle, never the position of an instance in a render batch.

Queries use signed world-centimetre coordinates and are bounded: a nearest radius of 1..10 million cm, or up to 100,000 returned rectangle results (caller should normally request far fewer). Tied distance sorting is deterministic by species/key; rectangle queries sort the result by the same identities. The source does not include remote/unloaded trees. The authoritative game retains collisions, harvesting decisions, inventory, pathfinding, networking and save state; no RTS/FPS-specific runtime is required.

**Features-first policy:** do not start a CTest/GPU troubleshooting loop until feature implementation is complete or the user reprioritizes. Append exact code/docs commits and next step to `docs/terrain/AGENT_HANDOFF.md` at every implementation stage.

## Stage 27 — seasonal canopy policy shared with Horizon

Use the reusable `engine/world/TerraWeavePhenology.h` POD `CanopyPhenology` for biome/year/weather-driven **presentation**. It defines broadleaf/evergreen cover [0,1000] and RGB tint multipliers [0,2000], all integer permille. A fully default-constructed value MUST preserve the previous green, full-canopy output.

- Native `WorldScene::setVegetationPhenology(value)` or directly `TerraWeaveForestScene::setPhenology(value)` applies per-species Arbor leaf-material and shared impostor-override appearance on the caller's render/update thread. No near scatter resample or per-tree ECS entity is needed. Conifers use evergreen cover; other TreeProfiles use broadleaf cover. Bark stays unchanged on near geometry.
- `HorizonSurfaceSources::phenology` is an immutable value in the same worker snapshot as authored heights, biomes, masks and near seam sources. Horizon CPU baker deterministically thins sampled broadleaf/conifer crowns and adjusts leaf RGB in the **existing** shared atlas; near-ground height and terrain mesh remain unchanged.
- Changing seasonal policy in `WorldScene` queues one Horizon source revision on the next update, not a terrain edit, and does not cancel Flora workers. Do not mutate `ModelDraw::materials` borrowed vectors after draw submission until the frame finishes.
- Since TWH8 stores **no season key**, its static disk archives MUST NOT be used for a nondefault policy. Keep the nondefault-season bypass until a deliberate multi-season fingerprint/archive asset migration is implemented. Default archive reuse continues.
- Seasonal alpha blending can increase GPU overdraw. An impostor billboard combines trunk and leaves in one atlas, so season fade applies to the whole impostor; do **not** claim pixel-accurate leaf-only seasonal impostors or identical near/far morphology. Future improvements need dedicated trunk/leaf channels or an explicit shared shader.
- PHYSIS/weather/calendar modules are upstream **providers only**. Never introduce direct PHYSIS-to-renderer dependencies or genre-specific seasons inside TerraWeave. The host chooses values and persistence/replication policy.

**Validation intentionally deferred:** no CMake, CTest, graphics backend screenshots or measurable perf evidence yet. User requested features first. Update `docs/terrain/AGENT_HANDOFF.md` after each functional step.

## Stage 28 — PHYSIS-neutral per-tree wind presentation

Use `engine/world/TerraWeaveWind.h` and `ForestWindState` to pass optional wind from a game's PHYSIS/weather adapter; do not link TerraWeave directly against any genre or physical-weather solver. The caller provides horizontal world X/Z velocities in **cm/s** and a simulation tick. Reject magnitude beyond 5000cm/s, gust outside [0,1000], cycle outside [8,4096] ticks or max lean beyond 3000 millidegrees. Default zero velocity preserves previous rendering.

- Native `WorldScene::setVegetationWind(value)` and `setVegetationPresentationTick(tick)`, or direct `TerraWeaveForestScene::setWind` / `setPresentationTick`, feed `ArborForestAdapter`.
- `forestTreeLean(state,tick,stableKey)` returns bounded signed milli-degree X/Z lean using integer piecewise-linear waves with stable hashed phase. Root sway transforms are applied in world space before local tree yaw, after origin rebasing. Do not feed renderer sway transforms into authoritative collision, navmesh, physics, networking, replay checksums or harvest calculations.
- This is **whole-tree cosmetic lean**, not animation of individual branches, leaves or trunk deformation. Impostor quad leans as a unit; far Horizon is intentionally static. Zero-wind path is unchanged; no new GPU models, passes, procedural chunk rescatter or Horizon archive migration.
- Host must not update wind state during `Renderer3D` submission/rendering. Use deterministic tick values and make scene setup/update single-thread-owned. Tree-model GPU buffers are only touched by the existing upload/release lifecycle.

**Testing is postponed by user instruction.** The later agent should benchmark large forest draw rates, camera motion and origin rebasing, verify zero-wind parity, amplitude bounds, negative wind, different tree keys and native PHYSIS integration, plus real Metal/GL/Vulkan visuals. After each feature commit, record exact source SHA, API, actual checks, limitations and next agent task in `docs/terrain/AGENT_HANDOFF.md`.

## Stage 29 — bark/foliage impostor atlas separation

For `makeArborImpostorAtlas(profile, seed, settings)`, assume **two** mask layers per azimuth in **one** shared RGBA8 atlas: bark tiles first, foliage tiles second. The resulting model has ONE node and mesh, two cutout primitives (bark material slot 0, foliage slot 1), 8 vertices, 12 indices. The foliage quad sits 2cm toward camera-facing local +Z to avoid z-fighting. The output `viewMaterials[azimuth]` contains two material overrides with independent UV offsets/scales referencing `baseTex=0`; these vectors must remain alive until the renderer finishes.

- Never seasonally tint or fade `materials[0]` of the impostor: the bark stays visible. Apply `CanopyPhenology` to foliage `materials[1]` only. At 0% cover set `ModelDraw::primitiveMaterialFilter=0` (bark only); restore `-1` for partially or fully leafed trees. The same source primitive convention is used by near Arbor BranchLOD.
- Max atlas width is 8192 pixels and must account for *both* pages: `2 * tile.width * azimuthViews <= 8192`. The change doubles default atlas RGBA8 bytes and can increase material batches/draws. Do not claim zero GPU cost, and do not split this into per-tree GPU textures.
- The *standalone* `makeArborBillboardModel` remains a legacy single-view, single-primitive utility. Do not apply the new 8-vertex layout to it without updating all consumers.
- Existing model test `tests/terraweave_model_test.cpp` still asserts the OLD multi-azimuth 4-vertex/6-index/one-material and atlas width. **Tests are intentionally deferred** while new features are being finished; the testing agent must update the assertions and run targeted/CI GPU validation later.
- The far `Horizon` canopy uses a different statistical HLOD atlas; these near-tree bark/leaf pages do not alter TWH8 archives or the far forest tree samples.

Per user instruction, after each feature stage append `docs/terrain/AGENT_HANDOFF.md` listing exact commits, affected APIs, actual verification, limitations, next concrete step, current branch and PR state. Never label a source-only commit as successfully compiled or GPU-tested.

## Stage 30 — rigid hierarchical BranchLOD wind with bounded poses

Use `ForestWindState::branchFlexPermille` (0..1000, default 600) to opt into or tune independent near-tree branch joint motion. Keep `xCmPerSec/zCmPerSec` and caller tick from existing PHYSIS-neutral bridge. `0` disables only per-branch articulation and preserves Stage 28's root-only sway. Do not create gameplay ECS components for cosmetic tree joints.

- `ArborForestAdapter` caches high-detail tree branch start pivots per **species prototype**, then evaluates child rotations relative to their parent node transforms using existing `ModelDraw::nodeWorld`, without CPU mesh rebuild, skinning, new shaders or RHI allocations.
- High/Medium/Low near foliage tiers use 100/65/25% of requested branch flex; far impostor and Horizon use no branch articulation, preserving cheap distant rendering. The original whole-tree root tilt remains for every tier.
- `TerraWeaveForestScene::setBranchPoseBudgetBytes(0..8MiB)` sets the per-forEachDraw CPU pose memory ceiling (default 4MiB). When exhausted the remaining trees use root-only motion, not unbounded per-tree pose allocation. This setting is independent of gameplay network replication.
- Poses are stored in a stable deque until next `forEachDraw()`. `Renderer3D::drawModel` immediately copies node transforms; callers collecting `ModelDraw` values must not dereference stored `nodeWorld` after the adapter's next submission and must not invoke its mutable pose arena from multiple threads simultaneously.
- Root/branch angles are **render-only**, not physics deformation or procedural tree skeleton edits. Verify that draw culling and per-node LOD remain conservative under poses. PHYSIS is an optional upstream data supplier only.

**Testing deferred** at user request. Dedicated test agent needs to run C++ builds/CTest plus Metal/GL/Vulkan visuals, verify parent-pivot continuity, material borrowed-pointer lifetime, 0 budget/root-only case, limits, dense forest CPU budgets and native PHYSIS integration. Until then mark code as committed, NOT VALIDATED. Update `docs/terrain/AGENT_HANDOFF.md` after every stage.

## Stage 31 — GPU crown flutter through existing Shader Graph

To opt into shader-assisted crown movement while preserving the existing CPU root/branch sway, use the PHYSIS-neutral `ForestWindState` and `WorldScene::setVegetationWind` plus `setVegetationPresentationTick`. Do not create a new render backend, compute pass, per-tree shader program, weather ECS dependency or TWH8 atlas variant.

- `engine/render/TerraWeaveVertexWind.h` owns the **trusted first-party** shared `canopyWindGraph()` (`render::graph::Program` with GLSL+Metal `vertexOffset` and unchanged fragment output). The graph's input wind is the per-instance, already available `I.anim` float4, NOT wall-clock ShaderGraph time. Its four values are packed from source horizontal velocities, simulation tick/cycle, tree yaw and gust policy. Keep `sg_color.a` as 0..1 root-to-canopy vertex weight and `vertexColors=false` for foliage fragment materials.
- The generic renderer now permits `ModelDraw::useVertexParameters`, `vertexParameters` and `maxVertexOffsetMetres`; params are placed in rigid U0 Inst.anim when no baked skin or lightmap occupies it. This DOES NOT add to the 144-byte U0 layout. Never enable for skinned/baked/lightmapped meshes without a separate parameter channel. Use an honest finite local-space offset envelope; unknown arbitrary ShaderGraph vertex offsets retain conservative no-cull.
- Arbor BranchLOD leaf vertices carry alpha height weight; bark keeps its original geometry/material. Seasonal foliage material variants and split impostor foliage (slot 1) use shared graph when wind and branch flex are nonzero. Winter bark-only draws do not submit the hidden leaves. Impostor foliage weights start at 0 at ground and end at 1 at crown top.
- Horizon HLOD keeps terrain material slot 0 **unmodified**, with forest card material slot 1 using the same graph. In `TerraWeaveHorizonScene::submit`, the active and transition region share a bounded upper-card sway without worker regeneration, upload changes or atlas archive migration. The bottom card vertices have zero weight; top vertices have full weight. `setWind` and `setPresentationTick` are owner-thread APIs; a WorldScene host forwards the same values to near and far components.
- Default no-wind behavior must be unchanged, while positive validated wind avoids shader graph compilation per tick by reusing a single static `Program` instance. To reduce distant motion, scale near High/Medium/Low/Impostor GPU flutter 100/75/50/35% and Horizon 30%. Actual GPU material batching and culling must be measured before performance claims.
- `Renderer3D::drawModel` already supports arbitrary graphs with vertexOffset. The special bounded-frustum/LOD path applies only when callers specify an accurate positive bound; do not silently infer bounds for unknown custom materials.

**User instruction:** functions first, tests later. After every feature commit, append the exact source SHA(s), changed API, what was actually checked, risks and next step to `docs/terrain/AGENT_HANDOFF.md`. Dedicated test agent still needs to migrate Stage 29 model tests, compile C++20 and run backend shader/GPU QA on Metal/GL/Vulkan; do not mark this new render path verified until that is done.

## Stage 32 — immutable spatial wind grid and HLOD macro transition

When PHYSIS/gameplay weather differs across map regions, publish a **small immutable presentation wind lattice** through `engine/world/TerraWeaveWindField.h` rather than adding a PHYSIS dependency to TerraWeave or one ECS wind component per cosmetic tree. The host can set `WorldScene::setVegetationWindField(shared_ptr<const ForestWindField>)`; standalone `TerraWeaveForestScene` and `TerraWeaveHorizonScene` expose the same setter and getter.

- `ForestWindField`: origin X/Z signed world cm, positive `spacingCm`, 2..64 nodes each axis, row-major `ForestWindSample` values (signed X/Z cm/sec and gust permille), at most 4096 nodes. Use `validate()` before publishing; valid node wind magnitudes cannot exceed 50m/s. Field remains **immutable while in use**; publish a new `shared_ptr<const...>` snapshot to update values, not mutable callbacks captured by async workers.
- `sampleForestWindField(field,x,z,fallback)` performs Q16 bilinear interpolation and a half-cell interior feather to uniform `ForestWindState` at the border; outside the field it is exactly the fallback. `blendForestWind(local,macro,macroPermille)` mixes only velocity/gust, preserving other policy controls from `setVegetationWind`.
- Near `ArborForestAdapter` samples local wind at each resident tree. From `FloraView.mediumRangeCm` to `cullRangeCm`, wind smoothly approaches the sample at the observer position; this reduces the switch to the distant macro forest's movement. The same per-tree sample drives whole-tree root lean, budgeted branch-node poses, and the existing GPU `vertexOffset` crown flutter — do not sample three different providers for the same tree.
- Horizon samples the field once at its observer position per `submit`; active and outgoing HLOD crossfade models share that macro wind, keeping one atlas/model and no per-frame CPU re-bake. This is an **aggregate approximation**, not per-cluster exact PHYSIS wind. Individual distant clusters cannot currently have independent wind vectors within the shared material; propose a bounded GPU grid input only if profiling/quality justifies the added RHI resources.
- Updating the wind grid is a presentation setting change only. Do not invalidate procedural scatter seeds, WorldScene authored heights, collision, terrain mesh, TWH8 archive, ECS authoritative state or horizon source revisions. Keep optional/null world behavior and the uniform wind fallback.
- CPU integer interpolation is deterministic on validated values; GLSL/MSL floating sine is *not* guaranteed bitwise equal across devices. Preserve the signed world-centimetre convention including negative coordinates.

**User order:** finish all functional features, tests later. After each bounded stage, append `docs/terrain/AGENT_HANDOFF.md` with exact changed files/commit, public API, actual checks, limitations and concrete next step; never claim queued CI or unexecuted GPU shader tests pass.

## Stage 33 — procedural variation within distant Horizon HLOD forest

A far Horizon region has a single shared forest material, atlas and draw path. To avoid the old "every forest cluster sways identically" effect **without allocating per-cluster entities, textures, uniforms or per-frame atlas updates**, use the dedicated Stage 33 `horizonSpatialWindGraph()` with stable world-anchored metadata from `horizonSpatialWindVertexColor(worldXcm,worldZcm,seed,top)`.

- At `makeHorizonModel` time, assign the SAME RGB8 value to all vertices of the two crossed cards of one forest cluster, sampled from smooth 2.4 km deterministic world-centimetre noise. Only alpha changes with crown height (0 bottom, 255 top). `Material::vertexColors=false` keeps the vertex attributes from tinting the fragment RGBA mask.
- In the existing GLSL/Metal `vertexOffset` hooks, `horizonSpatialWindGraph` rotates the macro wind up to ±30 degrees, scales its strength 0.75..1.25, and offsets its phase using the per-card RGB values. Bottom vertices do not move. No extra GPU buffer or render pass; one shared program is reused across all clusters and game ticks.
- The macro vector still comes from `TerraWeaveHorizonScene::setWind` and its immutable `ForestWindField` sampled at the latest observer position. The near Flora system continues to sample the field at each tree and blend near-to-far toward the observer macro (Stage 32). **Do NOT claim exact PHYSIS-per-cluster wind**: the new differences are procedural subvariation on top of one macro vector, not direct samples from remote spatial field nodes.
- `TerraWeaveHorizonScene::setSpatialWindVariation(bool)` and native `WorldScene::setVegetationHorizonSpatialWind(bool)` (default true) switch between this spatial graph and the old uniform macro `canopyWindGraph`. With zero wind, leave graph disabled entirely. Switch on the scene owning render/update thread before frame submission.
- Ensure no source fingerprint/TWH8 changes, no Horizon atlas re-bake or vertex-buffer updates for wind ticks. World coordinate noise/encoded RGB must be independent from camera region/origin to prevent visible phase jumps on region transitions. Maintain Stage 31 conservative 0.65m displacement envelope.
- The additional per-vertex trig is not proven free: benchmark GPU cost, shader graph compatibility and visible near/Horizon transition quality before production. Keep the PR Draft and defer CMake/CTest/GPU checks per the user's feature-first instruction.

After every functional feature, append a handoff in `docs/terrain/AGENT_HANDOFF.md` with commit SHAs, source files, architecture/API, actual verification vs unrun tests, limitations and concrete next step for another agent.

## Stage 34 — exact per-cluster PHYSIS wind with bounded GPU vertex patches

When distant forest regions must reproduce **different PHYSIS velocities at different world locations**, use the opt-in `WorldScene::setVegetationHorizonExactWindField(true)` alongside `setVegetationWindField(shared_ptr<const ForestWindField>)`. This is separate from Stage 33's **procedural** spatial variation. The exact mode has precedence while a valid non-null field is present; disabling exact mode or clearing the field restores Stage 33 metadata at the next safe render-owner update, without a Horizon CPU atlas bake.

- `engine/render/TerraWeaveHorizonWindPatch.h`: `HorizonForestWindOverlay` retains a copy of ONLY the existing contiguous distant forest-card vertex range (max 2 MiB CPU per model), exact cluster centre coordinates, a revision tag. `captureHorizonForestWindOverlay(bake, preparedModel)` must happen **before** `render::uploadModel` discards CPU vertices. It is moved with each `HorizonGpuRegion` through the GPU cache and crossfade paths; it must never be detached from its matching GPU model.
- `horizonFieldWindVertexColor(sample,top)`: RG8 stores signed wind X/Z in [-5000,+5000] cm/sec, B8 gust in [0,1000] permille, A8 canopy height weight (0 bottom, 255 top). Zero velocity MUST encode exactly to R=G=128 and decode back to zero. Values are quantized (~40 cm/sec); do not claim bitwise-exact PHYSIS velocities.
- `horizonExactFieldWindGraph()` in `TerraWeaveVertexWind.h` uses one shared GLSL/Metal `vertexOffset` program for all cluster cards. U0 `Inst.anim` carries only the common policy strength and caller tick phase; per-cluster wind comes from the uploaded vertex RGB. There is no new per-cluster uniform, atlas, shader instance, buffer allocation or ECS component. No per-tick VB upload.
- On a new immutable PHYSIS field snapshot or changed uniform fallback wind, the scene increments `windFieldRevision_` (separate from authored terrain/biome source revision). `HorizonScene::update(device)` tries a **single contiguous VB update per visible model**, active first then crossfade, with **2 MiB total per update**. A changed colour range is applied all-or-none; never draw partially decoded old/new PHYSIS colours with the exact shader. If the RHI cannot safely update shared buffers or the budget is exceeded, retain macro/canopy wind graph until the later update succeeds. A no-op (identical quantized values) advances the revision without a GPU call.
- `HorizonGpuRegion::forestWind` is a trailing field to preserve existing aggregate users. Cached regions preserve their CPU overlay alongside the model; after re-adoption a stale field revision is patched on the next update. Do not refresh inactive cache buffers without a safe owner-thread device point. `HorizonRuntimeStats::windOverlayPatchWrites/Bytes`, `windOverlayPending`, `exactWindFieldActive` expose actual vs pending work.
- The exact mode samples PHYSIS wind at each **statistical cluster centre** using the Stage 32 signed-centimetre Q16 bilinear field. It is distinct from near-tree per-instance samples and does not affect terrain, near seams, collision, gameplay physics or deterministic ECS replay. Changes to a field MUST publish a new immutable shared pointer, never mutate the previously published field data.
- `WorldScene::setVegetationHorizonSpatialWind(bool)` still controls procedural Stage33 variation when there is no exact active field. `setVegetationHorizonExactWindField(false)` disables the new GPU patches and restores procedural RGB through the same bounded update mechanism.

**Status:** functional C++ source committed, but CMake, GCC/Clang, CTest, GLSL/Metal shader pipelines, device backend updates, GPU cache transitions, PHYSIS integration and performance benchmarks are deliberately NOT RUN, per user's feature-first priority. Keep PR #24 Draft. The later QA agent must also migrate Stage29 impostor model tests and validate byte-level wind conversion, no-wind, null field, same-colour no-op, >2 MiB fallback, deferred RHI update, old/new region crossfade, exact-vs-procedural mode switches and negative-world coordinates. Append a new stage handoff with actual results.

## Stage 35 — sparse Horizon PHYSIS wind cluster GPU updates

Use the existing `engine/render/TerraWeaveHorizonWindPatch.h` forest-only shadow plus `planHorizonForestWindUpload(oldVertices,newVertices,maxRanges=8,fullFallbackPercent=70)` to minimize RHI traffic when a new PHYSIS `ForestWindField` snapshot affects only a few distant clusters. Do not change the shared Horizon atlas, terrain prefix, TWH8 archive, per-cluster topology or PHYSIS/genre dependency boundary.

- The planner treats **8 vertices = one cluster** (two crossed alpha-mask cards); compare only quantized vertex RGB wind metadata, preserving A root weight and all non-colour vertex attributes. Merge adjacent dirty clusters into contiguous byte ranges. At most **8 disjoint ranges** per region; if the number exceeds 8 or at least **70%** of clusters changed, replace the ranges with one full-forest-suffix write. Never upload the entire combined terrain+forest VB on a wind-only revision.
- `applyHorizonForestWindOverlay` computes a full candidate in CPU RAM first, verifies GPU model/primitive source offsets, buffer ownership and `canUpdateSharedBuffers()`, plans ranges, checks the **remaining** budget and validates every range before the first device call. Issue `gfx::Device::updateBuffer` only for selected dirty ranges using offsets relative to `overlay.firstVertex`. Commit the CPU shadow and applied revision only when the entire planned sequence was issued. A device-loss mid-sequence cannot be detected because RHI updateBuffer returns void; standard device-loss handling remains necessary.
- `TerraWeaveHorizonScene::refreshForestWindGpu` uses one **2 MiB total per update()** for active + crossfade GPU models. A small sparse patch can proceed even if the region's complete forest shadow would exceed remaining budget. When a plan is too large or buffer updating is unsafe, the old GPU proxy and safe macro wind shader continue; do not enable exact wind graph until that region's `appliedRevision` is current.
- An unchanged quantized field must advance the presentation-only wind revision with **no GPU call**. The existing `windOverlayPatchWrites` counts regions with writes, while `windOverlayPatchRanges` counts actual buffer update calls; `windOverlayPatchBytes`, `windOverlayChangedClusters`, `windOverlayFullRangeFallbacks`, and `windOverlayNoopRevisions` report traffic and fallbacks.
- `HorizonGpuRegion::forestWind` still moves with the GPU model through active, outgoing, and LRU caching. Never let a shadow detached from its model be reused after regeneration or a region change. Wind changes remain independent of terrain source revisions and the near-to-far height-welding logic.
- Testing is explicitly deferred under the owner's instruction. Later testing agent should verify 1/adjacent/8/9 dirty runs, 70% threshold, no-change update, combined active/outgoing budget, negative coordinates, GPU cache restore, shader fallback, Metal/GL/Vulkan snapshots and memory/performance. Existing Stage29 impostor model assertions are still stale.

After the Stage35 source stage, append the exact code/docs commits, tested vs untested status, limitations and next development step to `docs/terrain/AGENT_HANDOFF.md`. Do not mark CTest or GPU measurements as passed unless actually executed.

## Stage 36 — host-tuneable Horizon wind RHI budget

Use `<engine/world/TerraWeaveWindUploadPolicy.h>` and the value
`terraweave::HorizonWindUploadPolicy`, configured via
`WorldScene::setVegetationHorizonWindUploadPolicy(policy)` or direct
`TerraWeaveHorizonScene::setWindUploadPolicy(policy)`.
Its three bounded fields are `maxBytesPerUpdate` (0..2 MiB, shared across
active+outgoing regions), `maxSparseRanges` (1..8), and
`fullFallbackPercent` (1..100). Defaults **2 MiB / 8 / 70%**
exactly preserve Stage35 behavior. Always validate before publication;
the setters already do so. Zero budget defers nonempty GPU transfers,
without changing published PHYSIS data, the atlas or simulation tick.
Policy writes must happen on the render owner thread, not concurrently
with `update` / `submit`.

The Stage35 `applyHorizonForestWindOverlay` overload has a trailing
defaulted policy parameter; its planner must use **both** the policy
thresholds and the remaining combined frame budget before any GPU
write. Do not permit one outgoing transition to exceed what the active
region has left. A small budget may keep the exact field revision
pending indefinitely until the host raises the limit. Keep the macro
graph as a safe visual fallback; do not treat a deferred patch as done.
CPU shadow capture remains independently capped at **2 MiB per GPU model**
and is not configurable by this policy. No genre, PHYSIS, new RHI
resource, TWH8 format change, or terrain-seam changes.

**Status:** code/docs committed, compile/CTest/Metal/Vulkan/GL **NOT RUN**
under the feature-first workflow. Leave PR #24 Draft; append exact SHAs
to `docs/terrain/AGENT_HANDOFF.md` and provide QA cases for budget=0,
budget near one cluster, invalid settings, 4/8 sparse runs, dense
fallback and active/outgoing aggregate accounting.

## Stage 37 — CPU wind shadow residency for inactive Horizon GPU regions

Use `engine/world/TerraWeaveWindShadowCachePolicy.h`:
`HorizonWindShadowCachePolicy{maxCachedShadowBytes=16MiB}` with validated
range [0,16MiB]. Set via
`WorldScene::setVegetationHorizonWindShadowCachePolicy(policy)` or direct
`TerraWeaveHorizonScene::setWindShadowCachePolicy(policy)`; query the
matching getter. The policy affects **only inactive GPU LRU cache entries**.
Active and outgoing fade overlays continue to be owned with their GPU
models. It is independent of Stage36 `HorizonWindUploadPolicy`
(the latter limits *GPU upload bandwidth per update*, not CPU cache).

A per-region `HorizonForestWindOverlay` is the authoritative CPU reference
to **already uploaded** PHYSIS/procedural RGB attributes. Do not clear its
vertex or centre vectors while retaining the GPU model: partial RHI
updates would compare against incorrect colours, and no generic device
readback exists. `HorizonGpuRegionCache::trimWindShadowBytes` therefore
releases the **whole oldest shadow-bearing cached GPU model** with its
CPU overlay until the capacity sum fits, never touching the live active
or outgoing model. `retain` takes a backward-compatible optional final
CPU wind cache budget argument; `TerraWeaveHorizonScene::update` also
trims the LRU after policy changes. Actual RHI release runs only on the
device owner thread; setter merely stores a validated policy.

On revisit of an evicted region, the existing worker/bake/archive +
render-owner upload naturally restores the full model and synchronised
CPU wind overlay. Do not claim an instant GPU cache hit or a GPU-only
colour restoration in this case. Unaffected cached regions still use
the normal fast `take` path. `HorizonRuntimeStats` adds
`gpuCachedWindShadowBytes` (inactive shadow vector capacities) and
`gpuWindShadowBudgetEvictions` (specific whole-region evictions); the
general GPU cache evictions counter includes them. Do not count full
CPU HorizonBake caches, active region or outgoing models as part of the
inactive wind-shadow capacity.

**Source code committed, native/Metal/GL/Vulkan tests NOT RUN** by
owner request. Future tester checks budgets 0/small/16MiB, oldest LRU
selection, no-forest entries, active/crossfade preservation, camera
return path, source-generation changes and the Stage29 model fixture.
Keep PR #24 Draft until full validation; every stage needs its own
accurate handoff with implementation SHA and next step.

## Stage 38 — reversible dormant wind shadow compression

`HorizonWindShadowCachePolicy::compressCachedShadows` (default **false**)
opt-in enables lossless byte packing of inactive Horizon GPU cache shadows.
Use native `WorldScene::setVegetationHorizonWindShadowCachePolicy(policy)`.
It preserves Stage37 `maxCachedShadowBytes` and Stage36 GPU bandwidth
policy independently. Never compress or discard an active/crossfade
`HorizonForestWindOverlay`.

The codec in `engine/render/TerraWeaveHorizonWindCompression.h`
encodes zero runs and literal runs directly from **all 60 bytes** of
`render::ModelVertex`, without converting float bits, GPU colours or
PHYSIS data. `compressHorizonForestWindOverlay` packs only if
capacity truly shrinks; sets `packedVertexCount`; clears raw vertices
while the model is **dormant**. `restoreHorizonForestWindOverlay`
losslessly reconstructs raw vertices before the GPU LRU returns the
region to active. Do not enable Stage35 GPU vertex colour patching on
a still-compressed overlay, and do not update `appliedRevision` just
because of compression or restoration. Malformed stream on the
device-aware `take(device,cell,revision)` triggers full GPU region
retirement and normal worker re-stream, NOT a fabricated colour shadow.
Runtime policy enablement also compacts existing dormant cache entries,
with one scan per entry (no per-frame recompression of failed candidates).

Budget counts raw/packed vector **capacities** plus immutable world-cm
centres. Low-entropy data may still remain raw and be evicted as in
Stage37. No GPU readback, new atlas, RHI path, TWH8 format or
genre/PHYSIS dependency. New stats:
`gpuCachedCompressedWindShadows`,
`gpuWindShadowCompressions`, `gpuWindShadowRestores` and
`gpuWindShadowDecodeFailures`. Preserve strict alignment,
version-free memory-only compression and existing owner-thread barriers.

**QA intentionally NOT RUN.** Future independent tests: codec roundtrip
(including nonzero alpha and arbitrary float patterns), malformed byte
streams, first/last-token boundaries, compression benefit/no-benefit,
toggle after old regions are cached, GPU LRU return without reupload,
multiple PHYSIS wind revisions, Stage35 sparse wind patches, Stage37
zero/low/16MiB limits and device loss. Keep PR #24 Draft and record
all exact implementation commits in the Stage38 handoff.

## Stage 39 — Horizon runtime presentation quality policy

Use `engine/world/TerraWeaveHorizonPresentationQuality.h` to
compose existing runtime features rather than inventing yet another
GPU wind update/cache subsystem. `HorizonPresentationQualityPreset`
has `BatterySaver`, `Mobile`, `Balanced`, `Desktop` presets,
and `horizonPresentationPolicyForQuality(preset)` produces the
POD `HorizonPresentationPolicy` with exact/procedural spatial wind
switches, Stage36 `HorizonWindUploadPolicy`, Stage37/38
`HorizonWindShadowCachePolicy`. Validate the complete policy before
publishing with `validateHorizonPresentationPolicy`.

Native games use
`WorldScene::setVegetationHorizonPresentationQualityPreset(...)`
or `setVegetationHorizonPresentationPolicy(...)`, plus
`vegetationHorizonPresentationPolicy()` for actual values.
Standalone renderer uses
`TerraWeaveHorizonScene::setPresentationQualityPreset` /
`setPresentationPolicy` / `presentationPolicy`.
Individual existing setters remain composable, and getter reports the
effective values after overrides. All calls on the owner thread.

The optional manifest field
`terraweaveHorizon.presentationQuality` chooses
`battery-saver|mobile|balanced|desktop`; this is entirely **separate**
from the preexisting `terraweaveHorizon.quality` geometry preset.
Do not change TWH8 archive serialization, source revisions, terrain
geometry, near-owned seams, wind quantization, PHYSIS ownership or
genre/ECS module selection when applying a runtime preset. When the
manifest has NO new field, preserve legacy Stage38 defaults. Invalid
names must fail with `JsonError`. Copy effective constructor-applied
settings back into `WorldScene` getters.

Policy values: BatterySaver disables exact/procedural spatial wind and
uses 0 GPU transfer bytes, 0 dormant CPU shadow budget; Mobile uses
procedural spatial wind, 128KiB GPU/update, 2 sparse runs, 90% full
fallback, 1MiB CPU shadow + lossless compression; Balanced uses
exact PHYSIS and procedural fallback, 512KiB, 4 runs, 75%, 4MiB +
compression; Desktop uses exact + procedural, 2MiB, 8 runs, 70%, 16MiB
+ compression. All are unbenchmarked starting points. A low limit
may indefinitely defer a dense weather VB patch, with the existing
macro shader safe fallback; do not claim visual parity or a guaranteed
battery/FPS improvement.

`HorizonRuntimeStats` exposes the *effective* GPU/CPU budgets, sparse
limits, compression switch and procedural graph status for editors,
along with earlier actual patch and eviction counters. All are
bookkeeping until tested on a real device.

**QA NOT RUN:** compile, CMake/CTest, GLSL/Metal/Vulkan/GL, performance
and visual screenshots are delegated to the independent testing agent,
as user requested. Tests should cover all preset values, opt-in
manifest and invalid values, custom override and combined getter,
per-frame bandwidth starvation/retry, early no-field behavior,
cache residency/Stage38 packed shadow restoration, crossfade and
shader selection. Record separate implementation commits and next
action in `docs/terrain/AGENT_HANDOFF.md` before ending the stage.

## Stage 40 — optional adaptive Horizon presentation quality

For adaptive quality use
`engine/world/TerraWeaveHorizonAdaptiveQuality.h`.
`HorizonAdaptiveQualityConfig` is **disabled by default**, with
bounded `minimum/maximum/initial` Stage39 quality profiles, target
frame time (microseconds), independent upgrade/downgrade percentages,
consecutive-frame streaks and cooldown. A native project calls
`WorldScene::setVegetationHorizonAdaptiveQualityConfig`,
`submitVegetationHorizonFrameTiming`, and queries
`vegetationHorizonAdaptiveQualityState`; direct HorizonScene has
`setAdaptiveQualityConfig`/`submitAdaptiveFrameTiming` and getters.

Never invent or assume a GPU timing measurement: the host must submit
actual frame CPU/GPU duration in microseconds with strictly increasing
`frameId`, zero for an unavailable metric. The gfx device
`gpuFrameMs()` exists but may return zero/lagging measurements;
do not use asynchronous stale timestamps as same-frame values.
At least one valid time is needed. Ignore absent/invalid/out-of-order
samples; gaps reset sustained streaks. Use the worst available real
timing per frame; the policy is global frame QoS, not a direct
per-terrain cost estimator.

The pure `advanceHorizonAdaptiveQuality` changes only **one**
quality level per decision. By default downgrade after 30 consecutive
frames >115% of 16.667ms, upgrade after 240 frames <80%, with
240-frame cooldown and Mobile..Desktop bounds. All thresholds and
bounds are validated; exact boundary/straddle behavior must be
tested. A manual runtime Stage39 preset/full-policy/individual
presentation setter **disables** the adaptive controller, while
external PHYSIS wind, season and simulation time inputs do not.
Enabling resets controller history and applies the initial preset;
disabling preserves the current effective profile.

An optional `terraweaveHorizon.adaptiveQuality` manifest object
supports `enabled`, `minimum`, `maximum`, `initial`,
`targetFrameUs`, `downgradePercent`, `upgradePercent`,
`downgradeFrames`, `upgradeFrames`, `cooldownFrames`.
Quality strings: `battery-saver|mobile|balanced|desktop`; static
`presentationQuality` supplies the default initial. Manifest
opt-in alone does NOT automatically supply timing samples; game
hosts must wire their measured frame telemetry. Keep geometry
`quality`, TWH8 archive, GPU resources, near authored seam, and
PHYSIS/ECS authority unchanged.

Expose `HorizonRuntimeStats::adaptiveQuality*` current enabled
flag, level, sample count, changes and last measured duration. These
counters are not FPS benchmarks. The user requested features before
test runs, therefore native CMake/CTest/GPU/shader verification is
**NOT RUN**, and PR #24 must remain Draft. The independent tester
should cover consecutive samples, invalid/missing measurements,
monotonic sequence, hysteresis/cooldown, manual override and
manifest quality binding, with platform-specific actual GPU timing
providers and crossfade safety. Record full code commit SHAs
and next step in `docs/terrain/AGENT_HANDOFF.md`.

## Stage 41 — native RTS/FPS host frame timing bridge

Stage40 adaptive Horizon QoS no longer needs hand-written native FPS/RTS
timing calls. Use `engine/world/TerraWeaveHorizonFrameTimingBridge.h`:
`HorizonFrameTimingBridge::begin(device,worldScene)` after the host begins
its graphics frame; `finish(worldScene,realCpuFrameStart)` after submitting
the render work (and `endFrame` when owned by the app). The bridge is
enabled ONLY when `worldScene->vegetationHorizonAdaptiveQualityConfig().enabled`;
no Horizon or disabled adaptation causes no GPU timers or feedback.

Existing integrations: `apps/client/GameClient.h` and `apps/client/GameClient.cpp` uses the bridge
around streamed-world RTS render within the platform-owned frame; native
`apps/actor/client.cpp` begins/ends a graphics frame itself and brackets its
FPS client callback. It uses `std::chrono::steady_clock` *measured CPU
work*, not `dt`, and `gfx::Device::timeGpuFrame(tag)` +
`takeGpuTimings()` only when available. GPU results are asynchronous
and tagged to the ORIGINAL frame. The bridge buffers at most eight
frames of GPU latency, emits ordered matching measurements or CPU-only
fallback (0 GPU microseconds), never waits/stalls and never fabricates
completed GPU results. Do not submit a second timing sample manually
when using the bridge.

**Important:** `takeGpuTimings()` destructively returns **all** ready
device queries, including tags for other systems. The RTS/FPS client
paths have no other current GPU tag consumer, but future benchmarking
must route queries via one shared device owner instead of competing
pollers. Metal tags cover the full command buffer and GL timers start
when the query is issued, so neither is a measured isolated Horizon
cost. Other native hosts may use the bridge but must respect each
backend's `beginFrame/endFrame` ownership. The bridge does NOT add a
new backend API or change PHYSIS/ECS/gameplay/geometry/atlas/TWH8.

`lastFrameId`, `pendingFrames`, `deliveredGpuFrames` and
`deliveredCpuOnlyFrames` provide internal diagnostics. While
`adaptiveQuality.enabled` is false (the default), no new sample is
recorded and no GPU timer is requested. Use the Stage40 optional
manifest to enable; it now drives real native RTS/FPS callback samples
automatically.

**QA deliberately NOT RUN:** CMake/Clang/GCC/CTest/real Metal/GL/Vulkan
frame loop, GPU tag ordering, FPS/RTS smoke, map teardown, concurrent
tag consumers, performance/battery benefit. The independent tester
must verify all these and the Stage29 atlas migration before merging
PR #24. Update `docs/terrain/AGENT_HANDOFF.md` with exact code SHAs.

## Stage 42 — shared gfx Device GPU timing router

Do NOT call `gfx::Device::takeGpuTimings()` directly from a new
native subsystem if the Device is shared with TerraWeave,
Prisma, SpectraFX/VFX, renderer benchmarks or the editor.
This is a destructive device-wide drain. Use
`gfx::Device::gpuTimingRouter()`, defined in the general
`engine/gfx/GpuTimingRouter.h`, not a new TerraWeave-specific
timer manager. Subscribe, request a GPU timing with a native
caller-defined tag, poll once or more on the Device owner thread,
then `take(subscriber)` only your own mailbox. Unsubscribe
during consumer teardown; `cancel(subscriber,tag)` drops a
stale metadata request without stealing other owners' results.
All GPU timings are asynchronous and may be unsupported/rejected.

The Stage41 `HorizonFrameTimingBridge` has been migrated to this
API and maintains its measured CPU fallback and eight-frame limit.
RTS GameClient and native FPS App detach their subscriber at
shutdown; editor batching benchmark, RenderBench, GeometryBench and
instancing preview also use per-device routing. See
`docs/render/GPU_TIMING_ROUTER.md` for native API and bounded
queues (32 subscribers, 64 in-flight, 64 completed per mailbox).
These numbers bound router CPU memory, NOT measured frame time.
GL may allow only one active GPU timing query, and Metal command
buffer timestamps include unrelated GPU passes; this router does
not provide isolated system timing or concurrent timers for
unsupported backends.

No genre, PHYSIS, ECS or TWH8 changes. Existing Stage40 QoS
remains opt-in and uses the original CPU/GPU frame tags. Source
writes and handoff are recorded; native compile/CTest/GPU
benchmark/visual tests **NOT RUN** at user request. Keep PR #24
Draft until independent QA.


### Stage 43 QA — shared GPU timing router (2026-11-19)

The per-Device `gfx::GpuTimingRouter` shared with native RTS/FPS, editor SceneWindow
and benchmarks now has `tests/gpu_timing_router_test.cpp`, target
`aiverse_gpu_timing_router_test`, CTest `gpu_timing_router`.
The fake Device regression covers tag isolation, out-of-order delivery, late
cancel/unsubscribe completions, busy/unsupported backend rejection,
32/64/64 capacity and mailbox drop accounting. TerraWeave isolated GCC/Clang CI
includes it. This fixture does **not** replace real Metal/GL/Vulkan
frame-time or device-recreation tests. The prior nine TerraWeave CPU cases
passed in Mac Studio QA; this **new** test was not compiled or executed by
the authoring agent. See `docs/terrain/AGENT_HANDOFF.md` Stage43.


### NEREID ↔ TerraWeave soil ecology (Stages 45–46, 2026-11-19)

NEREID water from \`main\` is the only water owner. New native water
erosion code is in \`NereidErosion.h\` and optional persistence/system
in \`NereidShorelineSystems.h\`. TerraWeave owns sparse earth edits
(\`TerraWeaveEarthworks.h\`), explicit ECS read-barrier adapter
(\`TerraWeaveNereidSoilBridge.h\`), root/cliff/fall response and grass
aggregation (\`TerraWeaveVegetationSoil.h\`), shared exposed-root
Renderer3D models only if needed (\`TerraWeaveRootModel.h\`).
Native \`WorldScene::setVegetationRootStates\` publishes root snapshots
for near forest. Trees and shrubs carry seed-derived age/light/growth
properties; grass never allocates per blade, with one \`GrassPatchDraw\`
per patch and deterministic \`sampleGrassBlade\` on demand.
\`terraweave_excavate\` edits flat RTS corner heightfields via MapDoc
undo. **Not yet finished:** true Box3D fallen-tree rigid bodies,
streaming terrain collision/navmesh patch/rebuild, GPU grass instancing,
and voxel cave excavation. **No new native tests run** after Stage45/46.
See `docs/nereid/TERRAIN_EROSION.md` and handoff for exact status.


### Stages 47–56: Earthworks + NEREID + canonical ECS native integration (2026-11-19)

- NEREID is authoritative for all water. `TerraWeaveEarthworks.h` has sparse transactional dig/fill, `NereidErosion.h` soil-specific fixed-point erosion/deposition. `TerraWeaveNereidErosionBridge.h` supports a standalone bounded bank sampler OR, when native ECS bank systems run, `TerraWeaveEcsBankBridge.h` commits NEREID's already computed `WaterBankErosionOutputComponent` without calculating water twice.
- `TerraWeaveRootEvents.h` and `TerraWeaveVegetationSoil.h` give root exposure, stable once-only fall events and deterministic age/light/health. `TerraWeaveGrassCover.h` stores grass patches, never one ECS entity per blade. `TerraWeaveGrassRender.h` builds bounded combined foliage models through existing Renderer3D; exposed roots are lazy via the root model adapter.
- `TerraWeaveTerrainPatch.h`, `TerraWeaveTerrainPatchRender.h`, `TerraWeaveBox3DTerrain.h` share one authored terrain triangle topology across RHI/SpatialWorld/optional Box3D. `TerraWeaveNavMeshBridge.h` updates existing `nav::Mesh`, and `TerraWeaveFallenNavigation.h` provides immutable fallen-body obstacle snapshots. A game must retire its old static ground collision/draw when replacing it.
- `TerraWeavePersistence.h` writes a stable, validated versioned binary save with generator recipe ID; `TerraWeaveReplication.h` provides revision/tick-guarded change messages, **not** a socket protocol. `TerraWeaveEcsAuthority.h` is the canonical authoritative `Simulation::World` persistent resource (schema 2); `TerraWeaveNativeWorldBinding.h` reconstructs scene terrain/root/grass caches after rollback. `TerraWeaveNativeDriver.h` is the single opt-in per-frame publication barrier.
- Complete usage is in `examples/world/terraweave_native/{Integration.h,README.md}`. Last handoffs: `docs/terrain/stage-53-persistence-ecs-handoff.md`, `stage-54-replication-handoff.md`, `stage-55-ecs-authority-binding-handoff.md`, `stage-56-native-example-handoff.md`.
- **QA still pending for this new functional phase**: no native compiler/CTest or GPU/Box3D/editor integration pass was performed for Stages 44–56. Earlier 9/9 TerraWeave and 1/1 GPU timing router are from previous revisions. Keep PR #24 Draft. No voxel caves/undercuts yet; this is heightfield excavation. Preserve the one-authoritative-water-writer rule.


### Stage57–59 (2026-11-19): real NEREID coastline → erosion → transported sediment

- `engine/world/TerraWeaveShorelineRaster.h` has `discoverNereidShoreline(World&,EarthworksLayer&,ShorelineRasterSettings,soilAt,rootBindingAt)`, relying on authoritative `WaterQueryIndex` for full NEREID polygon/river/ocean footprints. Only up to 16,384 grid cells per discovery window. `includeWetBedCells=true` (opt-in) adds submerged bed carriers for broad rivers/estuaries; without this, only banks erode/transport. `refreshAutoShorelineBanks` registers/upserts stable ECS bank cells (and does not overwrite manual banks), preserving sediment on dry/dormant banks. Register `terraweave.auto_bank` before simulation setup.
- `engine/world/nereid/NereidSedimentTransport.h`: pure sorted integer mass-conserving advection using NEREID Fixed current, contiguous grid neighbours, time step and persistent **micro-cm** carry. Only same water body or NEREID-authored directed confluence/cascade links; no guessing body connectivity, no removal of suspended mass at unmodelled boundary.
- `engine/world/TerraWeaveSedimentEcs.h`: `registerNereidSedimentEcsPersistence` and `addNereidSedimentTransportSystem` between NEREID bank erosion and TerraWeave soil commit. Source `WaterBankSedimentTransportComponent` is one ECS component PER BANK CELL, not per grass blade. The NEREID bank sediment system does not call erosion a second time, and only transports sediment mass (not ground height).
- Example registration and area scans: `examples/world/terraweave_native/{Integration.h,README.md}`. Read each Stage57–59 handoff under `docs/terrain/` for commits, limits and next work.
- Direct writable ECS access must use `World::pool<T>()` to detach pool COW ownership before `Pool::tryGet()/dataAt()`. Native NEREID water sampling/erosion and TerraWeave bank/transport writers were adjusted accordingly.
- **Status:** features committed, no native CMake/CTest/Metal/Box3D simulation or river screenshot for Stage57–59 yet. Prior green TerraWeave test reports are older revisions. Keep Draft PR #24, then run focused erosion/mass-conservation and native integration QA before main.


### Stage60–61 (2026-11-19): water-undercut cliffs and root-sensitive slope failure

- `engine/world/TerraWeaveSlopeFailure.h`: deterministic integer slope failure from NEREID bank erosion, PHYSIS/game wetness and root reinforcement. `SlopeSoil` (soil, saturation permille, roots permille), `SlopeFailureSettings` and `planSlopeFailures(ground,affectedVertices,sampler,settings)` produce a bounded mass-conserving downhill transfer plan. Sand/silt collapse sooner; rooted soil and rock resist; equal-area volume is retained within the heightfield, no separate sediment/water solver.
- `engine/world/TerraWeaveEcsBankBridge.h` opt-in slope flag merges already computed NEREID bank erosion with downhill slides into **one** canonical Earthworks edit/revision, then updates root support/fallen-tree events and aggregate grass cover using the final ground. Affected ECS bank soil ground heights get correction records.
- `engine/world/TerraWeaveEcsAuthority.h`: `addTerraWeaveAuthoritativeBankSystem(...,enableSlopeFailures,settings)` updates ECS bank ground heights only after canonical soil resource commit, with COW page preflight. `excavateAuthoritativeEcs(world,cfg,brush,tick,true,settings)` provides the same mechanism for manual digging, without requiring water. The opt-in native sample uses wet slope failures by default.
- `docs/terrain/stage-60-wet-slope-failure-handoff.md`, `stage-61-nereid-slopes-ecs-handoff.md`, `examples/world/terraweave_native/README.md` contain full design, API and ownership. Nature remains genre-neutral. Do not claim physically simulated granular soil, voxel undercuts, actual fallen-debris collision or water-flow feedback from soil slides.
- **Verification**: source committed, compilation/CTest/ECS replay/real Box3D + Metal not run for these new stages; older 9/9 CPU and 1/1 router are from earlier branch head. Keep PR #24 Draft and run native validation after feature completion.


### Stage62 — landslide debris and current obstruction / return feedback (2026-11-19)

- Source: `engine/world/TerraWeaveSlopeDebrisPhysics.h` creates finite-lifetime, bounded dynamic Box3D rigid fragments from authoritative `SlopeFailurePlan` (stage60/61) at the host physics owner barrier. These are visual/collision proxies and cannot add/subtract already moved Earthworks soil. `FallenPlantPhysics` handles uprooted trees/shrubs with stable identity.
- NEREID water alone decides current. NEW `engine/world/nereid/NereidFlowObstacles.h` (and `NereidWaterSystems.h`/`NereidQueryIndex.h` integrations) applies optional persistent Fixed current attenuation/deflection around physically present fallen plants and debris after river/current-field/vortex/confluence/cascade sampling. `NativeWaterPipelineConfig::enableFlowObstructions` opts in; native WaterBody remains unchanged.
- `engine/world/TerraWeaveFlowObstructionEcs.h` is Box3D-independent `AutoFlowObstructionComponent` persistence/publication, touching ONLY generated obstruction ECS entities (never authored ones). `engine/world/TerraWeaveNereidObstacleBridge.h` (opt-in Box3D) captures authoritative server physics poses and immutable NEREID source WaterSample/WaterBody IDs at the completed physics step, then publishes current obstruction records to native ECS before the next NEREID sample.
- `WorldScene::setNereidFlowObstructions` consumes a native mapping from ECS WaterBody Entity to stable `NereidSceneSurface.id` and applies the same fixed-point deflection to water whitewater and ripple movement. WorldScene is presentation only and never simulates ECS/Box3D. Source keys make current deflection ordering independent from ECS recycling.
- Native example `examples/world/terraweave_native/Integration.h` requires no Box3D, while `PhysicsIntegration.h` offers Box3D post-tick effects and water-obstacle publication. Read `docs/terrain/stage-62-debris-water-feedback-handoff.md` for actual commits, limits, API, timing, and remaining tasks.
- These are **source commits only**: new native compilation/CTest, ECS waterfall/replay, Box3D and Metal runtime have **NOT** been run for Stage62. Keep PR #24 Draft. Remaining: nonlocal water pressure/river rerouting, network replication of physics-induced obstacle inputs, 3D caves, and full GPU/game QA.


### Stage63 — NEREID flood volume, overtopping and TerraWeave terrain feedback (2026-11-19)

- `engine/world/nereid/NereidFloodRouting.h` is an opt-in **NEREID-owned** bounded equal-area flood reservoir (`WaterFloodResource`, ECS schema `nereid.flood` v1; max 16,384 cells). `stepNereidFlood` transfers finite source water volume by hydraulic head to adjacent grid cells with obstruction edge permeability and strictly checks sum of column volume before/after. `WaterFloodResource::wetnessRevision` tracks newly wet/dry cells for downstream shoreline regeneration. `applyNereidFloodSample` exposes water beyond original NEREID polygons/splines in both reference and indexed water samplers; original higher water surface still wins.
- `engine/world/TerraWeaveNereidFloodBridge.h` seeds a finite grid ONCE from NEREID WaterBody footprints and canonical Earthworks heights. `synchronizeNereidFloodGround` and its optional native ECS system update grid-bottom elevation after digging/erosion/landslide without adding/removing stored water volume. Register the NEREID flood system BEFORE water probes and the TerraWeave ground synchronizer AFTER the last soil commit.
- `engine/world/TerraWeaveFloodShorelineSystem.h` offers persistent auto-raster revision and optional structural ECS bank refresh when water wetness or soil revision changes, not each graphics frame. Native WorldScene owner receives up to 2048 visible grid cells through `NereidFloodVisualScene.h`; a bounded single-model transparent fallback draws extra floodwater beyond/above authored water. This is not yet full NEREID foam/refraction material.
- Example: `examples/world/terraweave_native/{Integration.h,README.md}` (opt-in native flood enabled, explicit seedFloodReservoir, optional autoFloodShoreline scan bounds). Read `docs/terrain/stage-63a-nereid-flood-volume-handoff.md` and `stage-63b-flood-visual-native-handoff.md`.
- Volume conservation applies ONLY to the explicitly seeded *closed local flood grid*, not legacy static WaterBodyComponent/ocean total volume. No rainfall, open-boundary exchange, infinite-river discharge, pressure solve, full shallow-water dynamics or global river geometry rerouting. Core water authority remains NEREID; TerraWeave owns terrain/biomes/vegetation and soil deformation.
- **Tests NOT RUN** for Stage63: new source commits are not proof of compilation/ECS mass-conservation or Metal rendering. PR #24 remains Draft. Older CPU 9/9 and GPU router 1/1 results are not applicable to new headers.


### Stage63c finite water inlet/outlet accounting (2026-11-19)

- `NereidFloodRouting.h` now has `WaterFloodPort` (Inflow/Outflow) and persisted `WaterFloodResource.externalVolumeCm`. NEREID routes the **same finite water** between this outside reserve and its explicit equal-area grid cells; exact global-local ledger conservation across cells + reserve is validated every tick. This is required for an upstream head rise on an initially flat river with incoming water; no infinite, unaccounted pump exists. At most 64 ports, configured before first routing tick with a valid WaterBody Entity and a grid-local coordinate. `WaterFloodTick` exposes `suppliedCm/drainedCm` and new wet/dry results; a depleted reserve halts inflow.
- `TerraWeaveNereidFloodBridge.h::configureNereidFloodBoundaryPorts` and `examples/world/terraweave_native/Integration.h` (`configureFloodRiverPorts`) expose native setup, independent of Box3D. See `docs/terrain/stage-63c-finite-river-ports-handoff.md` and the updated native example README. For changed water geometry or new area, use an explicit account-preserving reservoir migration in the future; never reseed an active simulation.
- **Not a global water-volume proof** including legacy static WaterBodyComponent; no rainfall, ocean tide/river pressure solve, volumetric flood hydrodynamics or automatic riverbed mesh rerouting. Source is committed but native CMake/CTest/Metal/full ECS replay QA NOT RUN. Keep Draft PR #24.


### Stage64 — post-flood grass recovery and topsoil shielding (2026-11-19)

- Pure `engine/world/TerraWeaveShoreRecovery.h` models one aggregated `GrassPatch` recovery record (wet/dry dwell, 0..1000 seed bank, 0..1000 soil crust/litter protection) per saved grass patch. `advanceShoreRecovery` performs deterministic fixed-period growth/drowning damage, with `PlantEnvironment` age/light/water/nutrients, no per-blade ECS allocation, no new vegetation generator or implicit tree resurrection. `ShoreRecoveryCoverIndex` supplies bounded spatial 64m-bucket surface shield lookups for existing water bank points.
- `engine/world/TerraWeaveShoreRecoveryEcs.h` registers `terraweave.shore_recovery` resource schema v1 and `addTerraWeaveShoreEcologySystem` at the LAST native ECS stage. It builds an immutable NEREID WaterQueryIndex only on due ecology periods (default 600 ticks), samples five spots per grass patch including true flood overlays, updates canonical ECS `TerraWeaveAuthorityResource` and saved recovery state, and updates only **auto-tagged** shoreline bank cover ECS components. This uses a staged World copy to avoid mismatched resource/plant states on failure.
- NEREID alone owns water/shore erosion. Optional new `ShoreErosionForcing.surfaceShieldPermille` (0..1000) plus persisted `WaterBankSurfaceCoverComponent` reduce bank surface shearing after regrowth. This is NOT `ShoreErosionCell.rootBindingPermille`: grass does not get tree/shrub anchor roots; this cover is topsoil/litter/crust protection. Existing manually authored bank shielding is never overwritten by auto ecology.
- Native example `examples/world/terraweave_native/Integration.h` enables the recovery ECS stage by default only in the opt-in native composition. Read `docs/terrain/stage-64-shore-ecology-recovery-handoff.md` for exact commits, limits and next steps.
- **QA not run**: no new native CMake, Clang, CTest, ECS replay, NEREID water-erosion, Metal/GPU or perf results for this stage. Earlier green TerraWeave tests predate Stage64. Future Stage65 should add efficient tree/shrub age/light competition and regeneration without respawning fallen/harvested trees; then final end-to-end tests before merging PR #24.


### Stage65 (2026-11-19) — per-species rooted forest ecology, shade competition, recruitment and natural death

- `engine/world/TerraWeaveForestEcology.h` reuses existing `AnchoredPlant` and `PlantEnvironment` rather than introducing a second plant representation. Each opted-in tree/shrub species has maturity/lifespan, shade/drought/flood sensitivity, canopy radius and seed radius. `ForestEcologyResource` saves a stable cursor and per-key last evaluation, shade/flood/drought stress, recruitment identity and death status. Update expensive plant decisions in bounded batches (default 256 every 32 ECS ticks, maximum configured active subset 65,536). `ForestEcologyCanopyIndex` uses 32m spatial bins and an approximate relative-height/overlap sun factor; it is NOT a true shadow/GI/irradiance solver. Age/light/water/nutrients influence existing Arbor presentation, while stable hashed seed positions use saved Earthworks height. No mass cosmetic tree entities.
- `engine/world/TerraWeaveForestEcologyEcs.h`: register `terraweave.forest_ecology` persistent resource v1 and the opt-in ECS update after the Stage64 grass ecology and NEREID flood/soil erosion stages. It uses the existing indexed water query for root-zone flood status and optional PHYSIS climate callback, saves canonical ECS rooted-plant mutations and ecology history together, and emits immutable birth/death outcomes for post-ECS gameplay. NO Box3D or RHI work from the fixed ECS system.
- `TerraWeaveForestScene.h`: `setDeadTrees` independent of fallen/harvested filters; `setRecruitedPlants` renders sparse native saplings using the existing Arbor shared mesh/impostor and Flora LOD instead of per-tree GPU asset generation. `TerraWeaveNativeWorldBinding.h` reconstructs these on rollback/load. Tree-only age/light changes do not rebuild unrelated GPU grass, terrain meshes, colliders or navmesh.
- `examples/world/terraweave_native/{Integration.h,README.md}` demonstrates opt-in species policies and authoritative ECS planting; see `docs/terrain/stage-65-rooted-forest-ecology-handoff.md` for exact commits and limitations. Hidden *harvested* trees must also be removed/flagged in authoritative game state; natural death does NOT itself remove physics colliders, produce fallen logs or decompose resources. Explicit gameplay owns those actions.
- This stage is **source-implemented but not compiled or native-tested**. Expensive decisions are batched, but rebuilding the canopy index and staging ECS root snapshots remains O(N) per due ecology period; no proven million-entity runtime or true photometric light. Do not merge Draft PR #24 before native CMake/CTest, deterministic ECS replay, NEREID water stress and Arbor near/far/Metal validation.

## Native decorative rocks (2026-11-20)

Use `engine/world/TerraWeaveRocks.h` / `engine/render/TerraWeaveRockModel.h`
for reusable seeded stones, boulders, slabs and shards. Read `docs/terrain/rocks.md`.
Do not create a second Python geometry solver or use plant age/foliage components
for rocks. Cache a bounded prototype pool; ordinary Renderer3D owns 1280/320/80
triangle LOD and GPU resources. Integer placement accepts an immutable authored
height snapshot and a road/water exclusion callback. Nine-point support is a
conservative visual approximation, not collision or authority. Native source
uses no new renderer. `aiverse_terraweave_rocks` exports the same generated models
with existing glTF rtsLods and four shared PBR maps, refusing existing output dirs.
Test `terraweave_rocks` and inspect real captures before visual acceptance.

## Immutable exported terrain LOD

For baked terrain assets use `engine/render/TerraWeaveTerrainLod.h` and
`appendTerrainPatchLods` after smoothing shared source normals/UVs, before GPU
upload. The landscape exporter already does this. It preserves exact LOD0 and
all outer edge vertices while appending three error-budgeted alternatives.
Keep the original TerrainPatch collision; live mutable patches and Horizon
retain their existing owners. Read the immutable terrain LOD section of
`docs/terrain/TERRAWEAVE.md` for input restrictions and storage costs.

Inspect actual camera/shadow submitted triangle counters and captures.
Renderer3D crossfade is spatial: a parked camera inside a transition band keeps
both tiers, so choose outside-band views to measure one tier. Do not infer a
broken LOD or FPS gain from summed asset triangles. Check `terraweave_model` and
`tests/terrain/check_landscape_export.py`; backend and editor picking parity
still need their own verification.

### Stage 20I1 — PHYSIS authoritative snow columns and terrain/MACRO adapters

Native opt-in: `physis::InstallOptions::enableSnowpack=true`, with `SnowpackConfig` rates in integer mm/hour (snowfall SWE at normalized intensity 1, melt SWE per positive Celsius degree, geometrical compaction depth, mobile SWE drift), density in permille relative to water, wind thresholds in m/s. Native install binds the actual Simulation tick rate; standalone World users call `initializeSnowpack(world,config)` before the first tick and use the existing PHYSIS advance path once per committed tick. A map opts in via `physis.snowpack` with explicit `topology:"plane"`:

```json
{"topology":"plane","snowfallMmPerHour":8,"meltMmPerHourPerC":2,
 "compactMmPerHour":1,"driftMmPerHour":15,"freshDensityPermille":120,
 "packedDensityPermille":600,"windStartMps":5,"windFullMps":20}
```

`Surface::snowpack` remains the single authoritative SWE value. Optional `SnowpackLayer` stores physical depth, four rational sub-quantum rate carries, accepted/rejected snowfall, actual melt SWE, completed layer tick. Separate version-1 component/resource schemas are registered only when enabled; the existing Surface codec and default manifest stay unchanged. Restore validator checks configured tick rate/parameters, layer ownership, depth/mass/carry/tick consistency. The old per-material accumulation/melt rates are replaced only in the opt-in model; material freezing point, legacy wetness/ice and atmosphere remain. Local mass ledger is exact in Q47.16: after = before + accepted snowfall - melted SWE; wind redistributes that mass between equal-area cells, using the dominant local atmospheric wind component, cold/density mobility and one cardinal outgoing edge per donor. No same-tick cascading; inactive/destroyed/boundary edges closed. Deterministic row-major capacity contention; maximum 10 m SWE/cell, 262,144 cells; transient per-grid work is allocated for the serial snow pass. Compaction changes depth without adding/removing SWE. This is a bounded degree-day and density proxy, not a thermodynamic or avalanche solver. No local wind-zone/shelter gust, slope/footstep/vehicle compaction, sublimation or NEREID water-body modification; melt is tick-stamped input available to a later water-owner adapter.

`physis::snowSurfaceAt` returns committed SWE, physical depth, density and current-tick melt, distinguishing stale dormant layers. `terraweave::sampleSnowTerrainSurface` composes actual owner-provided substrate height (signed cm) + depth (Fixed m); no write to soil/terrain, no replacement of authored height, no automatic mesh/collider update. `render::macro::applySnowpackCoating` copies an explicitly active authored compatible material and replaces its single optical layer with a snow coating when present; defaults full nominal coverage at 2 cm physical depth, patch scale 5 cm, optical thickness capped at 5 cm, zero snow restores immutable authored base. Does not enable Off or change active slab transmission; no physical snow depth is written into MACRO displacement. Host must explicitly consume the adapters; live terrain mesh/collider/renderer material publication and per-surface masks remain pending. The native adapter is planar-only (planet maps rejected); pure column/transfer policy is coordinate-neutral but unequal-area planet flux and seam/body-aware topology require the next integration. No render time, particle count or camera-dependent physics.

Verification: exact repository Fixed.h, PhysisSnowpack.h and retained standalone oracle compiled in Linux Clang C++20 with warnings-as-errors and UBSan, both native and portable Fixed multiplication PASS. One simulated hour at 20/60 Hz identical (SWE raw 524, depth raw 4367); 160,000 random column updates per variant, exact integer mass conservation. 15 source/identity checks PASS. Authored native `physis_snowpack` fixture for ECS COW/replay, save/load validation, closed streaming, parser and read-only adapters; full engine/CMake CTest, native Mac, Studio, catalog, geometry/visual acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i1-2026-12-01.md`.

### Stage 20I2 — canonical planetary snow columns

Planetary hosts explicitly install `physis::installPlanetSnowpack` (`engine/world/PhysisPlanetSnowIntegration.h`) with immutable sparse `PlanetSnowSeed` coverage (body ID, face, x, y), a canonical Surface provider and a deterministic weather provider. Native scheduling uses the Simulation tick rate and completed tick. `initializePlanetSnowpack` / `advancePlanetSnowpack` are also available at serialized World barriers. No automatic map opt-in; the old planar map snowpack block continues to reject planet maps. Existing planar PHYSIS and its save schema are unchanged. `readMappedPlanetSnowWeather` can consume a committed, active PHYSIS atmosphere cell explicitly associated with the requested planet site by its host; the host supplies body-local 3D wind. No automatic XZ projection, new atmosphere solver or implicit body association.

`PlanetSnowCell` owns exact integer water-equivalent volume and geometric bulk volume, in units of cm² × Q47.16 metres (one unit = 1/(10000 × 65536) m³). Area comes from two canonical CubeSphere reference-shell chord triangles, vertices quantized to mm and area rounded to cm². It is an approximate reference footprint, not exact curved or terrain-slope area; stable under terrain edits. Bounded coverage: 1..4096 sparse cells, reference radius <=1500 simulation metres, positive area <=100000000000 cm² per cell, total <=1000000000000 cm², 10 m SWE capacity. Existing local snow rate/temperature/density policies and rational carries operate on exact volumes, retaining incoming fractions smaller than one SWE depth quantum. Bulk compaction changes volume/height, not mass. Portable overflow-safe proportional transfer and exact water ledger (after = before + accepted - melted); one frozen donor budget and deterministic ordering; canonical cardinal seam neighbors and body-local tangent wind, no cross-body transfer or same-tick cascading. Missing sparse cells are closed. Bulk is normalized to authored density bounds after transport; exact mass conservation is for the quantized water volume, not bulk or analytic sphere area.

Separate opt-in component/resource schemas `physis.planet_snow_cell` / `physis.planet_snowpack_state` v1 persist columns, rates, coverage and tick. Staged load validates authored keys, config, reference radius/resolution/area and bounds; scheduler rejects mismatched completed ticks. A rejected snow batch publishes no snow writes (not a rollback of unrelated earlier systems). World staging/copy, transient planning arrays and sparse lookup require performance profiling. `samplePlanetSnowpack` exposes committed rounded SWE/depth, exact water/melt volume and radial snow top at the cell centre. `terraweave::samplePlanetSnowTerrain` samples the existing canonical ground at a supplied grounded point in the same body/cell and adds snow along radial up. MACRO's existing `applySnowpackCoating` consumes the returned snow sample without becoming simulation authority. Terrain corners/colliders remain unchanged. No live geometry/collision update, seam-blended mesh, automatic Studio authoring, contact compaction or NEREID meltwater delivery yet.

Verification: exact area kernel and standalone oracle Git blobs built with Linux Clang C++20, warnings-as-errors and UBSan, default and portable Fixed multiplication PASS. Each variant: 100000 full-width proportional transfer comparisons to a 128-bit reference, 160000 randomized unequal-area columns with exact water conservation, sub-quantum melt, compaction, 20/60 Hz hour parity (water=646913108, bulk=5390942567). 15 source/identity checks PASS, legacy planar core files unchanged. Native `physis_planet_snowpack` fixture authored for all six faces, reciprocal seams, unequal area, two bodies, stale/wrong-site weather rejection, no cascade, radial sampling, edited substrate, COW/replay/save/restore; full engine/CMake CTest, native topology fixture, Metal/Vulkan, Studio, catalog, geometry/visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i2-2026-12-01.md` / `docs/handoffs/macro-stage20i2-planet-snow-2026-12-01.md`.

### Stage 20I3 — dynamic planar and planetary snow-top publication

PHYSIS remains the only snow authority. No snowfall/rate/SWE/planet volume schema or canonical Earthworks/Surface mutation was added. `TerraWeaveSnowLattice.h` is a standalone centimetre-depth, Q16 cell-centre bilinear sampler with zero outside coverage. `freezeSnowHeightField` captures validated committed PHYSIS physical depth (not SWE or optical thickness), including dormant depth, into a compact immutable grid. `SnowTerrainBinding::reconcile` compares quantized content (not camera, wall time or tick alone); unchanged geometry skips reuploads. Changed row runs include the full interpolation halo; changed topology, restore-force or >4096 runs conservatively invalidate all resident tiles.

Opt-in native host: pass a persistent `SnowTerrainBinding*` and a long-lived reader-exclusion proof to `publishNativeTerraWeaveFrame` / Auto. `TerrainMutationCoordinator::setHeightOverlay` queues only affected resident tiles after initial activation, then `composeTerrainHeightOverlay` adds offsets to the existing full-resolution substrate patch and recreates its matching visible and SpatialWorld triangle geometry, preserving soil revision. A separate monotonic surface epoch tags dirty notifications, collision and existing GI/Box3D listeners. Derived collision publication uses the existing checked SpatialWorld copy/commit path; GPU replacements require the existing real idle barrier. No readers/steps/draws during partially published batches, and downstream Box3D/GI owners must independently confirm readiness. Existing NavMesh source samples the same frozen height offset at column centres (not exact triangle contacts). Existing adaptive visual LOD is disabled while this full-height owner is active; a cut/cavern owner cannot be combined implicitly. Zero snow restores exact substrate heights, not the disabled/adaptive mode. No automatic foliage/grass/Horizon snow geometry or dynamic MACRO material publication. Native caller must explicitly install/use this path; the default driver is unchanged.

Planet: `freezePlanetSnowSurface` derives a separate immutable Surface from the committed sparse PHYSIS planet columns and current substrate. Each canonical CubeSphere corner averages the incident cell depths (zero for unregistered cells); all 2/3 seam aliases get the same 1/16m radial offset. The derived mesh is geometric smoothing, not exact mass-volume reconstruction. Source Surface and its corners remain untouched; topology tables shared, identical offsets + substrate reuse geometry identity, complete melt returns the original substrate pointer. Copy bounded to 8,000,000 source corners. `GameView::bindPlanetSnowSurface` uses existing height/chunk invalidation and retains the bound snapshot through ordinary draw sync; stale substrate/failed publication quarantines drawing. Changed bodies require coarse corner terrain (no independently synthesized/authored detail or cave cuts). Collision uses the host's EXISTING body-local `PlanetTerrainCollision` publishers via `PlanetSnowTerrainPublication` with monotonic owner epoch and complete pin sets (including previously snowy bodies on melt). Exclusive readers must stay stopped until ready; per-owner publication reuses existing transactional creation, multi-body/render failures are retry/quarantine, not global rollback. GameCore movement, authoritative terrain queries and soil are unchanged; coarse LOD and vegetation are not contact-exact. No implicit weather/host setup or second overlapping physics scene.

Verification: exact standalone lattice header and retained oracle compiled on Linux Clang and GCC C++20 with warnings-as-errors and UBSan. Each PASS: 400000 randomized points, 90349 changed points covered by dirty halo, negative seams, melt, extreme extents, fragmentation. Total 800000 samples. 20 source/identity checks PASS; PHYSIS and canonical Surface source files absent from diff. Native mock-RHI/SpatialWorld regression added to `terraweave_review_fixes`, corner seam/melt fixture added to `physis_planet_snowpack`, optional real Box3D raycast/retry fixture `terraweave_planet_snow_collision` authored (renderer callback is a test oracle only). Full engine build, CMake CTest, actual Mac/Metal/Vulkan/Box3D/GameView/Studio, skill catalog and live visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i3-2026-12-01.md`. Next: pressure/contact-driven compaction and footprints, live snow materials/vegetation/LOD, NEREID meltwater delivery.

### Stage 20I4 — pressure contacts and sparse fine snow imprints

PHYSIS still owns the water-equivalent mass; snow contact changes geometric bulk/depth only. Opt-in native host calls `installPlanarSnowContacts` or `installPlanetSnowContacts` after existing snow/climate and actual contact producers, before persistence seals; explicit standalone initialize/advance APIs are also available. One shared `SnowLoadContact` ECS input per preallocated sample entity, with canonical snow-column Entity generation, local sub-bin u/v, completed tick, actual normal load in mN, covered area in cm² and active flag. No automatic contacts from actor Transform, camera, wheel visuals or particles. The producer owns real support/contact geometry, distributes load among feet/wheels/pads and splits footprints at coarse-cell/planet chart boundaries. `locatePlanarSnowContact` and `locatePlanetSnowContact` map actual supplied positions, the planet path also requires expected stable body ID. `rasterizeSnowContactRectangle` resolves a bounded half-open Q16 local rectangle to <=256 occupied bins, quantizes covered area to cm² and preserves its integer normal load exactly via prefix differences. `publishSnowContactSamples` writes existing sample slots and disables unused ones. Repeated real contacts form tracks; no guessed path across an airborne gap. Arbitrary rotated/mesh contact rasterization and automatic physics producers are not included.

`SnowContactConfig`: default 64 subdivisions per side (2..1024, sparse), yield 5 kPa, full response 120 kPa, indentation rate 150 mm/s, cap 250 mm, fillPermille 1000; native fixed tick rate bound to snow owner. These are authored response coefficients, not a measured constitutive snow model. Pressure = normalLoadMilliN * 10 / coveredAreaCm2 in Pa, scaled by fraction of bin covered. Multiple same-bin samples combine loads once per tick with capped covered area (approximate union for overlap). Sub-bin integer areas partition each parent area exactly; planet uses uniform parametric subareas of the existing approximate reference footprint. Limits: 4096 sample entities, 32768 sparse track records, 4096 touched parent columns, parent area <=1e11 cm² with >=1 cm² per bin. No dense per-cell fine allocation. The fixed-point indentation kernel retains fractional rate carries and caps bulk loss by existing packed-density floor; actual SWE/water volume is unchanged. Planet writes exact existing AreaSnowColumn.bulk only; plane writes ceil Q16 SnowpackLayer.depth and persists a bounded fractional geometric-loss remainder (not a second water ledger). Climate still operates on rounded planar depth; exact conservation is water mass, not a full physical fine-volume reconstruction. Local shape recovery uses actual accepted fresh snowfall, clamps on shrinking/fully melted snow and does not restore physical bulk. Inactive planar chunks retain their traces without new contact compaction. Stale input ignored; future/bad current samples reject the batch; stable sorted planning and staged World publication. No automatic eviction at caps.

Separate opt-in schemas `physis.snow_load_contact` / `physis.snow_contact_state` v1 serialize bounded track/remainder state, configuration and tick; staged load validates owner identity, sites and area bounds. Existing PHYSIS climate/plane/planet snow schemas are unchanged when disabled. Planar immutable `SnowHeightField` now captures same-tick sparse fine residual. Global cell-centre bilinear interpolation across negative coordinates, climate and tile boundaries, approximate area-weighted mean correction (coarse depth already includes compaction) and nonnegative clamp. Fine and mean changes/removals enter existing dirty halos even when coarse centimetre samples are unchanged. Existing mesh/SpatialWorld collision publication consumes identical offset samples; actual track visibility/contact resolution depends on terrain tessellation (not automatic adaptive subdivision). Planet exact bulk compaction reaches existing coarse snow-top geometry; `samplePlanetSnowTrackRelief` exposes fine residual inside canonical cell with a zero-at-edge taper. Fine planetary mesh/collision and continuous across-face footprint reconstruction are still pending. IMPRINT gameplay traces remain a separate mechanic, no duplicate snow authority.

Verification: exact standalone pressure kernel, sparse track lattice and retained oracle compiled on Linux Clang C++20 with UBSan and GCC C++20/portable Fixed multiply with UBSan, warnings-as-errors. Both PASS with identical output: 20/60 Hz indentation=9830 Q16 raw, 100000 randomized bounded bulk updates (94497 compacted), unchanged SWE, 400000 relief samples (201115 changed covered by dirty halo) per variant. 19 source/identity checks PASS; canonical snow/Surface files unchanged. Native `physis_snow_contacts` and extended `terraweave_review_fixes` fixtures authored for ECS sample/rectangle, replay/save, stale/future guard, fill/melt, same-body planet compaction and actual mock-RHI/SpatialWorld fine-only invalidation. Full engine/CMake CTest, real native contacts/Box3D, GPU, Studio, catalog, visual/performance acceptance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i4-2026-12-01.md` / `docs/handoffs/macro-stage20i4-snow-contacts-2026-12-01.md`.

### Stage 20I5A — native contact loads, snow materials and grass burial

Opt-in single-authority `engine/world/PhysisSnowBox3D.h` reads real touching Box3D manifolds after the existing Scene step and before collider replacement. It uses `totalNormalImpulse` across substeps, projects the ground-to-body normal onto local up, quantizes impulse once and combines points into canonical snow bins. Explicit live ground-owner filter, scene and climate/contact tick guards, awake dynamic sources, sensor and unsupported normal rejection. Native handles stay outside ECS. The host supplies per-source effective contact area; integer allocation distributes it once across occupied bins by load with capacity bounds and reports actual versus requested area. No measured pressure footprint, no cached sleeping impulse, no inferred gait or automatic native installation. Planar and expected-body planetary site resolvers use existing PHYSIS columns; motor proxies can submit an explicitly supplied normal load only from their actual grounded state. Record quantized samples for replay; do not treat float physics as deterministic lockstep. Publish through existing persistent SnowLoadContact slots before compaction.

The planar native SnowTerrainBinding now enables snow optics and grass burial using the same immutable height offset. TerrainPatch retains optional centimetre depths at its existing physical vertices; classify each original triangle into six buckets (0..5 cm), emit it once into a bounded material group. Compatible active normal-mapped opaque MACRO materials use shared `applySnowDepthCoating` on a copy of the authored profile; no invented SWE or new shader. Ordinary opaque PBR can use an explicitly approximate untextured factor proxy, unsupported graph/transparent/slab/team materials remain unchanged. Dry restores the authored material, and uniform flat quads remain indexed. Native frame/auto driver accepts an optional authored material provider. Grass samples the same frozen snow offset, keeps roots at original substrate, omits conservatively fully buried blades/heads at existing LODs, preserves fire/wind and authoritative coverage, dirties only intersecting patches. Partial burial relies on terrain occlusion; no plant mortality/canopy snow or new fine tessellation. Existing PHYSIS SWE and planetary water/bulk owners unchanged.

Exact standalone C++20 policies compiled and run on Linux Clang and GCC (portable Fixed on GCC), warnings-as-errors and UBSan: both PASS, identical 100000 area allocations, 1649666 bins, 91785 clipped requests, 2848500 triangle buckets per variant; load unit and burial checks. 20 source/identity checks PASS. Authored optional real `physis_snow_box3d` fixture and extended `terraweave_review_fixes` material/burial regressions; native CTest, full build, actual renderer/Box3D, Metal/Vulkan, Studio, catalog, visual/performance NOT RUN. Fine planar tessellation, planet fine seam tracks/material rendering, sleeping/load policy and automatic native app wiring remain. See `docs/agent-handoffs/physis-snowpack-stage20i5a-2026-12-02.md` / `docs/handoffs/macro-stage20i5a-snow-native-2026-12-02.md`.

### Stage 20I5B1 — physically triggered nested snow terrain

Opt-in `SnowTerrainBinding(SnowRefinementConfig)` derives a complete immutable `SnowRefinementPlan` from the committed, centimetre-quantized sparse snow-track depressions and their conservative interpolation support. No camera, distance, visual LOD, or current pin set participates in the physical resolution decision. Default factor=1 retains the previous uniform geometry. Explicit factor=2..8 uses nested resolution (base-1)*factor+1 <=129, maxMarkedTiles <=4096, and a caller-reserved stable disjoint collider-ID block per tile at least 2*(fine-1)^2 and <=65534. Example: 16m tile, base 33, factor 4 -> fine 129 and reserve >=32768 IDs per tile. Reject incompatible base/factor or coverage budget overflow rather than silently choose view-dependent precision.

Fine tiles whose track support touches a common edge request identical fine segments on both sides; a fine/coarse edge retains precisely the coarse vertices/segments. `visitSnowNestedTriangles` collapses unused fine boundary vertices to canonical coarse indices and omits zero-area triangles, preserving +Y winding and complete projected coverage. Compose physical heights from existing Earthworks and snow offset, emit one actual triangle list for model, SpatialWorld, existing Box3D publisher and LumaWeave GI. MACRO material buckets use the same stitched vertex indices, not a second tessellator. Existing uniform/non-snow/cave paths remain unchanged; no implicit cave composition. Coarse vs refined geometry remains an approximation of the continuous depth field. Fine geometry is whole marked tiles, not per-blade or arbitrary sub-tile tessellation; actual resolution is capped by configured base/factor and may still undersample very narrow marks. Existing NavMesh samples the continuous frozen height offset; it is not exact triangle contacts.

Runtime preflights all physical pin reservations, retained leases, unused reserved ID space and old/new triangle high-water (<=4M) before publishing any tile in this call. Reservation and nested grid policy remain immutable for coordinator lifetime; host must hold reader exclusion across partial publication, allocate unique stable blocks for gameplay pins and keep original terrain owner disabled. Changes to track halo or edge mask queue affected resident replacements; no track means base resolution; restore-force rehydrates. Native frame driver uses the existing binding argument. Per-tile copy/commit and RHI idle gates remain correctness-first; no measured performance claim or automatic app enablement. No new authoritative snow mass/state.

Exact standalone C++20 topology kernel and oracle compiled with Linux Clang and GCC -O2 -Wall -Wextra -Werror -pedantic -fsanitize=undefined -fno-sanitize-recover=all; both PASS: 736 stitched meshes, 3709504 triangles, 2000 randomized plans each, exact boundary segment multiplicity, +Y projected winding, projected area and symmetric seam flags. 17 source/identity checks PASS. Native review fixture authored for real PHYSIS pressure contacts, 3D fine/fine and fine/coarse edges, reserved range refusal, matching mesh/GI triangle counts and rollback. Full native/CTest, Box3D, Metal/Vulkan, Studio, catalog, actual visual/performance NOT RUN. Planet fine seam tracks/material rendering, tree/canopy cover, sleeping support and meltwater owner routing remain. See docs/agent-handoffs/physis-snowpack-stage20i5b1-2026-12-02.md.


### Stage 20I5B2a — seam-continuous planetary contact relief
Opt-in `engine/world/TerraWeavePlanetSnowTrackField.h` freezes the same-tick committed planetary snow/contact ECS into immutable sparse per-body depressions and area-weighted mean corrections in Q16 metres. `PlanetTrackChart` uses the actual `game::kSphereFaces` basis, integer half-grid nodes averaging incident physical bins (two at an edge midpoint, three at a cube vertex, four at an ordinary bin corner), and bilinear interpolation; exact shared chart coordinates match across rotated/reversed face seams. No dense fine sphere, invented diagonal through a cube corner, new persisted state, or camera/genre-dependent physics. Missing bins are zero. `PlanetSnowTrackField::snowDepth` applies a bounded residual to owner-supplied coarse depth; positive correction is limited by existing depth, so dry surfaces remain dry. Derived geometric smoothing is not exact fine-volume reconstruction. `PlanetTrackChart::plan` marks all parent cells touched by depression or mean support including face seams, returns reciprocal fine-edge masks, and rejects invalid input or more than 4096 marked cells across the entire field. Existing tapered PHYSIS query is unchanged for compatibility. Live fine mesh, collision, GI and MACRO material publication remain pending in 20I5B2b; this source does not install a runtime owner. Standalone exact C++20 kernel and test blobs: Linux Clang/GCC UBSan both PASS, each 144961 seam alias comparisons, 41760 boundary nodes, 4814 exact representable bin centres and 20 plans. Native PHYSIS contact regression and CTest target authored, full native/engine/GPU/Studio/catalog/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2a-2026-12-02.md`.


### Stage 20I5B2b1 — shared physical planetary snow triangles and Box3D source
Opt-in `freezePlanetSnowFineSurface(world,substrate,PlanetSnowFineConfig,previous)` captures the existing committed coarse snow and contact field at the same tick. Default physical factor 16; explicit powers of two 2..128, maximum 4096 marked cells and 4M fine triangles across bodies. No camera dependence. The shared nested chart kernel keeps the old planar ratio limit of 8. Fine vertices interpolate the actual existing coarse chord triangles with the original diagonal, apply the bounded radial contact residual and retain Q16 physical depth and cell UV; unrefined edges collapse to coarse vertices. Exact rational CubeSphere alias selection and all shared sampled boundary positions/depths checked before returning a snapshot; corners shared with unmarked cells must stay coarse. Reject inverted/degenerate geometry and out-of-range vertices. Immutable per-cell meshes are reused when identical. The existing coarse 1/16m snow corner quantization remains the baseline, so very shallow or undersampled tracks may not affect geometry; this is not exact fine mass reconstruction or a curved replacement terrain authority.
`PlanetTerrainCollision::publish` optionally consumes the snapshot's `PlanetSnowFineMeshSet`. Replace (not overlay) existing cell triangles within the same tile owner, weld exact body-local positions, keep untouched tile handles and reject over 65536 vertices/131072 triangles per tile or float-degenerate triangles before native writes. Existing per-body transactional creation and old handle retirement preserved; no overlapping second physics scene. `PlanetSnowTerrainPublication::publish` requires explicit fine-consumer opt-in, tracks fine identity with the monotonic epoch, requires affected and previously affected body pins, and passes the same immutable snapshot to the render callback. **GameView currently rejects/quarantines fine snapshots**: actual renderer/GI/MACRO material binding must consume this geometry in 20I5B2b2 before a game enables fine publication. No claim of live rendering or complete cross-system acceptance.
Exact standalone Linux Clang and GCC C++20 with warnings-as-errors and UBSan: both mesh oracles PASS, each 672 stitched meshes, 4146624 triangles, 3132 shared synthetic cube edge segments. Both original planar topology oracles rerun PASS after refactor, each 736 meshes, 3709504 triangles, 2000 randomized plans. Authored optional real Box3D contact-seam/raycast/rollback fixture; full native/engine/CMake, actual CubeSphere+ECS adapter, GameView, GPU, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b1-2026-12-02.md`.


### Stage 20I5B2b2a — exact planetary snow leaf render publication
`PlanetSnowRegionMesh.h` / `buildPlanetSnowSurfaceRegion` project the immutable fine set and existing coarse Surface into bounded chart regions (up to 16x16 cells). Fine cells replace coarse triangles, exact Q16 positions/depth are welded by chart coordinate; mismatched samples, invalid triangles and region caps (65536 vertices, 131072 triangles) reject. Complete six-face coverage is checked, including rejection of missing odd-size quadtree strips. `PlanetRenderer::bindFineSnowMesh(fine,substrate,exclusive)` stages all physical leaves of each affected body, compares actual boundary segments and depth/position across canonical CubeSphere aliases, converts the exact body-local positions to float as Box3D does, preserves the existing terrain color/splat/fog attributes, computes area-weighted normals from the actual triangles, and uploads indices without skirts or geomorph. Explicit aggregate 4096 leaves, 4M total triangles, 256 MiB candidate GPU buffers and 262144 unmatched boundary-segment cap; old+candidate fine buffers may coexist until commit. On any failure discard staged allocations, keep old leases; on success replace after exclusive resource-idle proof. No reuse across changed complete fine identity yet. Same immutable identity/substrate avoids reuploads; physical edits mark stale, shutdown/world reset retire buffers, cave selection/capture/cut and authored/synthesized detail composition refused. Affected body draw uses only its physical leaf buffers with conservative frustum bounds and no parent/far-sphere/horizon fallback, ocean projection consumes the same buffers. Ordinary bodies retain old CDLOD. `GameView::bindPlanetSnowSurface` now accepts the fine snapshot through the existing barrier, validates geometry/substrate identity, invalidates pending frame leases, and quarantines failure/stale bindings; clearing fine restores ordinary render. Host still must opt in to fine collision publication with exclusive readers. Whole-body leaf rendering is correctness-first and can be costly or refused on large/odd topologies. Existing material shading is unchanged; normals may differ between leaves, and camera/picking/vegetation queries still use coarse PlanetSurface. Actual MACRO optical shader/material buckets and LumaWeave geometry publication remain pending 20I5B2b2b. No actual native draw/visual or end-to-end physics/render proof yet.
Exact standalone region helper/test built and run on Linux Clang and GCC C++20 with -O2 warnings-as-errors and UBSan: both PASS, each 600 mixed regions, 1692484 exact source triangle comparisons and 851642 welded vertices, coverage holes/duplicates and malformed/budget refusal. Previous nested grid and cell mesh dependency hashes matched. Authored `planet_snow_leaf_publication` recording-RHI native fixture for actual upload bytes, identity reuse, failed allocation rollback, stale geometry/idle refusal and clearing. Native fixture and full engine compile, CMake/CTest, real GameView/Box3D/Metal/Vulkan, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b2a-2026-12-02.md`.


### Stage 20I5B2b2b1 — physical planetary snow GI and optical proxy
`engine/world/PlanetSnowGiPublication.h` replaces explicit existing host-owned terrain GI chunk IDs through the existing GiGeometryScene and CPU/GPU target publication API. The host supplies complete six-face region covers, ownership/no-overlap proof, frozen body-local -> GI projection, actual linear substrate albedo per triangle, and reader/target/frame proof. Uses the identical fixed physical region triangles (fine replaces coarse), caps aggregate work (default 1M triangles, max 4M, 4096 regions), rejects malformed geometry/IDs, conflicting epoch and foreign chunk identity, and stages the existing scene before target acknowledgement. Unrelated chunks retain identities; target refusal leaves the live GI scene unchanged. Frame revision changes require explicit host reprojection of unrelated sources and full probe invalidation. Dry/current snapshots rebuild existing slots rather than restoring stale baseline. Scope is fixed for adapter lifetime; host owns initial baseline and retirement. `PlanetSnowTerrainPublication::publish` adds optional GI callback receiving the same snapshot and epoch after collision/renderer. Once opted in it cannot be omitted, including melt; readers must remain excluded until global readiness (no multi-owner rollback).
`MacroSnowOpticalWeight.h` shares the existing bounded far-opacity approximation from MACRO coating depth. Fine planet vertices carry quantized opacity in the existing color alpha byte; existing GLSL/MSL planet shading blends a linear snow tint after authored triplanar shading, only on exact fine bodies and never on ocean/ordinary terrain. No vertex/uniform size change. GI uses the mean of the three exact alpha bytes for diffuse color with the same tint and supplied substrate albedo. Planar PBR fallback reuses the helper. This is an optical proxy, NOT real MACRO grain replay or BRDF; coarse-only planetary appearance remains legacy. Exact picking/ground queries still pending. Native host must explicitly bind GI; no automatic application wiring or live probe proof. Existing `CavePlanetGiViewFrame::capture(...).projector()` can supply the actual LENS/body transform without another projection implementation.
Actual isolated Linux Clang/GCC C++20 UBSan both PASS: each 200001 depth samples and all 16777216 alpha triplets, monotonicity, quantization bound, mean/permutation, invalid input and dry preservation. Exact Git blobs verified. Authored native GI scene/BVH target-refusal/rebase/melt/lease fixture, recording-RHI alpha check and optional Box3D multi-owner GI acknowledgement regression, **NOT RUN**. Full engine, native CTest, actual GI/Metal/Vulkan shaders, Studio, catalog, visual/performance NOT RUN. See `docs/agent-handoffs/physis-snowpack-stage20i5b2b2b1-2026-12-02.md`.
## Geometry clipmap (stage 1, presentation topology)

For camera-centred heightfield presentation reuse `engine/render/GeometryClipmap.h`; see `docs/terrain/geometry-clipmap.md`. Construct `GeometryClipmapTemplates(quarterCells)` once per geometry configuration and build an independent allocation-free `planGeometryClipmap(settings, cameraXcm, cameraZcm)` for each LENS observer. Consume the shared integer lattice and the selected index variant. Camera plans do not own collision, soil, cave topology or gameplay residency. Keep the existing terrain renderer enabled until a revisioned GPU height cache, draw path, height seam parity and hybrid exclusion policy are integrated. CPU CTest `geometry_clipmap` is authored but NOT RUN; there is no native GPU or visual acceptance at this stage.

## Geometry clipmap height cache (stage 2)

Reuse GeometryClipmapHeightPages once per world via
`makeEarthworksClipmapHeightPages(earth)` and
`advanceEarthworksClipmapHeights` at the committed source barrier. The epoch
must change on any rollback/restore/base replacement. Supply gap-free
EarthworkChange records for partial invalidation, otherwise refresh fully.
Keep a separate GeometryClipmapHeightWindow per camera and its dedicated
R32F array texture. Prepare with `prepareGeometryClipmapHeights`; consume
the checked upload batch through `publishGeometryClipmapHeightTexture` only
after actual exclusive GPU/capture access is established. Reset publication
on replacement/failure; draw the existing terrain fallback when not ready.
Do not block the GPU per camera move or alter ECS/collision residency.
See docs/terrain/geometry-clipmap.md for the precise contract. CPU CTest
`geometry_clipmap_height` authored, NOT RUN; shader draw, GPU resource
owner, material control maps and acceptance remain pending.

## Geometry clipmap GPU presentation (stage 3a)

Use `GeometryClipmapGpuRenderer` from engine/render/GeometryClipmapGpuRenderer.h.
One world/configuration owner shares immutable lattice and index buffers
across cameras. Initialize and prepare before passes inside a recording GPU
frame. Use a stable nonzero observer ID and the existing Earthworks page
cache. Keep the returned immutable lease for every draw/capture; do not
mutate or free its atlas independently. The bounded owner uses actual
Device GPU fences plus CPU lease lifetime and the shared allocation budget.
On a deferred or failed prepare keep the established terrain fallback.
Never wait on the GPU per frame.

`GeometryClipmapDrawData.h` defines integer X/Z rebasing and spatial
parent-triangle morph uniforms; both colour/depth vertex paths share these.
`GeometryClipmapRenderer3DBridge.h` submits diagnostic opaque and sun
depth callbacks only, with the correct pass format and origin. This is not
a production replacement: PBR/shadow receiving, other pass parity, temporal
transitions, hybrid coverage, Caverns exclusions and native visual tests
are still pending. Shutdown only between frames after callbacks/captures
release their leases and GPU work completes. See docs/terrain/geometry-clipmap.md.
Mock CTest geometry_clipmap_gpu_contract authored, NOT RUN; independent
JS seam oracle is not actual GPU evidence.

## Geometry clipmap GPU rendering (stage 3)

Reuse GeometryClipmapGpuRenderer for immutable shared mesh buffers and a
bounded pool of per-observer R32F height atlases. Call initialize/prepare at
the graphics owner boundary in a recording frame before the pass; require
an actual submission/completion fence. Retain the immutable view lease
across opaque/sun depth draws, and never overwrite a leased or GPU-live
atlas. If no lease, retain the canonical fallback. Explicit shutdown must
succeed before Device destruction. Diagnostic Renderer3D integration uses
submitGeometryClipmapDiagnostic, not a second scene renderer. This path
has no production PBR/GI/RT/motion or validated capture replay yet. See
docs/terrain/geometry-clipmap.md. The mock-RHI CTest source
geometry_clipmap_gpu_contract is authored; native and hardware NOT RUN.

## Geometry clipmap hybrid routing (stage 4)

Use GeometryClipmapCoverage.h for whole-cell coverage/cost selection.
Supply a current explicit occupancy roster, including the exterior collar
and actual stitched visual boundary profiles. Unknown cells are not empty.
Do not replace flat quads, authored/STRATA meshes or cave-cut surfaces inside
the rectangle. A failed selection suppresses nothing. PreferClipmap cannot
override geometry safety. Native drawTerraWeaveClipmapDiagnostic is opt-in
and requires same Earthworks identity, current revisions and explicit
exclusive diagnostic scene ownership; it preserves grass and existing
physics/collision and does not change global replacement rosters. It cannot
yet render arbitrary excluded holes inside rings, and production PBR,
GI/RT/motion/capture parity and automatic roster generation are pending.
See docs/terrain/geometry-clipmap.md. Coverage/height CTest authored, NOT RUN.

## Geometry clipmap masked blocks (stage 4b)

Reuse GeometryClipmapBlockTemplates and planGeometryClipmapMaskedCoverage;
never create a competing geometry buffer per camera or tile. A mask can
suppress only complete regular terrain cells with exact original triangle
area and compatible exposed visual profiles. Missing/incompatible/flat/
clipped/STRATA/authored regions retain their original owners. Masked draws
use unmorphed heights; do not apply the full-ring spatial morph to a mask.
drawMasked reuses the same five GPU index buffers and atlas lease, trimming
runs with per-pass block bounds. Use extractTerraWeaveClipmapCoverage only
with authoritative complete sparse occupancy and at the current owner
barrier. For native diagnostic submission use
drawTerraWeaveSparseMaskedClipmapDiagnostic or the explicit-roster variant.
Certified Caverns groups need explicit host proof of current rims/volumes
and pass ownership; never suppress clipped terrain. Source validation,
C++/hardware acceptance, mismatched-boundary transition strips and
production PBR/pass parity remain pending. See docs/terrain/geometry-clipmap.md.

## Geometry clipmap seam transitions (stage 4c)

For diagnostic masked terrain, opt into settings.transition.enabled and
set maxHeightDeltaCm/maxTransitionTriangles. Reuse the actual fallback
visual edge profiles: corrections require complete profiles, equal
corners, bounded height differences, and exact whole-tile ownership.
GeometryClipmapSeamTransition.h splits the affected original triangle
edges at every target knot; corrected blocks replace rather than overlay
the immutable ranges. Unknown or invalid profiles and budget failures
keep fallback. The compatible masked path supports transition.morphCells
with a smooth band pinned at every tile border and parent-lattice sample.
If any CPU transition geometry is needed, morph is deliberately disabled
for that mask until CPU/GPU morph parity is certified. This is spatial
morph, not temporal camera-snap smoothing. Renderer3D submission must
prepareMasked before suppressing terrain. Transition allocations are
bounded, charged to the shared Device budget and guarded by fences and
capture leases. Native and hardware acceptance NOT RUN. See
docs/terrain/geometry-clipmap.md.

## Terrain Control Map (stage 5a)

Use engine/world/TerrainControlMap.h for opt-in fixed-spacing material
authoring: stable 32-slot material palette, 32-bit words, expected-stamp
transactions, dirty bounds and versioned snapshots. Keep soil elevation,
collision and Caverns ownership separate. Never mip-filter packed IDs.
TerrainControlMapRhi.h and TerrainControlAtlasPool.h provide dedicated
linear RGBA8 nearest one-mip toroidal windows and fence/lease-safe partial
uploads. On missing/failed publication keep an explicit material fallback.
Resolve existing terrain-pbr assets using TerrainControlMaterial.h, not a
second asset registry; use TerrainControlSamplingShaders.h for direct-array
height blend/detiling and rebased gradients. Production Clipmap PBR/VT
binding, phase table, Studio/MCP and actual persistence remain pending.
Native terrain_control_map CTest authored, NOT RUN. See
docs/terrain/geometry-clipmap.md.

## Clipmap direct-array PBR (stage 5b)

Reuse TerrainControlPbrBinding.h: prepare a current control atlas lease,
a shared TerrainControlPhasePool, and a publication from the existing PBR
texture asset owner (stable resolved layers, retained immutable data,
repeat sampler certification and actual fence markUsed). Prepare the
material lease for the same observer and integer render origin as the
geometry. GeometryClipmapGpuRenderer::preparePbr preflights color
variants before diagnostic callback registration/fallback suppression.
Pass TerrainControlPbrLease to the existing whole or masked diagnostic
bridge; depth uses the original geometry path. PBR shader source uses
canonical GGX, Renderer3D sun shadow and scene output helpers, not a
second lighting system. Seven texture slots, U0/U1/U2; 384x32 RGBA32F
phase atlas with fence-safe leases. Default word outside the local
control atlas, coarse mip fade for subpixel/large local UV. Keep legacy
terrain default until native acceptance; VT, GI/RT/motion/spot/capture,
asset loader, Studio/MCP and actual persistence remain pending.
See docs/terrain/geometry-clipmap.md.

## Clipmap virtual materials / feedback (stage 5c)

Reuse TerrainControlVirtualBinding.h and the existing file streamers.
The three material domains use indexed mip page tables and linear RGBA8
repeat-gutter pages; stable palette slots independently resolve base/AO,
normal/roughness and height logical layers or -1 direct fallback.
Direct/Auto/Virtual mode is on TerrainControlPbrAssets. Validate actual
Device metadata, streamer resource epochs, retained asset lifetime and
real markUsed/canPump ownership barriers. The optional 13-slot color
variant uses canonical VirtualTextureSampling trilinear functions.
TerrainControlVirtualFeedbackSession uses existing depth-tested RGBA8
feedback passes, async readback, prefetch and file-streamer pump. Pass
TerrainControlFeedbackCapture to the current diagnostic scene bridge
only at a pre-pass frame barrier; updateStreaming requires the shared
stream owner mutation barrier. Feedback samples the same geometry and
detile taps, one channel/selection per accepted capture, but does not
replay other scene occluders. Shutdown at real completion. Far painted
control pages, full production integration and native acceptance remain
pending. Never filter packed material IDs as colors. See
docs/terrain/geometry-clipmap.md.

## Far categorical control pages (stage 5d)

Use TerrainControlFarPages.h and TerrainControlFarPool.h for optional
far material control residency, not ordinary filtered material VT.
32x32 exact packed-word pages, 4x4 per level, 1..24 levels; choose a
sufficient level count with terrainControlFarRequiredLevels for actual
coverage. Coarse reduction counts exact original words including default
cells; ties default then lowest original word. Never average bits.
The local exact-resolution atlas wins, then finest covering published
far level, then explicit default. Dirty/entering pages update under
bounded work/upload budgets; missing history/restore/failure refreshes.
Retain the same source/revision/observer far and near leases through
prepareTerrainControlPbr; never use untracked handles or overwrite
live GPU/capture resources. Direct/feedback uses far tex7, virtual color
tex13, shared U4. Auto can retain far with direct arrays under slot
pressure. Source scan costs and native GPU/visual acceptance remain
unmeasured; small paint features can disappear at categorical coarse
levels. Keep existing renderer default. See docs/terrain/geometry-clipmap.md.

## Clipmap material displacement / MACRO source (stage 6a)

Use TerrainControlDisplacement.h with immutable host-provided linear
height mips of the same PBR material publication. Blend signed metric
offsets from canonical control fields, use world UV/height blend/detile,
fade unresolved detail with lattice spacing. Pin all ring and tile
boundaries and near-control window edges. Pass the optional displacement
lease to the existing GeometryClipmapGpuRenderer::prepare; it combines
a complete canonical R32F upload, not a second authored mesh or physics
source. Full refresh on displaced/ordinary switch; same immutable
snapshot reuse only. All regular color/depth/feedback use the same
atlas, spatial morph disabled, corrected transition meshes rejected,
conservative cull expansion. Keep ordinary terrain on preflight failure.
GeometryClipmapSurfaceSource.h visits actual selected triangles with
current cache/lease checks and bounded work, and projects into the
existing MACRO ScreenSurfaceVertex-compatible contract using caller
material UVs. CPU reference is not frontmost GPU visibility. MACRO's
canonical implementation lives on feature/macro-microgeometry-20261130;
reuse it after integration, do not fork microgeometry or point storage.
Native and real GPU acceptance NOT RUN. See docs/terrain/geometry-clipmap.md.

## Stage 6b canonical MACRO integration

Use integration/terraweave-macro-20261130 for joint terrain/MACRO work.
Pinned parents: TerraWeave 3c8786c8 and MACRO bba31435; merge 126c8bdf.
TerrainControlMacroProfiles.h adapts existing macro::MaterialProfile and
NormalHeightTile at asset time, never create a second normal solver or
profile. Optional TerrainControlPbrAssets::macroPalette and per-view
detail cap publish 32 canonical appearance records in U5. Use
GeometryClipmapMacroShaders.h's canonical macroRefineAlbedo injection
for direct/VT/near/far/seam color; original depth/feedback unchanged.
TerrainControlMacroSampling.h uses actual selected triangle references,
canonical ScreenGrid / sampleProjectedTriangle / makeScreenPoint,
normal relief, per-sample controls and mixed/detiled material inputs.
This is an ephemeral CPU candidate, not native scene visibility.
Never bypass SelectedOpaqueBlocker::CustomOpaque; actual complete
custom terrain raster replay/point/analytic depth remains pending.
No main merge, native tests and GPU acceptance NOT RUN.

## Stage 6c1 — exact selected Clipmap occluder replay

On the isolated TerraWeave+MACRO integration branch, use the canonical
SelectedOpaqueCommands custom source kind and
Renderer3D::drawCustomOpaqueReplayable. Register before the main draw
with the MACRO tile hook already armed. Only actual indexed ranges are
recorded; customOrdinal is a binding index, not an owner ID. Keep
unknown custom sources and all other incomplete-scene blockers.
GeometryClipmapMacroReplayCapture retains the exact view/mask/material
lease and U0/U1/route, using the existing canonical replay helper to
issue draws. U7 crop preserves clip Z/W and original shadow sampling
coordinates. Native/base state 1, candidate state 0: terrain is an
ordinary occluder, not an analytic MACRO hit. Never mark it eligible
until a real same-ray relief candidate path is present. No separate
mesh, point cloud, recull or automatic tile callback. Native/Metal
acceptance NOT RUN; see docs/terrain/geometry-clipmap.md.

## Stage 6c2a — terrain grain shader source contract

Reuse TerrainControlMacroGrains.h (32 canonical AnalyticGpuParams in U6)
and GeometryClipmapMacroGrainShaders.h (main/native-centre/base/candidate)
with the existing U5 fixed chart. Never bind an analytic replay mode
unless the actual main native mode was selected. Per-fragment near
single-slot, flat, neutral, non-detiled chart admission and categorical
boundary/precision guards are mandatory. Candidate state 1 requires
complete canonical grain hit; miss preserves ordinary depth. Baked relief,
already displaced base and mixed controls need the canonical composite/
residual path. Source-only staging: no production eligibility/demand
change, no native/Metal acceptance. See stage 6c2a handoff.

## Stage 6c2b — optional native grain route

GeometryClipmapGpuRenderer::prepareMacroGrains publishes a frame-local
immutable view/material/projection/fence U6 lease. Prewarm all four grain
phases (main/native-centre/base/candidate) for each possible selected
direct/VT and regular/seam route. The optional final draw argument is
admitted only on the matching actual route with all phases ready.
GeometryClipmapReplayDraw retains the actual main pipeline and grain flag;
bindMacroReplay must use the exact matching lease/U0/U1 and distinct
phase pipeline. Never upgrade an ordinary draw to analytic replay.
Renderer3D enables native depth only inside the armed negotiated HDR
opaque route with no known blocker or incompatible receiver/MRT/debug
request. The capture submits broad near-control demand only after actual
grain draws; existing shared tile budgets apply. No extra geometry or
uploads. Grain-only charts with U5 appearance remain the initial scope;
mixed/detiled/height substrate and displaced-base residual relief are
pending. Host scratch ownership and real native acceptance NOT RUN.
See the stage 6c2b handoff.

## Stage 6c3a — canonical continuous terrain relief

TerrainControlMacroRelief.h packs existing canonical NormalHeightTile
charts into a bounded signed RG16-in-RGBA8 mip-0 array, preserving
heterogeneous logical extents and zero padding. Existing material owner
allocates/unpublished-upload/publishes macroRelief and retains/marks
actual resource usage; no per-frame bake or second texture owner.
The relief-capable U6 retains 32 canonical records; nonzero keys.w is
one-based layer and shape.xy logical dimensions. Grain-only keys.w=0.
GeometryClipmapMacroReliefShaders.h adapts only array fetch/dimensions
in canonical height traversal, using actual terrain phase UV/gradients.
Single near non-detiled neutral-scale detailed charts only, rotation
and mild metric slopes allowed; complete actual hits certify candidates.
Main/native/candidate share the field; base keeps depth. Keep authored
normal shading for continuous relief. Slot 14, 15 texture slots; 64
grain/relief phase keys; exact original lease and pipeline in replay.
U5 chart independent of albedo strength; optional uniform/array/warmup
failure preserves ordinary or supported grain-only path. Continuous
demand 2x2, grain-only up to 4x4, existing budgets. Mixed/detiled/scale,
composite grains over height, displaced residual, importer and default
scratch host are pending; native/Metal acceptance NOT RUN. See 6c3a handoff.

## Stage 6c3b — certified combined relief

Use GeometryClipmapMacroCombinedReliefShaders.h with the canonical
height array/phase table and terrainVirtualTap hash, quarter turns and
smoothstep weights. Actual mixed relief uses terrainControlHeightBlend;
retain fixed explicit gradients at the final hit. No averaging of
separate depth hits. Asset upload publishes conservative periodic RG16
partial derivative bounds (logical extents, wrap edges, rounded outward).
Existing U6 relief grain.yz carries slopeUv and shape.w the certified
normalized height extent. No new resource, geometry or draw-time upload.
Host sets macroHeightBlendLinearCertified only for certified normalized
R8/RGBA8 repeat linear/trilinear height sampling; actual max extent
16384. Nonzero contrast on VT and missing active-slot relief are refused.
Paint-only blend, detile, rotation and UV scale supported on qualified
near charts. World-Y combined relief over selected plane: require
normal.y>0.99, finite chart/boundary envelope and strict monotonicity
rise > 1.1 * L * length(toward.xz). Bracket unique positive root,
18 bisections, conservative farther endpoint. Unsupported/nonmonotone
or incomplete rays keep ordinary depth. Single-chart exact quadratic
solver and grain route remain. Base never traces; main/native/candidate
share field/projection and certify only a complete actual hit. No
normal slope duplication. Nonmonotone nearest-root search, VT continuity,
composite grains, displaced residual, host/importer/scratch owner and
real GPU acceptance remain pending. See stage 6c3b handoff.

## Stage 6c4a — pinned MACRO dependency and anchored terrain composite

Merge MACRO source 4fa5bd81 into isolated terrain integration (two-parent
3d5c8081). Do not modify the source agent's branch. Terrain custom replay
adapts to canonical automatic FP32 scratch; explicit FP16 remains,
actual sample format retained in frame lease and verified against
replay context. Native centre FP32, main HDR FP16. Checked native
pipeline and draw encoding before recording. Earlier opt-in registration
uses the same AIVERSE_MACRO_LOCAL_TILES environment flag; no separate
scratch owner or default activation. Complete-scene blockers retained.

Composite Macro3 slots reuse the canonical anchored-grain union over
signed height substrate; stable world X/Z grain lattice separate from
actual periodic height UV. U6 112-byte record unchanged: composite tag
pigment.z=1, pigment.w blend extent, detail.xy logical size, detail.zw
UV slopes; keys.w array layer. U5 retains appearance. Recover the exact
continuous record for unsupported composite charts. Flat neutral single
near material only for anchored grains; mixed/detiled/scaled charts
retain existing bounded continuous field. Use the same height cap, keep
complete substrate on bounded grain refusal, rotate mapped normal only
on real grain hit. Existing resource/budget/ownership contracts.
Displaced-base residual relief, general slopes, nonmonotone and VT
contrast continuity remain pending. See stage 6c4a handoff. Native
compile/CTest/Metal/Vulkan acceptance NOT RUN.

## Stage 6c4b — exact displaced-base residual

Use certifyTerrainDisplacementResidual once per immutable displacement
asset publication. Require same explicit NormalHeight source, dimensions,
physical amplitude and every actual level-zero red byte matching the
canonical signed bake; retain exact asset and relief leases. Pass proof
to prepareGeometryClipmapDisplacement (optional; uncertified unchanged).
The existing R32F atlas optionally retains ONE extra original finest
height slice (plan.count), charged to the same budget/fence/slot.
No new mesh or texture slot; ordinary displaced fallback if unavailable.
GeometryClipmapMacroResidualShaders.h uses the canonical periodic
height anchor and unchanged vertex/clip position. Interpolate original
Y and grid; subtract actual displacement D and affine gradD in the
bounded ray equation fade*strength*H - fade*D - (riseBase+fade*gradD*d)*t.
No second full height addition. U0 mask.w=original slice, U6 pigment.z=2,
pigment.w=strength, shape.w=pin width. Finest regular fully pinned
same-word cell, single explicit slot/no detile, actual UV rotation and
scale, both normals y>0.6 and finite front/monotonicity/triangle/control
clearance guards. Up to 18 bisections, positive complete hit only;
negative/incomplete preserves existing depth. Exact proof and atlas
lease in all phases, base ordinary displaced depth. CPU oracle reuses
MacroCombinedReliefRay. Both original parents merged including MACRO
16B2 at a09fd260. Host certificate/importer, mixed/detiled/composite
residual, arbitrary slope/multi-root, receiver parity and real GPU QA
pending. See stage 6c4b handoff.

## Stage 6c5a — stable grain identity and local pigment

Use splitTerrainMacroGrainAxis for integer-cm chart delta divided by
the exact binary32 cell width; mathematical floor modulo 2^32 and
local phase [0,1) in cell units. Do not reconstruct a large global
float grain coordinate. U6 terrain-only prefix remains 3584 bytes,
append 32 x 16-byte chart records at offset 3584 (total 4096 bytes).
Pack actual origin for grain-only and promoted composite slots.
Use geometryClipmapMacroDetailShaderSource as the final analytical
terrain shader builder; lower-level builders are staging sources.
Canonical grain body uses local lattice and unsigned origin+local
cell for hashing, unchanged height anchor and geometry. Preserve
actual immutable U6 in all phases and refuse collapsed local
position offsets. Reuse macroGrainAlbedo on actual complete grain
hits in Main/Candidate with existing chart-colour and raw PBR base
before chart refinement. U5 owns appearance controls, U6 owns actual
grain seed/cell/local metric/footprint. No double chart refinement
or new pigment algorithm; general model MACRO ABI unchanged.
Coarse U5 chart precision fade, mixed/steep composite limitations
and camera-local raster/depth precision remain. Canonical hash
period is 2^32 cells. Isolated split C++20 and source checks PASS;
full native/Metal acceptance NOT RUN. See stage 6c5a handoff.

## Stage 6c5b — bounded nonmonotone and exact mixed residual

Retain the strict monotone path. MacroBoundedReliefSearch and its shared
GLSL/MSL helper traverse a complete certified positive-ray envelope
right-first, with endpoint Lipschitz exclusion, 24 pending intervals
and 128 visits. Require a positive witness and bounded rightmost root
envelope; clipped, invalid or incomplete results keep ordinary depth.
A negative initial residual is not a miss for a nonmonotone field.

For the displaced residual, require both participating explicit-height
slots to certify the actual level-zero red bytes and physical amplitude.
Reconstruct UNORM8 from normalized RG16 before periodic bilinear
filtering; certificate requires at most one RG16 code error per texel
so existing two-code slope headroom covers recovered edges. Reuse
canonical four detile taps, rotation/scale and height-contrast blend.
Subtract the actual interpolated displacement and affine gradient,
never add full displacement again. Preserve exact original slice,
proof/lease, finest regular pinned same-word triangle, control clearance,
native/replay and base depth rules. No new resource or ABI.
Direct combined height contrast retains its existing source certificate;
VT combined height contrast, arbitrary slopes, residual composite grains,
automatic importer/proof publication and full GPU acceptance pending.
Isolated exact C++20 headers: 100000 analytic-oracle cases PASS
(88549 hit, 9208 miss, 2243 safe incomplete). Canonical source adapter
checks and 3840 binary32 red-recovery cases PASS. Repository native
CTest, shaders, hardware, visual/performance and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c5b.md`.

## Stage 6c6a — imported terrain MACRO asset publication

Use TerrainControlMacroAssetImport.h at the asset/worker barrier:
buildTerrainMacroImport consumes the exact immutable original PBR
publication, terrain palette and decoded source records tied to that
generation and its resolved layers. Preserve authored metric; require
actual explicit height source match, canonical linear normal pixels,
complete certified red mip chain for displacement. Canonical normal/
height bake and padded relief budget; per-slot refusal retains other
materials and ordinary PBR. Never infer displacement strength.

At render-owner asset commit, publishTerrainMacroAssets validates
live array dimensions/layers/mips/format and exact plan/source evidence.
TerrainMacroReliefPool owns only optional signed relief arrays under
the shared Device ledger; reuse exact immutable palette, evict only
completed/unretained slots, quarantine failed partial transfers.
Compose original asset markUsed with exact relief fence, retain original
base/VT owners. Rebind displacement to the enriched publication and
certify residual source once at commit. Keep asset lease; never rebake,
upload signed array or scan proof per frame. Explicit pool shutdown
after all view/material leases and GPU work are released.

prepareGeometryClipmapImportedView consumes the asset publication and
existing atlas/phase owners, prepares optional displacement/canonical
geometry and reuses an exact unchanged previous view. Optional failure
keeps ordinary geometry when healthy. drawTerraWeaveImportedClipmapDiagnostic
delegates to the existing sparse masked ownership barrier, not default
production activation. Actual host decoded-source loader and production
switch, VT continuity and receiver/pass parity remain pending.
Exact isolated C++20 pool/validator bodies with test doubles:
46080 mip, 18432 normal and 1000 lifecycle scenarios PASS. 13 source
contract checks PASS. Repository/native GPU and catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6a.md`.

## Stage 6c6b — stable MACRO height source with VT color/normal

VT gutters alone do not certify a continuous streamed height field:
different resident mips/parent fallback may disagree across pages.
TerrainControlPbrAssets::macroStableDirectHeightMask is an immutable
per-slot policy (default zero for legacy materials). Apply only with
the actual owner's linear/repeat certificate and normalized live
R8/RGBA8 direct array extent <=16384. Reuse shared
terrainControlMacroBlendExtent for the existing U6 slope contract.
Imported MACRO plans default stableHeightBlend=true, can opt out;
choose planned relief slots independent of optional allocation success
or view detail cap. Original asset mappings are not mutated.
Use existing U3 height layer -1; keep color/normal VT bindings, U3
640 bytes and U6 4096 bytes. No extra texture, resource or owner.
Combined nonzero height contrast reads both ACTUAL direct height
sentinels from the bound U3 (direct shader uses true); require both
slope certificates. Naturally direct VT height also works. Retain
same tex5 explicit gradients at the final hit. Actual virtual height
fields remain refused for contrast rays until continuity is proven.
Guarantee concerns residency independence at fixed UV/gradients,
not invariant mip choice across cameras or raster sampling rates.
Feedback session identity includes exact logical routes and stable
mask; retire stale session before changing routes. Skip inactive
channels in canonical 48-entry cycle without dropping active
overlay/tap/mip selections or advancing on refused capture.
Exact isolated C++20 routing/metadata and scheduler tests PASS:
10000 masks, 11560000 slot pairs, 60000 identities, 46092 metadata,
1152 schedule cases and 336 cycles. All 32 final relief source
variants PASS. Full native/visual/performance/catalog NOT RUN.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c6b.md`.


## Stage 6c7a — explicit material/surface receiver diagnostic

Use GeometryClipmapGpuRenderer::prepareReceivers before suppressing terrain
tiles. GeometryClipmapReceiverShaders.h derives ordinary linear dielectric
base/metallic and signed world normal/roughness RGBA16F outputs from the exact
PBR material prefix and vertex source. Same mask/seam ranges and displacement
atlas; no additional geometry or target owner. Existing Renderer3D custom
receiver callbacks are opt-in. Admit explicit Virtual or immutable direct
routes; refuse Auto with a VT lease, pending pipelines or incompatible post
pass scope. Set opaqueSunAndReceiversOnly and receiverPost only when the host
certifies the actual post object and absence of other required passes. Native
analytical MACRO depth is excluded. No production activation; full repository,
native GPU and catalog QA NOT RUN. See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7a.md`.


## Stage 6c7b — checked spot caster and planar mirror colour

Explicit auxiliary-only diagnostic scope adds the existing spot depth and
planar mirror colour callbacks. Same immutable terrain window/mask and
materials, pass-specific matrices, checked encoding on Metal/Vulkan, no
second geometry/target owner. Spot failure disables that shadow for the
frame; mirror failure suppresses its publication. No local-light receiver,
water/probe/RT/motion or analytical fragment-depth parity. Host certifies
exact post and scene scope. See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7b.md`; full native QA NOT RUN.


## Stage 6c7c — static terrain camera reprojection

Use the explicit opaqueSunAndStaticTemporalOnly diagnostic scope with the
exact canonical HDR PRISMA post owner. Checked ordinary direct PBR geometry
uses existing scene-depth camera motion. Exact weak resource identities and
bounded CPU mask/coverage/origin words reset only the affected viewport on
changes, incomplete encoding or departure. Rebuilt equal masks are stable;
ring snap, rebase or height/material change conservatively reseed history.
No strong previous GPU lease, no new velocity texture, no fake motion.
VT, external temporal owners, analytic depth and other passes are excluded.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7c.md`; full CTest/native QA NOT RUN.


## Stage 6c7d — ordinary terrain local-light receiving

Use explicit opaqueSunAndLocalLightsOnly with compatible canonical PRISMA
or no post, optional existing spot caster and planar mirror. The existing
LightSystem supplies current-view light map/static grid and exact LightU
(1328 bytes); U6 and texture 7/8 or 13/14 are reserved for this ordinary PBR
route. All 16 source variants preserve direct/VT/far/MACRO appearance,
regular/seam geometry and normal sampling. Diffuse/specular, cloud shadows
and existing ambient visibility evaluate before fog; spot receiving is the
canonical projected light map, not a new exact dynamic shadow implementation.
Checked preflight refuses unstable Auto VT and unsupported resource capacity.
No independent Luma/temporal/RT owner or analytic MACRO replay is admitted.
No extra geometry or light-map owner, no production default change.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7d.md`; full CTest/native QA NOT RUN.


## Stage 6c7e — checked LumaWeave HDR receiver group

Use explicit opaqueSunAndLumaReceiversOnly with receiverPost and the actual
published lumaOccluderRevision. The host certifies the matching terrain
occluder BVH, begins the nonzero view token and publishes Luma inputs before
terrain submission. Fixed High/Ultra/Exact PBR tier; no legacy point/spot
lights or static grid. Checked colour, material and surface share the exact
ordinary lattice/seam/material route; all three must succeed for Luma
composition. Refuse missing targets, wrong view/post, stale revision, diffuse
substitution and prior output. Strict Luma history is invalidated every
frame and on departure (pending fences remain owned). No analytic-depth,
indirect GI, automatic BVH generation or production activation.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7e.md`; full CTest/native QA NOT RUN.


## Stage 6c7f — bounded Clipmap visibility BVH extraction

Use extractGeometryClipmapMaskedOccluders with the exact current height cache,
masked plan and presentation origin. It extracts every selected regular block
and replacement seam (including off-camera casters), with exact tile-area
and count checks. Displaced R32F heights use the existing immutable physical
offset array; undisplaced nonzero spatial morph is refused until native
precision parity is proven. Build the combined visibility-only packet with
buildGeometryClipmapLumaOccluders, supplying a complete host-certified remaining
scene roster, tagged fallback heightfield tiles and the same origin. Only
suppressed fallback heightfield casters are removed; protected and other
casters must remain. The existing 8192-triangle Luma BVH limit applies to
the entire packet; no partial success or new GPU geometry owner.
Publish a fresh nonzero monotonically increasing geometry revision with
LumaWeavePostProcess::publishFreshCheckedGeometry after beginView and source
publication, then use the exact same mask in the checked receiver route.
A freshly published replacement BVH is permanently checked-only until a
newer ordinary BVH is successfully published. Failed registration, missing
receiver completion or departure suppress Luma composition; the host can
restore fallback lighting by publishing a newer matching fallback BVH. No automatic host transaction, indirect albedo,
whole-ring extraction, hardware RT or production activation yet.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7f.md; repository CTest/native QA NOT RUN.

## Stage 6c7g — masked-route Luma BVH transaction

For automatic BVH publication within the explicit diagnostic route, use
`scope.opaqueSunAndLumaReceiversOnly`, the exact `scope.receiverPost`, a fresh
`scope.lumaOccluderRevision` and `scope.automaticLuma` containing the typed
Luma post, the actual prepared height pages, complete scene caster roster,
explicit scene token and triangle cap. Begin the Luma view, publish sources
and settle earlier GPU work first. The same sparse/masked/imported helper
now plans coverage, checks terrain suppression, prewarms actual draw resources,
builds/publishes the bounded caster BVH from that exact immutable mask, checks
the published revision again, registers checked receiver draws, and only then
suppresses fallback ground. No second plan, callback-owned roster or terrain
owner. Failed publication keeps fallback; after publication any later refusal
withholds Luma using the existing checked-only protection. Restore a fresh
matching ordinary BVH before ordinary Luma lighting. Legacy manual publication
remains unchanged; whole-ring automatic publication is refused. Host completeness,
8192-triangle cap, nonzero undisplaced morph, native acceptance, analytic
MACRO, indirect GI, paged BVH and production default routing remain unresolved.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7g.md`.

## Stage 6c7h1 — expanded paged Luma caster packet

An explicit host-owned GiGpuPagedCasterPacket in scope.automaticLuma.paged
allows a live triangle cap up to 65536 (set maxTriangles explicitly).
The legacy flat route and other GI consumers retain 8192; individual BLAS
are still bounded by 8192. The actual selected mask plus filtered scene
caster stream is divided into stable ordered 2048-triangle CPU pages.
Unchanged exact input pages share their source/BLAS and arena addresses;
no hash certificate. Changed pages are prepared transactionally using the
existing GiGpuChunkBvhCache/GiGpuPagedBvhArena, validated, and committed only
after the existing Luma producer accepts the complete GPU upload. Refusal
keeps the previous CPU cache and Luma checked ownership. No shader ABI change.
This is a larger bounded paged CPU packet, NOT GPU sparse uploads or unlimited
world streaming: Luma still uploads complete buffers and native timing is
unverified. WorldScene automatic caster extraction and ownership certification
remain separate work. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7h1.md.

## Stage 6c7h2 — actual WorldScene and fallback caster source

Opt in to retained CPU geometry before streaming: WorldScene manifest
`retainLumaCasterGeometry: true`, TerrainMutationCoordinator
`setLumaCasterGeometryRetention(true)` before any resident publication.
Use the existing model upload geometry-retention path (no new terrain mesh,
opaque decoded textures still release). Disable Renderer3D model LOD for
this exact rigid base-model diagnostic. Bind
`scope.automaticLuma->additionalCasters = makeTerraWeaveWorldLumaCasterSource(...)`
from TerraWeaveLumaWorldCasters.h. It enumerates the real resident WorldScene
models and current visual runtime fallback models, not collision proxies;
uses the exact draw transform/origin, requires the authored-ground suppression
roster to match runtime replacements, and skips the actual masked fallback
tiles before packing. Fixed duplicate-ground detection now uses the real
terrain-model presence even without forest/Horizon. The host-provided caster
roster must exclude these automatically collected owners and still cover all
other casters (vegetation, buildings, caves, dynamic ECS etc.). Both rosters
charge the same bounded budget. Unsupported skin/morph/alpha/graph/MACRO depth,
missing CPU geometry, mismatched origin or owner selection refuse publication.
Opt-in only; CPU retention and collection cost must be measured, native GPU
acceptance not run. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7h2.md.

## Stage 6c7i1 — transactional sparse GPU caster upload

The explicit expanded paged Luma route now uses LumaWeavePagedGeometryUpload:
two grow-only, bounded storage-buffer pairs owned by the existing producer,
per-slot real submission fences, exact byte comparisons, and the canonical
GiGpuSparsePatch planner. An identical active packet writes zero bytes. A
changed packet writes only differing ranges relative to the fenced inactive
slot; cold/growing/dirty slots or fragmented deltas use full active-range
copies. Checked storage uploads must all succeed before switching the active
pair; a failed prefix dirties/quarantines only the inactive slot. Both compute
bindings use the accepted pair. No shader ABI change. Legacy flat uploads are
unchanged. This trades an additional bounded replica (up to approximately
20.4 MiB total expanded buffer capacity, plus the small legacy pair) for
transactional safety; the CPU comparison and slot warmup cost remain. See
`docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7i1.md`.

## Stage 6c7i2 — exact selected portable STRATA caster source

GeometryScene can explicitly retain original CPU model data using
`retainLumaCasterGeometry: true` before load. For this diagnostic, use
`setRuntimeOptions(false,false,false,cache)`, disable Renderer3D model LOD,
and use fully resident portable STRATA (no streamed/disk/compacted index
route or GPU-only selection). The retained path keeps contiguous merge but
turns off compacted index submission; the old default is unchanged.
`GeometryScene::drawWithLumaRigidCasters` registers its normal draw exactly
once and atomically appends the complete ordinary/portable rigid caster
roster. Call before terrain publication; pass the resulting roster as part
of the other Luma casters only if collection succeeded. Actual final alias
index ranges, including merged clusters and shared alias reuse, resolve
against the exact retained source indices/vertices; no re-selection or
LOD0 substitution. False means no new caster roster, but draw is already
registered; do not draw a second time. Partial/streamed/compacted/GPU-only
STRATA and missing retained source fail closed. No new GPU owner.
See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7i2.md`.

## Stage 6c7j1 — selected streamed/compacted STRATA caster capture

An optional bounded PortableCpuIndexCapture on prepareModel copies the actual
selected CPU index ranges at the same alias preparation barrier. It maps
streamed GPU page spans back to the selected source cluster, supports merged
ranges, and reads compacted bytes from the existing compressed index store.
Compacted capture verifies reuse by exact gathered bytes, not only a hash;
streamed archive reads are compared with retained CPU data when present.
Disk-streamed capture still requires retained CPU indices; no blocking IO or
readback. Receipts match alias, transform, buffer identities, source revision
and preparation/residency epoch. GeometryScene uses the actual per-instance
alias for capture (no hash-only shared-alias reuse) and keeps compacted STRATA
available. Budget or missing source invalidates the capture, not the normal
draw. GPU-only selection, partial sources, and arbitrary dynamic draws remain
outside this route. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7j1.md.

## Stage 6c7j2 — dynamic rigid ModelDraw / ECS caster capture

Use LumaModelDrawCasterSource.h captureLumaRigidModelDraws to wrap the actual
submission of additional rigid model owners before the masked terrain
publication. It chains/restores the existing Renderer3D ModelPacketTap and
copies current posed rigid node and instance transforms, live material
selection, material/node filters and view-layer admission synchronously.
EcsLumaModelRender.h exposes drawEcsStaticModelsWithLumaCasters using the
existing universal hierarchy-derived ECS ModelDraw path. Retain the source
CPU geometry before upload. The host must not duplicate owners already in
WorldScene/terrain/GeometryScene rosters, and must certify the combined
caster domain. Collection refusal leaves the output unchanged, but ordinary
submission already happened exactly once. Auto LOD with a live chain,
GPU-selected indices, vertex overrides, skin/morph, nonordinary coverage
and unsupported material techniques still refuse. No new ECS component or
GPU mesh; GPU-driven selection remains a separate publication problem.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7j2.md.

## Stage 6c7k1 — retained CPU pose casters (skin + morph)

`captureLumaModelDraws` / `appendLumaModelDrawCasters` extend the existing
synchronous ModelDraw source to retained current CPU node matrices and
morph weights. Shared ModelCpuPosePrimitive implements sparse morph before
normalized skin rows and instance transform, using the same joint matrix
operation as Animation::paletteMatrices and the offline GI model source.
Active morphs require matching uploaded texture identity/range and retained
position deltas, including exact index-only aliases. Invalid palette, pose,
weight, range or missing retained data refuses the entire caster append.
The original strict rigid API is unchanged. No new GPU mesh or ECS state.
GPU-only vertex overrides, baked-only poses and GPU-authored selection still
refuse; automatic LOD chains still require an actual selected range. CPU
shader-equivalent math is not evidence of native bit/pixel parity. See
`docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k1.md`.

## Stage 6c7k2 — GPU-only rigid override caster candidate

GiGpuCasterRefitTopology / GiGpuCasterRefitMetal provide a bounded native
candidate builder using the exact current ModelDraw vertexOverride and source
index buffer (dedicated Metal rigid draws). A CPU prefix of ordinary/terrain
triangles can share the same 64B triangle and 48B node ABI. Compute expands
actual 60B vertex positions, records invalid index/nonfinite GPU data in a
status word, and refits deterministic fixed topology bottom-up via separate
ordered encoders. Caller supplies fenced inactive storage and pipeline handles;
no extra GPU geometry owner or readback. The receipt certifies encoding only,
NOT execution or status=0. This candidate is not yet a checked Luma publication:
the status-aware live consumer and native Metal evidence are still required.
GPU-only skinning/baked deformation, Vulkan and frustum-culled GPU STRATA
commands remain unintegrated. The main-view GPU STRATA cut alone is not a
complete offscreen shadow caster roster. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k2.md.


## Stage 6c7k3 — checked same-submission GPU caster publication

Metal-only explicit checked receiver route: supply disjoint, complete,
already rebased GPU override ranges in GeometryClipmapLumaPublicationRequest
(gpuCasters, gpuCastersDisjoint). Reserve their triangles from the SAME
whole-scene budget; no CPU paged cache simultaneously. The existing Luma
two-slot owner provides inactive triangle/node/status buffers, preserves
the active packet on refusal, fences failed writes and invalidates the CPU
sparse mirror. Source streams must remain immutable through submission.
Expansion sets an error bit; root refit sets the complete bit. The separate
PBR shader variant checks the exact complete word before any BVH ray read
and emits zero RGBA on invalid/partial status. No diffuse substitution or
temporal/confirmed-history reuse. Frame/fence/scene/revision must match the
publication. Same-frame composition is GPU-gated; the CPU records
gpuCasterCompositionEncoded separately from composited success. Optional
asynchronous four-byte status readback reports completion/status, with
unknown status on readback refusal; a fence alone is NOT geometry success.
No GPU mesh owner, vertex/index readback, production activation, Vulkan,
GPU-only skin/STRATA selection, analytical MACRO or indirect GI parity.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k3.md; repository build, CTest and native Metal NOT RUN.


## Stage 6c7k4a — GPU complete STRATA caster frontier
Explicit Metal-only one-rigid-primitive diagnostic. The existing GPU selector
disables frustum culling and temporal hysteresis, uses checked transfers and
dedicated fenced range/counter/prefix slots. Actual staged metadata identity,
shared pooled VB/IB, primitive range, source revisions, current scene and GPU
fence are checked. The GPU scan refuses invalid/overflow/mismatched ranges and
reserves no more than the caller's fixed triangle budget. Parallel expansion
reads actual pooled indices and positions with the original baseVertex,
validates indices and finite positions, initializes all reserved slots (unused
slots are degenerate padding), and ORs the shared error word. No CPU selection
or vertex/index readback; no duplicate GPU mesh. This stage encodes a candidate
only; it does not mark status complete, refit or publish the STRATA ranges
inside live Luma. Next stage must combine exact CPU/override/STRATA reserves
and fence-owned status in the existing Luma producer. Off-camera per-primitive
coverage, not certified whole-scene ownership or main-raster LOD equality.
No Vulkan/native parity, skin, indirect GI or production activation.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k4a.md; CTest/native QA NOT RUN.


## Stage 6c7k4b — combined checked GPU caster BVH
The STRATA complete-frontier receipt exports a generic GiGpuClusterCasterBatch
with the same current selection buffers, source/owner/frame/fence/scene/revision
validation and reserved triangle count. Luma has no direct STRATA link
dependency. The explicit checked masked request accepts gpuClusters alongside
gpuCasters and the real CPU terrain/other caster prefix. All reserves share
one bounded 65536-triangle capacity; duplicate selection receipts, cross-source
scratch/destination aliases and stale source publications refuse before writes.
The existing two Luma slots and producer-owned fixed scan/expand/refit pipelines
encode one status reset, CPU prefix, all override and cluster expansions, then
one bottom-up refit; only the last root writes the complete bit. GPU-only
empty subtrees (coincident/degenerate padding) use inverted bounds and the
shared Metal ray query skips them, preventing world-origin box inflation.
The same status-gated PBR and no-history rules from 6c7k3 apply. No CPU selected
index readback, extra mesh or GPU BVH owner. Host must provide the complete,
disjoint, rebased roster, exact source generations and reserve limits.
No automatic whole-scene enumeration, GPU skin, streamed GPU STRATA residency,
Vulkan, analytic MACRO, indirect GI or native parity yet.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k4b.md; CTest/native QA NOT RUN.


## Stage 6c7k5a — checked RtDeform software visibility caster adapter
Explicit Metal-only RtDeformPurpose::CheckedVisibility does not require hardware
RT. Same deformation kernel (morph first, then skin or baked rows); CPU checks
all parameter/texture/source spans, Metal validates per-vertex palette slots
and final positions and ORs the shared candidate error word. One grow-only
model-relative scratch pose in the existing RtDeform owner, consumed immediately
by the existing indexed GPU triangle expansion. Dedicated ModelDraw sources,
including VIVID override plus skin, capture current actual pose, material/filter
and index inputs, with exact frame/fence/scene/revision admission. No CPU vertex
readback, new animation kernel, LOD re-selection or second mesh. This stage is
standalone: host supplies the private inactive candidate status/triangle
buffers and explicit idle lifetime; it does not mark the candidate complete or
publish into Luma. Next stage wires these primitive batches into the existing
mixed BVH publication/refit. Automatic LOD, pooled posed sources, unsupported
materials, concurrent hardware RT, Vulkan, native parity and production remain
unadmitted. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k5a.md; build/CTest/native GPU NOT RUN.


## Stage 6c7k5b — mixed checked deformed caster publication
The RtDeform source adapter exports a sealed GiGpuDeformedCasterBatch, with
immutable actual draw inputs, capture identity, exact device/frame/fence/
scene/revision and source generation checks. Borrow one explicit checked
RtDeform owner for the entire candidate; its scratch and parameter buffers
are checked against every source and inactive BVH destination. The mixed
packet accepts CPU prefix, override, cluster and deformed casters in one
65536-triangle budget, with at most 1024 posed primitives and 1048576
dispatched posed vertices per packet. Duplicate copied captures and multiple
deformation owners refuse. Deform -> immediate indexed expansion repeats
before the one shared root refit and status-gated PBR pass. No vertex/index
readback, new mesh, second animation kernel or hard RtDeform link dependency
in header-only Luma users. Optional captureLumaRtDeformCasters wraps the
explicit disjoint ModelDraw owners once. Host must keep source/owner resources
alive and release RtDeform only after actual GPU completion. No automatic
whole-scene ownership enumeration, Vulkan, pooled posed sources/auto LOD,
analytic MACRO, indirect GI or production switch. Native QA pending.
See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k5b.md.


## Stage 6c7k6a — Vulkan pooled STRATA GPU caster path
Explicit checked Metal/Vulkan cluster frontier and existing mixed BVH owner.
Vulkan uses a four-buffer no-frustum/no-history/no-indirect specialization
of the existing STRATA traversal, then six-buffer scan/expand and shared
logical BVH topology refit. Requires six storage descriptors, 128-byte
push constants, checked storage transfers and existing pooled geometry.
No extra vertex/index owner or geometry readback. The Vulkan PBR layout
retains four storage buffers: after root refit, ordered checked GPU copy
mirrors the status word into meta.x of one reserved physical tail node;
logical node count excludes this record. The PBR variant accepts only the
exact complete word before any ray read, rejects inverted empty subtrees
and keeps prior history disabled. Failed status copy/encode quarantines
the inactive slot. Dedicated override and deformed ranges remain refused
on Vulkan (current raster/storage contracts differ). No automatic scene
enumeration, production activation or native parity claim. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6a.md.


## Stage 6c7k6b — Vulkan checked dedicated software-deformed casters
Vulkan can explicitly bind immutable Vertex/Index/Storage sources through
the readonly geometry descriptor path (trusted readonly shader declaration,
not an arbitrary writable storage binding), with storage usage and actual
maxStorageBufferRange checks. Existing setComputeBuffer still refuses
dedicated geometry. The RtDeform GLSL specialization removes the hardware RT
buffer-address extension/lookup, uses existing four TextureResources
buffers (pose, params, original source, status), and validates GPU joint
slots before reads and final positions. The same indexed expansion GLSL
reads the original IB and the existing reusable scratch pose, then uses
the existing mixed BVH, status-tail copy, PBR gate and GPU fence. Actual
dedicated raster skin, morph, baked and copy-mode primitives are admitted;
raw Vulkan ModelDraw.vertexOverride (including VIVID) remains refused
because Renderer3D rejects that route. No new mesh, CPU geometry readback,
hardware RT requirement or descriptor ABI. Pooled posed/automatic LOD,
whole-scene enumeration and native parity remain unverified. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6b.md.


## Stage 6c7k6c — Vulkan dedicated GPU vertex override and VIVID
The same explicit modelVertexOverrideGpuReady gate now controls Renderer3D,
the raw indexed caster adapter, the RtDeform adapter and VIVID attachment.
Vulkan checks an immutable Storage vertex stream (existing vertex+storage
usage), typed original Index/Storage source, model-relative extents, same
device/submission and actual buffer sizes. Static/baked/pooled/independent
GPU indexed overrides remain refused. Existing raster uses the same override
handle for model passes, no new geometry owner or pose stream duplication.
VIVID uses the original CSR morph and 60B packing GLSL bodies with a Vulkan
push-constant specialization; immutable checked Vulkan weights and checked
dispatches do not mark a refused output fresh. Per-actor outputs, sharing
and current-frame attachment remain unchanged. Opt-in writesVertexInput
barrier orders previous graphics vertex/index reads before a reused stream
is overwritten. Raw override and skin-after-override now enter the same
Vulkan checked BVH and status-gated Luma. No automatic scene enumeration,
pooled deformed streams, unsupported materials, native pixel/shadow parity
or production activation. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k6c.md.


## Stage 6c7k7a — automatic disjoint ModelDraw caster routing
Frame-scoped LumaMixedCasterRoster consumes the real pre-cull ModelDraw
tap once, chooses exactly one retained CPU / raw GPU override / checked
RtDeform source route, and never retries a refused GPU input as bind pose.
One global bounded triangle/work budget; exact Model::order, view policy,
frame/fence/scene/revision, origin and owner admission. Existing taps
remain chained and raster still submits on refusal. Explicit complete CPU
and STRATA cluster owner appenders preserve terrain fallback tags and
reject duplicate cluster selection receipts. Sealing still requires host
certification of complete disjoint external owners. The optional checked
mask request binds the sealed spans and verifies source identity and
current submission before publication. No independent scene traversal or
GPU BVH owner. GeometryScene's actual GPU-selected route, world owner
enumeration, non-ModelDraw casters and production activation remain next
steps. See docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k7a.md; native tests NOT RUN.

### Stage 6c7k7b — explicit GeometryScene mixed owner

`GeometryScene::drawWithLumaMixedCasters(renderer, roster, origin)` captures the actual once-submitted, visible-layer rigid and selected portable/streamed/compacted STRATA sources. The scene must retain CPU caster geometry, with automatic model LOD, HLOD, legacy geometry substitution, surface proxies and inset disabled. Partial material sources refuse. GPU-indexed Vulkan raster selections enqueue exact accepted source/primitive/world/instance descriptors; after ordinary scene submission, the existing STRATA selector dispatches complete off-camera caster frontiers (no frustum or temporal selection), conservatively reserving all logical archived triangles. The roster charges CPU, GPU and other owners together and rejects duplicate named owners, stale policy/origin, unsupported data or incomplete preparation. Scene/model/selector resources must stay alive and immutable through checked publication and submitted GPU work. An exhausted shared selector or reserve refuses publication; it is not a new raster fallback. The path is diagnostic/explicit, not a production switch; later draws/views sharing selector slots need budget validation. WorldScene/TerraWeave masked owner integration and whole-world/native acceptance remain pending.

### Stage 6c7k7c — WorldScene and mask-bound terrain owner

Call `drawTerraWeaveWorldWithLumaMixedCasters(world, terrain, renderer, originCell, originCellSize, roster, otherOwnersComplete, allowCertifiedSurfaceGroup)` instead of ordinary `WorldScene::draw` for this explicit route. Actual authored chunk ModelDraws enter the roster during their normal submission; no duplicate world enumeration. The world replacement cells must exactly match the runtime residents. A single named, borrowed masked CPU owner is registered before `seal(true)`; the host separately certifies all vegetation/Horizon, grass, water, Caverns, buildings, and other custom/dynamic providers. Do not wrap the same world draw in the generic tap or mix legacy `additionalCasters` with a sealed mixed roster. Bind the roster to the existing masked Luma request; after actual mask certification, only unsuppressed current visual patch triangles are collected through the same filter as fallback rendering, with tags only for replaceable regular heightfields. Both the original roster remaining budget and the actual mask residual budget apply; sealed spans remain immutable. Current scene/renderer, rebase, soil/surface epoch and visual publication identity (including adaptive same-soil changes), authored residency/replacement generation and exact cell roster are rechecked. Refusal preserves ordinary raster submission and blocks incomplete Luma publication. No new scene/BVH owner, no production activation; full host integration and native verification remain pending.

### Stage 6c7k7d1 — explicit mixed scene host transaction

`engine/world/TerraWeaveMixedLumaScene.h` exposes
`drawTerraWeaveMixedLumaScene` as a synchronous opt-in replacement for the
normal world, GeometryScene, external owner and runtime terrain submissions.
Pass the existing active renderer/post, prepared sparse clipmap view, pages,
exact world cell origin, scene/revision, one triangle budget and immutable
named owners. Each owner selects ModelDraw capture, an explicit receipt
append, or certified non-caster. `makeEcsStaticModelLumaOwner` borrows the
existing universal ECS presentation traversal and uses the transaction
rebase. The named plan is bounded (64 owners including world/terrain/
optional GeometryScene) and rejects malformed/duplicate identities before
any draw; submitted=false means the caller may use its normal route.
Valid plans submit each ordinary owner once even on diagnostic refusal.
The mandatory pure host certificate covers embedded/absent providers,
GeometryScene lifetime and complete disjoint source coverage; each named
owner also supplies a current-generation proof. The roster rechecks it at
seal, bind and publication (including after mask collection). The same
existing sparse masked bridge alone publishes/registers/suppresses terrain.
False rosterBound or terrain Fallback is not a GPU execution result;
rosterBound only reports CPU binding. No extra scene, traversal, mesh, BVH
or implicit production activation. Other vegetation/Horizon, Caverns,
grass, water, building and custom casters still need real disjoint receipts
or valid non-caster proof; no automatic whole-world parity. Real combined
portable/GPU GeometryScene, ECS/WorldScene/terrain and cross-view selector
acceptance remains pending. Build, CTest, catalog and native QA NOT RUN.

### Stage 6c7k7d2a — native mixed-scene integration fixture and preflight

The explicit host now refuses diagnostic collection before consuming shared
selector/caster work if the active post cannot publish the fresh exact
revision, the real height owner or stamp differs, or the prepared stable PBR
material does not match the same observer/rebase. Ordinary draw submission
is preserved. Existing publication-time gates remain authoritative.

Added the opt-in driver-backed CTest
`terraweave_mixed_luma_scene_vulkan` (Vulkan + STRATA build). It loads two
real hashed WorldScene chunks, two real prepared STRATA instances including
one outside the camera, a hierarchy-derived ECS model, and two resident
runtime terrain patches, with a nonzero common rebase. Separate portable
and GPU STRATA configurations exercise the actual mixed host, exact mask,
checked HDR receiver passes and native Luma completion. Rejected proof,
mid-submission stale owner, insufficient shared budget and insufficient
mask residual cases assert once-only ordinary submission; the later-view
stress uses the existing GeometryScene selector in the same RHI frame.
The test-only parity gate is not a production certificate. Use
`--require-device` for a no-skip native acceptance run. This source is
authored, NOT compiled or executed here. No pixel parity, real LENS
scheduler integration, Metal execution, or native acceptance claim.

### Stage 6c7k7d2b — checked view demand and early refusal

The mixed host declares an explicit checked-only Luma demand before capture.
Even if the mask, owner proof, budget or GPU preflight refuses before a new
BVH is published, the current view cannot composite an old ordinary BVH
or confirmed direct history. A demand is exact to the requested geometry
revision, idempotent for the same revision, sticky-invalid on conflicting
or zero revisions, and reset at beginView/resolve/shutdown. Legacy callers
which never declare the demand retain their ordinary route.
The host also refuses pending terrain or uncertified surface groups before
mixed capture. Ordinary raster registration remains unchanged. The native
combined fixture now renders the very first refused view with a previous
ordinary geometry packet already published; it requires no direct composite,
dispatch or history reuse, followed by a fresh successful checked view.
Native fixture authored, not run; no pixel or whole-world parity claim.

### Stage 6c7k8a — embedded buildings and grass

The mixed host accepts explicit `TerraWeaveMixedLumaEmbeddedOwners{buildings,
grass}` switches (default false for existing manually certified callers).
Opted-in WorldScene building owners are captured via the actual named
shell/aperture/lift ModelDraw submission; a failed provider refuses the whole
roster, even if it submitted some geometry. Duplicate attachment uses the
existing WorldScene deduplication, and an external plan reusing the exact
embedded identity is rejected before drawing. Attachment/elapsed policy is
rechecked through the existing masked world guard. The host still freezes
building simulation/presentation sources through submission and GPU lifetime.
Opted-in grass is submitted once before seal; the existing masked bridge
skips only that already-submitted grass in success and ordinary fallback.
Legacy grass no-shadow draws cost no triangles. For shadow-casting grass,
opt into GrassPatchRenderer::setLumaCasterGeometryRetention before upload;
the actual retained CPU mesh is eligible with ordinary opaque coverage,
model LOD disabled and no shader vertex deformation. RT-only foliage
classification does not change CPU visibility. Grass publication/wind/
presentation generation is rechecked. Unsupported graph/animated coverage
refuses, never approximates with bind pose. No additional mesh, ECS or BVH.
Forest/Horizon, cave/custom/analytical coverage and native acceptance remain
open. Existing ordinary draw behavior and production settings are unchanged.

### Stage 6c7k8b — exact rigid Forest tiers and embedded capture

`ModelDraw::hostSelectedRigidLod` is a universal opt-in authored rigid detail
route. It uses the existing forcedModelLod clamp in Renderer3D and retained
caster extraction even with automatic model LOD disabled. Static packet
replay, independent shadow LOD and GPU screen-size LOD substitution are
excluded for explicit draws. No alias mesh, extra GPU allocation or new
selector. The selected primitive keeps its actual node/instance matrix,
including borrowed CPU branch poses; invalid explicit requests stay at
base geometry in the ordinary raster but refuse checked publication.
Forest manifest `retainLumaCasterGeometry` (defaults to the world retention
setting) keeps real uploaded prototype and exposed-root CPU geometry.
`explicitRigidLod: true` independently selects existing Flora High/Medium/Low
tiers for merged or per-branch rigid meshes; default false preserves old
raster policy. The mixed host's third embedded switch, forest, captures
the actual named WorldScene forest submission once, never a second scatter.
Revision covers residency, presentation tick, wind/season, roots, plant
condition, hidden/recruited/regrowth state and upload. Pending root uploads,
vertical origin mismatch and debug skeleton mode refuse the diagnostic
route. CPU opaque geometry and existing rigid transforms only: active GPU
wind graph, cutout/impostor coverage and independent auto LOD remain
unadmitted. Host still certifies the full presentation domain, including
other non-forest providers. Native QA pending.

### Stage 6c7k8c1 — canonical rigid canopy vertex motion

The checked CPU reference evaluates the actual built-in canopy wind graph
using retained vertex position/RGBA8 alpha, pre-offset rebased world
position, actual node/instance matrix and borrowed rigid draw parameters.
Object-space offset is applied before the same world transform, not a
second forest mesh or collision proxy. Only the canonical graph identity
is admitted; arbitrary ShaderGraph, skin/morph, baked/lightmap parameter
aliasing and alpha coverage still refuse. Explicit rigid LOD may now
retain its authored selection with this known topology-preserving graph.
The mixed roster only enables the reference while capturing the actual
Renderer3D ModelDraw, with a live Metal/Vulkan graph sampler route and
no competing baked GI, dynamic GI or environment. The borrowed renderer
proof is rechecked at seal/publication. Direct collectors default to
strict refusal. Parameter/coordinate ranges are bounded; native GPU
floating-point position parity is NOT yet verified. Hierarchical packed
WindRig, Horizon spatial/field graphs and alpha coverage remain pending.

### Stage 6c7k8c2 — texture-free spatial and exact-field vertex motion

The existing canonical rigid CPU position reference now admits the engine-owned spatial and exact-field Horizon wind program identities in addition to canopy/grass. It decodes the submitted RGBA8 vertex payload and actual I.anim rather than querying or resampling the wind field, and applies the same object-space offset before the node/instance transform. The same renderer proof (Metal/Vulkan, graph sampler budget, no baked/dynamic GI or environment) now also excludes RT and wind debug and rechecks renderer policy at publication. The existing named roster and rigid LOD contract are reused. Unknown graphs, alpha coverage, lightmap/skin/morph aliasing and unavailable graph routes refuse. Horizon owner capture and exact CPU retention of mutable GPU-updated vertex generations are still separate pending work; no claim that all Horizon cards are representable. Texture-backed hierarchical WindRig remains pending. Authored reference cases, not driver parity; full build/CTest/catalog/native GPU NOT RUN.

### Stage 6c7k8c3 — checked hierarchical packed WindRig

The existing canonical rigid caster route now evaluates the first-party WindRig graph using its actual resolved rig/atlas RGBA8 texture bindings, retained uploaded pixel generations, authored vertex node/flutter payload, submitted I.anim and the shader's cofactor/transpose normal convention. It reuses PackedWindRig rather than generating a second hierarchy. The reference checks dimensions, header, each bounded parent/mask path, live RHI metadata and finite affine transforms. Existing retention opt-in preserves only the required shared table/atlas CPU pixels; ordinary upload behavior is unchanged. Up to 256 unique source receipts are checked again at seal/publication against model revisions, exact image generation/handle and renderer two-slot admission. Missing generation (including uncertified pre-borrowed atlases), invalid data, unknown graph, lightmap/skin/morph/alpha coverage and unavailable native sampler routes refuse rather than approximating. CPU/reference only: no native shader position/raster parity claimed. No second mesh, ECS or BVH owner. Native build, CTest and catalog NOT RUN.

### Stage 6c7k8d1 — bounded nearest-mask caster coverage

The checked retained caster path can represent clamp-addressed nearest RGBA8 alpha masks with the existing 64-byte BVH triangle ABI. It clips original deformed triangles in barycentric space against the opaque texel-cell runs, using actual transformed UVs, base alpha, cutoff and the certified uploaded pixel generation. Transparent holes contribute no triangles. Raster ModelDraw and GPU meshes remain unchanged; generated triangles belong only to the existing checked BVH packet. All examined cells, including empty cells, charge the shared inspection budget, and emitted triangles charge the existing global triangle budget. Pixel-generation/handle/model revision receipts are capped and rechecked at publication. Ordinary direct collectors remain strict by default. UV rotations and clamp edges are handled; nearest boundary ties and native precision still require acceptance. Linear/mipmapped, repeat, VT, compressed, procedural, hair/eye and differing vertex-alpha/shadow coverage remain explicitly unadmitted. Standard foliage/impostor textures are often linear/mipmapped and are NOT claimed supported by this stage. Native build, CTest, catalog and GPU parity NOT RUN.


### Stage 6c7k8d2 — CPU UV-aware filtered visibility reference

`GiCpuAlphaVisibility` builds exactly one original triangle per input, reuses the existing BVH topology and keeps an immutable UV/material sidecar reordered with the BVH source permutation. A rejected alpha intersection does not shorten traversal; the next opaque hit, including another triangle at the same distance, remains eligible. It supports explicit nearest or bilinear base-level sampling, explicit trilinear mip chains (including supplied coverage-preserving alpha bytes), independent clamp/repeat addressing, interpolated vertex alpha, base alpha and cutoff. Ray-wide LOD is an explicit input, not a raster derivative. Caps: 65,536 triangles, 256 images, 64 MiB retained single-channel alpha and 4096x4096 per base level; malformed sources/rays refuse. The legacy 64-byte GPU triangle ABI and 8192 legacy BLAS cap are unchanged. This is a CPU reference, **not** an admitted native Luma/RT caster packet: no upload provenance, live material capture, ray-footprint policy, GPU sidecar binding, native shader parity or production activation yet. Authored regression cases in the existing visibility caster test; full build, CTest, catalog and native GPU NOT RUN.


### Stage 6c7k8d3 — checked retained ModelDraw alpha capture

Actual successful uncompressed RGBA8 uploads can retain immutable one-channel alpha levels: nearest base level and explicitly uploaded alpha-coverage mip chains only. The existing keepPickingGeometry mask path opts in before upload; shared cache borrow/promotion copies the actual handle-bound generation, and release drops the model lease. Failed explicit mip uploads, driver-generated mips, compressed/VT/procedural sources and uncertified pre-resident textures do not acquire a receipt. The explicit CPU-only `LumaCpuAlphaDrawCapture` reuses the actual retained ModelDraw selection/pose/wind/UV path, existing renderer tap and shared inspection/triangle limits. Image generations are shared without copying alpha bytes per instance; original triangles and transformed UV/cutoff sidecars are sealed into the immutable reference after host completeness/lifetime proof, frame/fence, model revision and texture checks. The public legacy/native adapter cannot opt in and still refuses filtered coverage. Different colour/shadow vertex-alpha coverage, draw fade, unsupported geometry or native sampler policy remain unadmitted. No native sidecar binding, raster LOD parity, scene-wide mixed-owner integration or production activation yet. Recording regressions authored for actual Model upload, fallback refusal, transformed material overrides, stale revision, frame and budget refusal, and immutable lifetime. Build, CTest, catalog and native GPU NOT RUN.


### Stage 6c7k8d4 — native UV-aware direct shadow candidate

The existing Luma producer has an explicit checked CPU-authored alpha geometry route on Metal and Vulkan. It packs one UV/material sidecar per original BVH triangle (in sorted order), image/mip descriptors and four alpha bytes per uint into the meta lanes of physical nodes after the logical traversal prefix. This reuses the existing two fence-protected paged slots, 64-byte triangle/48-byte node ABI and four Vulkan storage bindings; no extra scene/GPU geometry owner. Native alpha bytes cap is 16 MiB (CPU reference remains 64 MiB), and physical node storage is separately bounded. A dedicated PBR compute variant continues traversal after transparent intersections and samples nearest/bilinear/trilinear clamp/repeat alpha. Explicit per-hit ray-cone policy uses receiver pixel footprint, light source radius, world-plane UV gradients and bounded oblique projection; it is not raster derivative equivalence. CPU-authored data is validated and uploaded transactionally; failed writes preserve the previous active slot. Frame/fence/scene/revision, checked receiver publication, no diffuse substitution and no persistent/temporal history are enforced. Ordinary opaque and status-gated GPU-refit routes remain distinct. The mixed GPU-only refit/STRATA/RtDeform and terrain-mask integration still need an index-corresponding alpha sidecar tail and status proof; this stage does NOT admit those filtered casters or activate production. Recording tests authored for packing, ordering, both backend publication, failure/expiry/legacy transition; native shader compilation, CTest, catalog and GPU parity NOT RUN.


### Stage 6c7k8d5 — fixed-order mixed GPU alpha publication

The real mixed caster roster now has explicit `enableAlphaVisibility()` before owner capture. It shares the existing inspection/triangle budget and retained ModelDraw adapter, requires a live host completeness proof, checks actual retained image generations, and never exposes alpha-blind CPU spans to legacy callers. External strict opaque/already-clipped owners remain unchanged. The actual mask/suppression publication barrier preserves surviving CPU sidecar order, appends opaque masked terrain/owner coverage, and builds either the sorted CPU packet or a fixed-order tail for the existing mixed GPU refit. The fixed tail has exactly one sidecar per original prefix/reserved triangle; existing strict override, STRATA cluster reservations and RtDeform suffix are opaque, including empty reservations. The same inactive slot encodes tail upload before expansion/refit, with status mirror at the original Vulkan offset and alpha header following it; Metal uses its original separate status buffer. Combined PBR variants gate on the exact GPU status before UV-aware traversal. No extra BVH owner or ordinary fallback; frame/scene/revision, host/image proof and no temporal history remain enforced. No support is claimed for **filtered GPU-only** source vertices or material coverage not certified by the retained path, and production remains opt-in. Recording regressions authored for fixed order, wrong count rejection, combined publication, stale source and hidden legacy span. Native shader compile/build/CTest/catalog/actual combined scene GPU parity NOT RUN.

### Checked mixed host alpha opt-in (6c7k8d6)

`TerraWeaveMixedLumaEmbeddedOwners::alphaVisibility` explicitly enables the UV-aware mixed host path before capture. The retained forest/grass sources must already satisfy the same live image/geometry proof; the legacy CPU paged cache cannot be supplied in this mode. Public request casters are empty/incomplete, and only the checked publication borrows the aligned CPU source. `alphaVisibilityBound` indicates binding, not GPU acceptance. Build/CTest/catalog/native parity NOT RUN. See `docs/agent-handoffs/terraweave-geometry-clipmap-stage6c7k8d6.md`.

### Stage 6c7k9 — retained Horizon and real Arbor impostor caster integration

The existing Horizon runtime gains a pre-stream `lumaForestCasters` policy. Only its real forest cards become shadow casters; distant ground stays a non-caster. The actual worker model requests explicit alpha-coverage mips, preserves original vertex/index arrays and the uploaded alpha generation; active/cache/transition ownership moves the same Model. The opt-in disables the legacy unchecked atlas/terrain in-place patch, using the existing full region upload instead. Checked sparse wind writes mirror EACH accepted range into the retained Model, including partial refusal, with geometry revision advancement and mirror preflight. The ordinary patch/streaming/crossfade behaviour remains unchanged when disabled; existing blended transition draws remain non-casters (no invented opaque shadow). No duplicate GPU mesh/atlas. A separate `terraweaveForest.lumaImpostorCasters` option requires retained geometry and enables real bark/leaf mask casters in every authored azimuth override before upload; seasonal blended leaf noncasters remain unchanged. The actual WorldScene and masked host gain a trailing `embedded.horizon` switch and live revision/mirror checks; enabled Horizon/impostor casters require the actual embedded owner and alpha route. Missing or stale mip/geometry proof refuses checked lighting, preserving ordinary raster. Existing finite triangle and alpha atlas budgets still apply, and card shadows represent authored proxies, not original near tree volumes. Recording fixtures authored for real generated Horizon and trimmed Arbor impostor sources, uploaded mip receipt, partial wind retry, native packet build, and noncaster policy. Full build, CTest, catalog, native Metal/Vulkan and actual visual/performance acceptance NOT RUN. Production remains opt-in.

### Stage 6c7k10 — checked flat-world Caverns visibility integration

The actual native Caverns owner can opt into retained source geometry before opening/staging. The existing shard GeometryScene instances retain the same raster Model bytes, including ordinary and portable STRATA paths. A translation-only non-HLOD GeometryScene draw carries one parent translation through ordinary draw, residency demands, portable selection, GPU frontier transforms and debug output; no world instance or simulation coordinate mutation. Caverns uses these actual committed shards, not a reconstruction from collision or SDF, and refuses catalog-only/external ownership, pending graphics stages, uncommitted edits, closed rim barriers, restore/recovery or stale revisions. Existing ordinary draw remains available. The mixed host gains a CheckedGeometry owner route that claims one composite identity and submits each actual disjoint child once, sharing the existing global roster budget. For a nonzero terrain surface epoch, the host now requires exactly one current typed surface-group proof, not only the old scope boolean. makeCaveLumaSceneOwner binds the identical immutable native rim group and terrain binding, actual committed volume revision/physics leases, soil revision, terrain residency and protected cut-tile classification; only terrain fallback owns surface rim triangles, and volume/collar geometry remains untagged. Existing suppression cannot replace cut tiles with a full heightfield. All proofs are borrowed for one synchronous view; the existing renderer/physics/GPU retirement owners remain authoritative. No independent cave scene or ray solver, no gameplay schema changes, no implicit default-client or planetary activation. Authored recording regression checks composite route shape, exact epoch/soil, duplicate and stale proof, catalog-only refusal, retention policy and signed rebase. Full build, CTest, catalog, native Metal/Vulkan, portal lighting/pixel parity and performance NOT RUN.

### Stage 6c7k11a — standalone MACRO3 direct ray grain visibility

Opt-in ray-only diagnostic for actual retained opaque rigid base ModelDraw charts. Reuses the existing MACRO seed, cell jitter, density, ellipsoid dimensions, metric UV transform and bounded 3x3 intersection/fade. A grain-tagged sidecar in the existing alpha packet carries metric UV and compact parameters, not another mesh or persistent point cloud. Flat and mixed GPU-refit publications retain original triangle/node ABIs and four Vulkan storage bindings. The maximum positive ray correction is bounded by two grain heights and the 0.6 direction admission; traversal visits base intersections up to best+padding, then updates best only for an accepted closer positive hit. CPU oracle, MSL and GLSL implement the same projected-footprint policy. Grain chart/normal/precision and normal texture binding proof are checked; a fixed refit tail must match actual grain prefix triangles byte-for-byte, and GPU-only suffix remains strict. Shared global limits plus a maximum of 8192 grain triangles. Model capture, GeometryScene's actual retained base route and TerraWeave host explicitly opt in, sharing existing alpha publication lifetime and opaque fallback rules. Material/geometry revision or source changes refuse publication. This is not a continuous height-field or composite grain-on-height implementation, not a fully displaced receiver, and not a general solid (base footprint clipping, front-facing and steep-ray restrictions remain). Luma's existing 20 mm receiver bias and 1 mm hit cutoff remain unchanged; this does not prove micrometre self-shadowing. Checked terrain analytic palette/combined height, nonplanar or nonmetric charts, alpha+grain, GPU-only MACRO and displaced receiver parity remain excluded. No production activation. Authored recording/CPU regressions for positive hits beyond base segment, nearest ordering, footprint fade, chart refusal, exact fixed prefix matching, both backend publication and actual retained ModelDraw. Full build, CTest, catalog, shader compilation, real GPU rendering/performance NOT RUN.

### Clipmap selected spatial morph reference

Stage 6c7k11b shares the existing masked seam height math with the actual
selected triangle source. Explicit allowReferenceMorph is CPU-reference
only; heightReferenceOnly identifies non-invariant interpolation. Checked
Luma BVH extraction allows nonzero spatial morph only when every selected
height is independent of native interpolation rounding. Existing displaced
atlas still forces zero morph; no mixed seam replacement or new geometry
owner. General native parity, temporal snap continuity and QA remain open.


### Stage 6c7k11c — masked baked spatial morph

Stage 6c7k11c: explicit masked baked morph R32F publication shares exact uploaded heights with Luma and selected-surface CPU readers; ordinary native shader morph remains strict, full host activation/native acceptance pending.

Use the existing GPU owner's optional baked morph settings only for a matching selected mask without displacement or seam replacement. Retain the exact uploaded R32F array for checked visibility/selected surface; do not evaluate native morph twice. All legacy routes are unchanged. No production activation or native parity claim; build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k11d — selected-mask host baked morph

Stage 6c7k11d: explicit selected-mask host bake budget, same upgraded atlas lease through real mixed Luma publication and masked raster/receiver registration; zero/no-parent fast path, strict fallback and native fixture authored.

Use `TerraWeaveClipmapDiagnosticScope::bakedMorphMaxTexels` only for explicit masked diagnostics. The final accepted mask controls the bake, not the initial settings; carry the upgraded immutable view through the actual fresh Luma and raster publication barrier. Zero means cache-only/no-active-morph. Active morph and displacement are incompatible; an externally published Luma BVH must not be rebound. Imported materials share the same masked path. Existing bounded atlas capacity/fences and ordinary terrain fallback remain authoritative. New baked upload/draw counters. Native and mock fixtures authored, full build/CTest/catalog/GPU NOT RUN; no production activation.


### Stage 6c7k12a — continuous/composite MACRO CPU ray visibility

Stage 6c7k12a: bounded continuous/composite MACRO ray CPU visibility adapter through the existing BVH sidecar and immutable authored height tiles; native packet admission deliberately refused pending uploaded-byte proof and shaders.

Use the existing GiCpuAlphaVisibility sidecar and immutable authored CPU height tiles only for calibrated normalized UV charts. Preserve the existing base footprint, positive total material displacement cap and bounded 64-cell/64-grain search; never sum substrate and grain heights or generate a new mesh. Native packet publication refuses the CPU-only tag. Native height-byte receipts and backend tracing remain separate work. Full build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12b — exact uploaded MACRO height resource receipts

Stage 6c7k12b: actual ordinary Model RGBA8 upload receipts retain compact R/RG height bytes, exact native encoding CPU decode and current material/resource checks; no native relief packet or live caster admission yet.

Use the existing Model upload owner's explicit retained height generation, not original unquantized solver values or a later file decode. Red UNORM8 and signed RG16 use actual level-zero bytes. Revalidate the live resource and original material/normal provenance before publication; cached or resident resources without a receipt refuse. Height-only CPU decode supplies no shading-normal or native parity proof. Build/CTest/catalog/native GPU NOT RUN; live native caster admission is still blocked.


### Stage 6c7k12c — staged ALR2 native relief packet

Stage 6c7k12c: staged ALR2 native relief packet with exact retained R/RG bytes, shared per-source descriptors and sorted/fixed mixed BVH tails; intentionally distinct nonpublishable candidate type pending Metal/Vulkan consumers.

Use staged ALR2 candidates only with current uploaded-height receipts. Keep alpha/grain sidecar offsets intact and share one raw height descriptor per source; verify fixed procedural prefix bytes and leave GPU-only reservations opaque. Do not feed ALR2 to an ALPH uploader or shader. Native consumers, admission and acceptance remain separate work. Full build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12d — explicit Metal ALR2 ray visibility

Stage 6c7k12d: explicit Metal ALR2 sorted CPU caster publication, shared bounded continuous/composite ray traversal and checked PBR permutation; fixed GPU-refit/Vulkan/live ModelDraw still pending.

Use the explicit checked post/producer API only with complete CPU-sorted caster coverage and current uploaded height receipts. Keep ALPH and ALR2 pipelines distinct, reuse existing paged slots, and reject stale/unsupported views. Bounded height and anchored grain traces preserve base/substrate on incomplete searches. Native fixture authored but not executed; no Vulkan/fixed-refit or automatic host/production activation. Full build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12e — Vulkan ALR2 checked ray visibility

Stage 6c7k12e: sorted ALR2 checked PBR publication and bounded continuous/composite ray visibility on Vulkan, sharing existing four SSBO bindings and native Metal/Vulkan fixture; fixed GPU-refit and automatic ModelDraw remain pending.

Use the explicit sorted checked ALR2 route on Metal/Vulkan only with current exact uploaded-height receipts. Keep ALPH and ALR2 magic distinct; share the GLSL BVH source with the native ray test, keep the four SSBO bindings and existing budgets. Fixed GPU-refit and automatic scene capture are not enabled. Full build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12f — mixed ALR2 status-gated GPU refit

Stage 6c7k12f: status-gated mixed ALR2 fixed GPU refit publication on Metal/Vulkan, exact full CPU prefix and device/frame/fence/scene/revision admission; GPU-only suffix remains opaque; automatic ModelDraw/terrain relief provenance pending.

Use explicit mixed ALR2 host publication with complete retained CPU prefix, exact uploaded-height receipts and ordinary GPU-only suffix. Rebuild the stamped fixed tail within the synchronous barrier; never encode diagnostic/unstamped tails or combine ALPH and ALR2. Preserve logical node count and the Vulkan status service-node offset, inactive slot/fence semantics and exact accepted status before tracing. Native and recording fixtures authored; build/CTest/catalog/native GPU NOT RUN. Automatic host relief capture and production remain disabled.


### Stage 6c7k12g — retained ModelDraw ALR2 integration

Stage 6c7k12g: explicit retained ModelDraw ALR2 relief capture, shared current material receipts and automatic checked sorted/mixed-refit publication through the real TerraWeave mixed host; terrain palette and displaced receiver parity remain separate.

Use the explicit mixed roster relief opt-in and actual retained ModelDraw selections only. Preserve normalized transformed UV, metric chart/planar normal admission, copied selected material and immutable uploaded height identity; the host certifies complete frozen owner state. Choose sorted ALR2 or fixed GPU-refit ALR2 at the existing masked publication barrier, never alpha-blind fallback. Keep terrain/other opaque owners unchanged pending exact palette provenance. Ray-only admission is not displaced receiver parity. Build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12h1 — terrain MACRO2/MACRO3 visibility reference

Stage 6c7k12h1: selected terrain MACRO2/MACRO3 CPU ray reference with retained native RG16 height, actual control/phase palette, combined detile/paint/height-contrast field and world-split standalone/anchored grain union. Native terrain ALR2 and displaced receiver integration are not yet enabled.

Retain actual signed RG16 bytes at asset publication, use the same immutable direct normalized height mip generation for height contrast, and trace the exact selected masked lattice. Preserve categorical control boundaries, actual phase/rotation/scale/detile and world-split grain keys; use a union, not additive substrate plus grains. Combined terrain remains continuous-only; no inference for VT/far/residual/fallback material owners. Native terrain packet/traversal and checked receiver activation are still pending. Build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12h2 — staged ALR3 terrain visibility packet

Stage 6c7k12h2: staged ALR3 terrain MACRO2/MACRO3 wire packet preserving ALPH/ALR2 ModelDraw rows, exact selected terrain source order, control/phase tables, logical RG16, normalized contrast mips and split grain keys; sorted/fixed candidate only, no native terrain upload or shader admission yet.

Keep ALR3 separate from existing ALPH/ALR2 uploaders until matching Metal/Vulkan consumers exist. Reuse the canonical selected terrain source permutation; validate exact surviving scene prefix and tag only terrain rows. Preserve compact original RG16, direct contrast mips and exact phase/split grain keys; charge shared image and physical node budgets including metadata. Fixed suffix remains opaque. Native packet admission, fallback terrain and displaced receiver parity pending. Full build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12h3 — Metal ALR3 terrain ray consumer

Stage 6c7k12h3: staged Metal ALR3 terrain MACRO2/MACRO3 ray consumer, shared ALR2 height and bounded interval solver, direct contrast/detile and world-split anchored grain union; separate PBR/status permutations and native ray fixture, no live uploader admission.

Use the separate ALR3 Metal variant, not ALPH/ALR2; preserve the same bounded height/search kernels, control/detile/contrast sampling and split world grain hash. Keep the existing logical node count and status gate; no new GPU resources. Invalid/unsupported terrain retains base, incomplete grain retains complete substrate. Native ray fixture authored, not executed. Vulkan and live checked publication pending; build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12h4 — Vulkan ALR3 terrain ray consumer

Stage 6c7k12h4: staged Vulkan GLSL ALR3 terrain MACRO2/MACRO3 ray consumer, same retained control/phase/height/contrast and world-split grain union as Metal; physical SSBO/status admission and shared native fixture; live uploader/host not yet enabled.

Keep the same ALR3 wire format and exact Metal/GLSL field policy; use existing normalized repeat mip decoder and bounded interval solver. Validate actual SSBO extent and exact refit status before ray access, with header after the Vulkan service node. Preserve split grain identities and incomplete-search base/substrate behavior. Shared native fixture and Vulkan compile-only acceptance authored, not executed; no live ALR3 owner, production activation or receiver parity. Build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12h5 — checked ALR3 terrain GPU integration

Stage 6c7k12h5: explicit checked ALR3 terrain MACRO2/MACRO3 publication on Metal/Vulkan, same sorted/paged and status-gated mixed refit slots, exact masked terrain and retained ModelDraw sidecars, frame/fence/scene/revision and live source proof; ordinary receiver depth and fallback material owners remain separate.

Only mint a native ALR3 candidate at the actual same-view mixed masked barrier from the exact selected terrain/material U6 and complete current retained ModelDraw roster. Never stamp cached diagnostic bytes; preserve sorted/fixed order, physical budgets, existing two-slot/status/fence transaction and no stale checked composition. The optional terrain setting does not enable ModelDraw relief implicitly. Keep base receiver depth and existing opaque fallback owners until separate displaced receiver/provenance acceptance. Recording/native Vulkan fixtures authored; build/CTest/catalog/native GPU NOT RUN.


### Stage 6c7k12i1 — selected terrain displaced receiver group

Stage 6c7k12i1: selected masked terrain MACRO2/MACRO3 checked displaced colour/material/surface receiver group, reusing one canonical main shader depth/hit/normal/pigment source and exact camera/U6/geometry lease; explicit opt-in, ModelDraw displaced receivers and measured pixel parity remain pending.

Use the explicit ALR3 displacedReceivers option only for current direct near selected terrain with undisplaced base. Derive receiver output from the canonical main MACRO shader (never another hit/material path), keep exact fragment depth, selected geometry and same actual camera/U6/texture generation through all three checked callbacks. Prewarm main and both receivers including transition; late failure must not silently substitute base-depth receivers. ModelDraw and directional caster parity remain separate. Full build/CTest/catalog/native GPU and pixel readback NOT RUN.


### Stage 6c7k12i2 — checked ModelDraw displaced receivers

Stage 6c7k12i2: explicit retained rigid ModelDraw MACRO2/standalone/composite MACRO3 displaced receivers, exact selected direct ModelItems and same camera/U6/geometry/material proof across colour/albedo/normal, shared roughness AA, checked group failure gate; native pixel parity and production activation pending.

Use the explicit modelDisplacedReceivers switch only with complete retained alpha/grain/relief ModelDraw roster. Match exact selected material and original rigid ModelItem, prewarm and freeze the same analytical mode/U6/current camera and resource state, encode direct checked draws for the three HDR passes. Reuse the canonical MACRO source; receiver outputs follow shared roughness AA. Fail closed on stale/late/unrepresented procedural items or incomplete encoding, leave unrelated renderer paths unchanged. Do not equate source/route parity with measured native pixel parity. Build/CTest/catalog/native GPU NOT RUN; production off.

### Edit the streamed terrain clipmap

Open the target map and call `terraweave_clipmap_get {}`. Use its `map` as `expectedMap` when editing the same document. For example, call `terraweave_clipmap_set` with `{"mode":"auto","quarterCells":16,"levels":4,"baseSpacingCm":100}` and save with `map_save`. The Terrain panel edits the same declaration. `clear:true` removes the override and restores legacy routing. Grid dimensions use centimetres. `preferClipmap` still requires a compatible runtime surface. The inspector reports whether the map has enabled its streamed WorldScene.

## SPATIUM Stage 17 — terrain masks and ordered cell traversal
`BudgetedPointBuckets::anyCandidate` is a short-circuit boolean visitor (global fallback first, then local bucket); use only for predicates without order-dependent side effects. Existing ordinal-ordered forEachCandidate is unchanged. TerraWeave FoliageExclusionMask delegates rectangular building candidates to the shared budgeted backend with 6400 cm cells, legacy per-building 256-posting limit and new aggregate cap of 4,000,000 postings. Half-open RectCm maps to inclusive max-1; exact contains remains the final predicate. Oversized/over-budget masks remain in global fallback, never dropped. This keeps the existing road and polygon exact scans, including legacy degenerate-edge behavior; do not silently introduce geometric culling that changes those predicates. Existing owner must discard/rebuild a partially constructed mask on allocation failure.
TerraWeave scatter and TerraWeaveStreamingPlanner reuse IntegerCellRange signed floor, boundedCellRange and X-fastest visitCellRange. Scatter placement RNG, age, ordering, species and exact tests unchanged. Terrain planner retains 65536 candidate tiles per observer, exact disc/tile distance, wanted-first priority/tie ordering, hysteresis, pinned budget and grass snap. ForestScene synchronous/async residency and recruited presentation enumeration share the same cell visitor; no change to workers, ECS ownership or GPU publication. Existing planet/chart and terrain geometry owners unchanged.
Exact isolated TerraWeave headers and fixture verified by Git blob hashes: GCC/Clang strict warnings and Clang ASan/UBSan PASS (13204 rectangular mask queries vs exhaustive contains, 2079 scatter placements compared with ordered per-cell subdivision, 100 sequential residency plans vs independent legacy enumeration, observer-order invariance, fallback/edge cases). Native ForestScene, editor, physics, planet and GPU acceptance NOT RUN. Other forest tree lookup, road/polygon spatial acceleration and specialized terrain indices remain to migrate. Spatial package 0.13.0.

## SPATIUM Stage 18 — road/polygon masks and sparse forest selection
`engine/spatial/OrderedCellMap.h` adds `visitOrderedCellMap`: a borrowed, read-only traversal of the owner's ordered sparse 2D cell map. Small half-open rectangles enumerate cells; wide rectangles scan the stored X interval. Both retain lexicographic X/Z ordering, exact signed floor and bounded work without a duplicate cache. Callbacks must not mutate the map.
TerraWeave FoliageExclusionMask now indexes road, water and footprint candidates through BudgetedPointBuckets, retaining existing exact predicates and 64m cells. Per-category 4,000,000 posting caps and 256 postings per influence; oversized and over-budget shapes fall back globally. Bounds use a one-centimetre conservative margin at supported coordinates. Legacy zero-length polygon edges intentionally remain global (the unchanged old boundary predicate can accept any point); fixing that authoring behavior is a separate task. No geometry semantics change intended.
ForestScene resident queries use existing patch maps, recruited local queries use existing recruitedByChunk_ and restore identity order; large recruited queries retain the original full identity-order scan. Exact distance/rectangle, identity ties, lifecycle filtering and output budget unchanged; no second ECS authority or persisted index.
Standalone checked-in test ran against exact changed mask/spatial headers, with minimal extracted RectCm and kWorldLimitCm dependency in place of full TerraWeave.h: GCC/Clang, Clang ASan/UBSan and GCC -mlong-double-64 PASS (52350 mask comparisons, 4000 ordered cell queries). Native ForestScene regression added, NOT RUN; full platform/checkout gates pending. No timing or memory improvement claimed. Spatial package 0.14.0.

## Seasonal cover for map terrain

Use `terrain.cover` in game.json. In amount mode its `field` gives snow on land and
`ice.field` gives ice on water. In threshold mode the fields stay fixed and PHYSIS
supplies surface levels. A value of zero in a threshold field means never covered.

```json
{"terrain":{"cover":{"field":"snow_line","level":"physis",
  "ice":{"field":"ice_edge","level":"physis"}},"water":{"floodMax":0.45}}}
```

Define both fields on the map. For a scripted calendar set map `physis.snowIce`
to `external` and use one simulation writer calling `physis::writeSnowIce`.
Leave wetness to PHYSIS. Do not combine external authority with the snowpack model.
The PHYSIS surface survives load. Recompute the visual rise from saved state via
`lib::nereid::setMapWaterRise` on each tick, including after load. The rise does
not change baked navigation. See the Season cover section of `docs/game-format.md`.
Run `physis_integration` for saves and `season_cover_frame` for native readback.

In Studio open Terrain → Seasonal cover. Select shared fields, choose Field amount
or PHYSIS threshold per layer and apply. The limit prepares the bank for flooding.
The simulation supplies the actual rise. To automate this, read `terrain_season_get`
first. Use only its shared field IDs, then call `terrain_season_set` with e.g.
`{"snowField":"snow_line","iceField":"ice_edge","snowMode":"physis","iceMode":"physis","snowLift":0.15,"floodMax":0.45}`.
Send `{"iceMode":"amount"}` to override a threshold inherited from rules, or
`{"iceField":""}` to turn ice off. Omitted settings stay unchanged. Verify with a
second read, history undo/redo and reopening the project. Paint field values with
`field_paint` and persist those map edits separately with `map_save`.
