# SHATTER destruction — area rules and stage log

SHATTER is the engine's one destruction owner (planned for 4.2.0; roadmap `physics/shatter-destruction`, manifest
`docs/features/shatter-destruction.json`). Every destructible thing goes one way: damage → load → fracture → loss of
support → debris → owners update collision, navigation, rendering, VFX/audio, saves and network.

## Ownership

| Part | Owner | Rule |
|---|---|---|
| Damage inbox, chunks, hierarchy, events, budgets | `engine/destruction/` | The only place that decides a chunk breaks. |
| Support graph (Member/Bond/Collapse, cascade, outbox) | FRACTURE, `engine/world/FractureEcs.h` | Reused in place (not moved); persistence ids `fracture.*` never change. |
| Debris motion, float mode | Box3D (`engine/physics`) | SHATTER only requests bodies; never a second rigid-body solver. |
| Debris motion, deterministic mode | SHATTER `Real` integrator (D4, grown from `StructureDestruction` debris) | Box3D adds cosmetic shards only, outside the state hash. |
| Volumetric destruction of terrain | Caverns Carve/Fill | SHATTER sends carve requests; no second voxel store. |
| Environmental damage | PHYSIS fracture outbox | Adapter turns its events into damage requests; no second outbox. |
| Destruction assets | modeling library exports data (D2) | `engine/` never includes `libraries/`. |

Older destruction code stays as adapters with its current API: `engine/mechanics/StructureDestruction.h`,
`aiverselib/mechanics/Breakables.h`, `engine/buildings/BuildingDestruction*.h`. New work goes into SHATTER.

No genre: SHATTER knows nothing about weapons, buildings of a particular game or damage rules. Damage arrives as data.

## Determinism

Simulation state uses `Real` and `bits()` (never `.raw`), integer health/strength, event keys from `Hasher`, stable
ascending entity order. No RNG except seeds derived from the event key. Debris that affects play is simulation state;
cosmetic debris never enters the hash.

## GPU twins

| Algorithm | Stage | Twin | Check |
|---|---|---|---|
| Damage inbox drain, events, budgets (`Destruction.h`) | D1 | exempt: control/bookkeeping, O(requests) per tick | — |
| Asset parse/instantiate (`Asset.h`), export (`libraries/modeling/Destruction.cpp`) | D2 | exempt: I/O and authoring, once per object/asset | — |
| Support graph cascade (`FractureEcs.h`, `GraphSupportCache`), unchanged | existing | supported set = `level != kNone` of the load-paths twin | bit for bit |
| Area damage falloff (`Load.h` `areaDamageReference`) | D3 | `GpuDestructionLoad.h`, catalog `destruction.area_damage` | bit for bit in both modes (Q8 integer kernel) |
| Load paths + island labelling (`Load.h` `loadPathsReference`; D9 shared load, gravity heights; D10 longest support chains) | D3, D9, D10 | `GpuDestructionLoad.h` (`Bfs`, `Parent`, `AccumulateShared`), catalog `destruction.load_paths` | bit for bit in both modes (integer BFS + atomic sums) |
| Bending from off-centre loads (`Load.h` `bendingStress`) | D10 | `GpuDestructionLoad.h` pass `Bend` (64-bit products/sums/divisions in two 32-bit words) | bit for bit in both modes |
| Sever rounds within a tick (`Destruction.h` `loadStage`: worst overloaded joints first, solve again) | D10 | exempt: control loop around the twinned load kernels, runs only when the structure changed | — |
| Deterministic debris tick (`Debris.h` `debrisTickReference`: integrate with rotation, contacts, apply) | D4, contacts 2026-12-14 | `GpuDestructionDebris.h` (three kernels), catalog `destruction.debris` | bit for bit in both modes (int32 kinematics, Q14 quaternions, bitwise isqrt) |
| Debris islands, spawn/expiry (`Destruction.h` `debrisStage`) | D4 | exempt: bookkeeping, part of `destruction.core` | — |
| Adapters: PHYSIS outbox delivery, StructureDestruction/BuildingDestruction import, breakables (`Adapters.h`, `aiverselib/mechanics/BreakablesShatter.h`) | D7 | exempt: I/O and control glue, once per event / import | — |
| Headless asset preview (`Preview.h`), MCP `destruction_inspect` / `destruction_preview` | D8 | exempt: tool glue around the twinned tick | — |
| Network: damage commands, server view/diff (`Net.h`) | D8b | exempt: I/O packing | — |
| Box3D debris bridge, float mode (`engine/destruction/DestructionDebris.h`) | D4 | exempt: I/O glue between owners; motion is Box3D's | — |
| Runtime Voronoi split (`Split.h` `splitReference`: sample labelling + cell stats) | D5 | `GpuDestructionSplit.h`, catalog `destruction.runtime_split` | bit for bit in both modes (int32 distances, integer atomics) |
| Split pieces from cells, inherited bonds (`Destruction.h` `runtimeSplit`) | D5 | exempt: bookkeeping, part of `destruction.core`, once per break | — |
| Split on detach / on impact, piece bodies placed by the parent's pose, bond clean-up (`debrisStage` 1, 1b) | D9 | exempt: bookkeeping per break event; the split cells come from the twinned D5 kernel | — |
| Shard geometry: exact convex pieces, interior faces, UV (`Shards.h`) | D6 | exempt: presentation, built once per split event, catalog `destruction.shards` | — |

## Stage log

- **D0 (2026-12-13)**: audit. FRACTURE in main builds and passes `ecs_fracture_structure_test` and
  `physis_fracture_outbox` on Linux (handoff `docs/agent-handoffs/shatter-destruction-D0-2026-12-13.md`). Contract,
  manifest, roadmap in-progress.
- **D1 (2026-12-13)**: `engine/destruction/Destruction.h` core ECS (handoff `shatter-destruction-D1-2026-12-13.md`).
  Dormant child chunks carry no `fracture::Member` until their parent breaks.
- **D2 (2026-12-13)**: destruction asset format `aiverse.destruction` v1 (`engine/destruction/Asset.h`: parse, write,
  instantiate all-or-nothing), modeling export `destructionAsset`, op `destruction_bake` (writes
  `models/<name>.destruction.json`).
- **D3 (2026-12-13)**: `engine/destruction/Load.h` (area damage, load paths), stage `destruction.load` between apply
  and FRACTURE (bonds carrying more than strength - damage sever), `applyAreaDamage`, chunk/asset `mass`, GPU twins
  `GpuDestructionLoad.h` verified bit for bit on Vulkan (lavapipe) and GLES 3.1 (llvmpipe, `EGL_PLATFORM=surfaceless`);
  Metal not run. Handoff `shatter-destruction-D2-D3-2026-12-13.md`.
- **D4 (2026-12-13)**: debris. Chunks detached in one tick (not broken) form islands through their intact bonds; each
  island of a Gameplay destructible becomes a `DebrisBody` entity (chunks get `DebrisPiece`; `chunkBox` gives the
  moved box). Stage `destruction.debris` after publish. Deterministic mode: integer integrator `Debris.h` (gravity,
  ground plane `DebrisSettings::groundY`, bounce, friction, rest, lifetime, budget `maxBodies`; bodies do not collide
  with each other). Float mode: `DebrisSettings::external` hands bodies to Box3D through
  `engine/destruction/DestructionDebris.h` (ignored in the deterministic build). Cosmetic destructibles get no bodies.
  Dirty region grows on rest and expiry, not while bodies fly.
- **D5 (2026-12-14)**: runtime Voronoi split. `RuntimeFracture` on a destructible: a breaking chunk without authored
  children (level < `maxLevel`, largest extent >= `minSize`) splits into cells around sites seeded by its break event
  key (`Split.h`, SplitMix64; grid sampling, nearest site, ties to the lower index). Pieces are active chunks (level + 1,
  `SplitPiece{parent, cell}`, health/mass by volume share, anchored if the parent was and the cell touches its bottom);
  bonds between pieces = `bondPerFace` x shared sample faces; the parent's holding bonds go to the pieces whose box
  touches the neighbour (else the nearest one). `SplitRecord{key, grid, pieces}` on the parent lets presentation rebuild
  the exact cells. Piece boxes are the cells' sample bounding boxes; exact polyhedra are D6.
- **PR #565 "Schism" review (2026-12-14)**: take its `engine/geometry/fracture` (float mesh slicer, caps, Voronoi cells,
  glass sites, shard properties) as the SHATTER mesh layer for D6 and float-mode visual shards; deterministic chunks stay
  integer (D5). Its demo-side destructible props, shard pool and collider sync are not taken: they would duplicate
  SHATTER and `engine/destruction/DestructionDebris.h`.
- **D7 (2026-12-14)**: adapters. `deliverPhysisFractures` turns pending PHYSIS fracture events on SHATTER chunks (or
  the top chunks of a destructible) into break damage and acknowledges them; other entities' events stay pending.
  `importStructure` converts a `StructureState` (also what BuildingDestruction builds) into a destructible: touching
  pieces bonded, fracture grids as dormant children; `applyStructureDamage` maps legacy damage spheres to area damage.
  `aiverselib/mechanics/BreakablesShatter.h` maps breakables (scale, threshold, stages read from health). Keys come
  from `allocateDamageKey`. Legacy step functions are unchanged; whether to deprecate them in 4.3 is the user's call.
- **D8a (2026-12-14)**: tools. Asset key `runtimeFracture` (optional, v1 stays), applied by `instantiate`.
  `engine/destruction/Preview.h` (`inspectAsset`, `previewAsset`: throwaway Simulation, same install + tick as a game)
  behind MCP ops `destruction_inspect` and `destruction_preview` in `apps/editor/core/ModelingOps.cpp` (shared by MCP,
  CLI and Studio). Studio window and network replication are D8b.
- **D8b (2026-12-14)**: Studio and network. Modeling workbench section "Destruction (SHATTER)"
  (`apps/studio-web/src/panels/ModelingDestructionPanel.tsx`, logic `src/destructionPreview.ts`): bake, inspect,
  preview with a chunk hit or a blast, optional runtime split; ordinary widgets, no pointer actions. `Net.h`: lockstep
  damage commands (`damageCommand`, `areaDamageCommand`, `registerDamageCommands` on a reserved command type; keys from
  `allocateDamageKey` in command order) and the authoritative-server view (`makeView`, `diffView`, Archive io).
- **D9 demo (2026-12-14)**: `examples/destruction/wall_demo.cpp` (target `aiverse_shatter_wall_demo`, ctest
  `destruction_demo`): a brick gate built as an `Asset` (running bond, face bonds, weak lintel joints, `runtimeFracture`),
  two blasts at the foot of one pillar, frames from the CPU capture backend with fixed framing. The run checks that the
  lintel snapped and fell. Frames/video: `docs/devlog/media/2026-12-14-shatter-destruction/`. The deterministic
  integrator moves bodies without rotation and bodies do not collide with each other: tumbling is the float/Box3D path (superseded the same day, see below).
- **Debris rotation and contacts (2026-12-14, user feedback: "кубиками, а не обломками")**: the deterministic tick now has
  three phases (`Debris.h`): integrate (linear step, Q14 quaternion spin with bitwise isqrt renormalization, rotated
  extents, ground uses them), contact (Jacobi against every other body and every standing chunk box: least-penetration
  axis push, mean velocity with moving partners, bounce off resting ones and boxes, spin damping) and apply (push, rest
  when supported and slow). Spin is seeded at spawn from the event key (none when born supported). Bodies born inside
  another box (irregular pieces have overlapping boxes) are ghosts until free. `DebrisBody::spin` is saved; `chunkBox`
  and `debrisBox` follow the rotation. Limits: box contacts (irregular pieces can visibly overlap), no torque from
  contacts, resting bodies are never woken. GPU twin bit for bit on Vulkan and GLES.
- **D6 (2026-12-14, without PR #565)**: `Shards.h`. `voronoiShards` clips the parent's convex shape with the bisector
  planes of the split sites mapped to metres (`splitSitesWorld`, same sites as D5), `ShardShapes` caches shapes per
  chunk (recursive through `SplitPiece`, authored shapes by callback, else the box), `shapeFromMesh` and `markCutFaces`
  turn a modeling fracture piece into a convex shape with its cut faces interior, `shardMesh` emits exterior and
  interior triangles with flat normals and planar UVs, `chunkPose` gives the debris pose. Float, presentation only.
  PR #565's mesh slicer can still replace the clipper later; the interface stays.
- **Demo v2 (2026-12-14)**: `examples/destruction/gate_demo.cpp` (target `aiverse_shatter_gate_demo`, ctest
  `destruction_demo`) replaces the brick wall: a stone gate cut by `fractureDocument` (38 irregular pieces), two blasts
  at one pillar foot, runtime shards, collapse with tumbling debris; frames in
  `docs/devlog/media/2026-12-14-shatter-destruction/`. Tuning notes: lintel joints 60 per m², pillar joints 250 per m²,
  mass 40 per m³; the D3 tree load model is sensitive to where shards appear (blasting the other pillar does nothing).
- **Runtime fracture at the hit point (2026-12-14, user feedback: the intact object showed seams; "оно же в рантайме
  должно считаться")**: nothing needs to be pre-cut. When an area blast breaks a chunk, `applyStage` passes the first
  blast that reaches it to `runtimeSplit` (`SplitImpact`); half the Voronoi sites crowd around the impact (focus in
  site units, grid x 32 per box), the focus is saved in `SplitRecord` and `Shards.h` rebuilds the same cells. Direct hits
  stay uniform. Presentation draws an intact chunk as its authored solid geometry (no shrink, no tint); only runtime
  pieces show cracks.
- **Collapse debris settings (2026-12-14)**: `DebrisSettings::brittle` (every detached chunk is its own body, no
  islands), `scatter` (m/s, horizontal spawn speed seeded by the body key), `tumble` (Q8 scale of the seeded spawn
  spin) and `topple` (Q14 rad per tick; `DebrisParams::shape[0]`). Toppling: a body supported by the ground or a
  standing chunk that is not lying on its broadest face turns about a horizontal axis until its thinnest local axis is
  vertical, and only then may rest (`debrisTopple`, same expressions in the GPU twin `dTopple`; bit for bit on Vulkan
  and GLES). It stands in for the missing torque so slabs and panels do not end standing on edge. All default off;
  saved (old saves with debris settings fail to load). `renderHeadlessModelFrame` gained an explicit-camera overload
  (first-person and cinematic captures).
- **Building demo (2026-12-14)**: `examples/destruction/building_demo.cpp` (target `aiverse_shatter_building_demo`,
  ctest `destruction_building_demo`, 330 ticks, fails without a collapse and a broken car). Eight-storey house from
  `generateDocument("building")` plus floor slabs, cut into 521 structural regions (two rows of wall panels per floor,
  8 x 6 columns, 3 x 3 slab pieces per floor, a plinth); generator boxes are clipped to the regions, so the intact
  house is the generator's own geometry. Bond strength = 900 per m² of contact + 1.7 x the load the bond carries in
  the intact building (load paths solved once at authoring time). A car of 9 chunks at the foot. First-person camera,
  shots are camera rays (area damage 230, r 0.75 m) at the car and the ground floor; debris settings brittle, scatter
  3 m/s, tumble 3x, topple 1024. Demo rule (not engine): a body falling faster than 4 m/s onto a standing chunk applies
  area damage of mass x speed / 4, which crushes the car and makes falling floors break the ones below. Candidates for
  the engine: impact damage from debris, and splitting a flying body on impact.

- **Photoreal collapse in the engine renderer (2026-12-14, user: "весь дом из кубов ... полный фотореализм"; "дом
  архитектурно строился на колоннах иногда")**: offline pipeline, no engine change.
  `tools/renderbench/shatter_street.py <dir> --shatter [--frame]` builds the street (procedural PBR textures, shops,
  neighbours) and writes the hero building's boxes (`hero_solids.json`), `layout.json` and `materials.json`;
  `tools/renderbench/fetch_street_car.py` fetches the Khronos CarConcept (CC-BY 4.0, logos blanked).
  `aiverse_shatter_building_demo --layout <dir>/layout.json --export <dir>/export.json <out> 330 0 0` runs SHATTER on
  that building and car (`--layout` places them; `"frame"` builds a column frame: perimeter and interior columns per
  floor, health 420, slabs between the column lines, non-bearing infill panels, open front ground floor; `"debris"`
  overrides scatter/tumble/topple/brittle) and exports every drawn chunk's cell planes and parent and per tick the view,
  the shot and the moving poses. `tools/renderbench/shatter_collapse.py <dir>` cuts the real geometry into those cells
  (boxes split on the region grid; parts outside every region ride on the nearest one and follow the split hierarchy;
  new faces are broken concrete with bent rebar stubs on non-axis faces, glass breaks into its own shards; the car's
  triangles are clipped to its cells) and writes animated glTF (one node per chunk, TRS per tick, scale 0 while not
  drawn), `tour.json` and `scene_collapse.json`. Frame building with scatter 0.5 m/s, tumble 128 pancakes floor by
  floor after the front ground-floor columns are shot (collapse tick 104). renderbench on lavapipe: ~20 min per
  960x540 still with `--freeze-time`; the video (`--video DIR --tour tour.json --video-fps 30`) needs a GPU (Mac).
  GPU-TWIN: exempt for both tools (offline content; the replayed simulation runs the twinned kernels).

- **D9 Realistic frame collapse (2026-12-15, user: "здание разваливается не по вороному, я просил сделать колонны";
  "колонны должны держать конструкцию"; "нужна разная нагрузка для разных мест")**:
  - Shared load (`Settings::sharedLoad`, `loadPathsReference(g, true)`, `loadShare`): a chunk's weight is split over
    all its supports (load / k, remainder to the lowest) instead of one BFS parent; every (child, support) bond is
    checked against its share. Gravity: with heights (quantized chunk bottoms) a neighbour above a chunk is never its
    support (columns carry no tension), and in the tick a chunk left without support from below tears the bonds it
    hangs on. GPU twin: new pass `AccumulateShared` plus the height test in `Bfs` (heights follow the adjacency in the
    graph buffer, `info.y` = directed), Vulkan and GLES bit-exact on random graphs with and without heights.
  - Debris: `DebrisSettings::splitOnDetach` (a detached chunk splits into its runtime Voronoi pieces at once) and
    `splitOnImpact` (m/s: a one-chunk body that stops a fall this fast splits on the next tick; each piece becomes its
    own body at the parent's pose and velocity plus seeded scatter/spin, the parent body expires). Brittle bodies,
    pulverized chunks and split parents drop their bonds (they leaked before and filled the 16384 bond budget).
  - Demo frame building: columns per storey (perimeter + interior), slab cells on every column line, infill only on
    the slab below it (non-bearing), bonds sized by the shared load: column joints x2.5, slab joints 300/m² + x1.3,
    infill 250/m² + x1.2. Loads: corner column 6.5k, edge 12k, interior 24k on the ground floor, falling with height.
    Shots go column by column left to right; the building stands on the rest until the fourth, then the front bays
    drop as a block and break on impact; with splitOnImpact the detached chunks fall without seeded spin/scatter so
    the upper storeys come down as they stood and pancake (collapse tick 93, checksum 13055646878299434874, 330 ticks).
  - Debris fixes found on the Mac video: a resting body woke up only on its own contacts, so one resting on a body
    that split on impact hung in the air (now the bodies above a body that breaks up wake, spreading up the pile);
    two bodies at exactly the same coordinate were both pushed up every tick and flew off (tie now broken by index,
    CPU and GPU twin). Frame demo uses 3 Voronoi sites per split: with 5 the 4096-chunk budget ran out mid-collapse
    and unsplit slabs stacked 5-7 storeys high (Mac video); with 3 the heap is ~2 storeys. Checksum 17540257671741035078.
  - Native/MCP/skill: `applySettingsJson` (Asset.h) for `Settings`/`DebrisSettings`, MCP `destruction_preview`
    `"settings"`, skill `skills/world/aiverse-shatter/SKILL.md`.

- **D10 A lost column drops only its bay (2026-12-15, user: "Где вороной? Почему снова здание все падает кубами?
  Почему из-за одной колонны падает все здание?")**. Causes found with the demo's static replay
  (`AIVERSE_SHATTER_ANALYZE=<region id>[,...]` on `aiverse_shatter_building_demo --layout`): (1) a slab that lost a
  column still stood on the far column as a cantilever (supports are topological, no moment); (2) columns of the
  storey above "stood" on infill panels of the same height, so a lost bay hung its whole column on the walls of
  the neighbouring bays; (3) all overloaded bonds of a tick were cut at once, so the load of a slab whose own joints
  were about to give was first passed on to the next columns and cut those too; (4) a shot column split into pieces
  whose top stub was in the same breadth-first layer as the slab over it, so it was not counted as a support;
  (5) falling debris hit neighbouring columns with area damage (demo crush rule); (6) detached slabs stayed on the
  0.3 m ledge of the column next to the lost one (debris contact rested on it).
  - Supports strictly from below (`canSupport`: `height[j] < height[i]`); with heights the level is the longest
    support chain and every supported neighbour below is a support (`supports()`); GPU: `Bfs` raises levels (reads
    L or L+1), `Parent` pass picks the lowest support.
  - Bending (`Settings::bendingLoad`, needs `sharedLoad`; JSON `"bendingLoad"`): a chunk's load acts at its load centre
    (own mass at the box centre, each share of a chunk on it at the middle of their contact patch); when that centre
    is outside the hull of the support patches (16 plan directions, <= 2 % short), the moment load x distance is carried
    by the support joints over the chunk's height: share + M / (k h) per support bond. Boxes come with the load graph.
  - `loadStage` severs per round only joints with stress/strength >= half of the worst ratio and solves again (<= 64
    rounds per tick): the weak joint next to a lost support gives first.
  - Debris overhang: a body on top of a box or resting body whose footprint does not reach under its centre gets a
    slide-off speed (4 ticks of gravity) and a tipping spin instead of resting (CPU and GPU twin `kContact`).
  - Budgets raised: FRACTURE `kMaxMembers` 4096 -> 16384, `kMaxBonds` 16384 -> 65536 (split parents still count),
    `kMaxDebrisBodies` 4096 -> 16384 (three columns hit 4096 and the late slabs could not split; 450 ticks take 27 s on CPU);
    frame demo now 6 Voronoi pieces per split, burst of 8 shots per column, `"shootColumns": [i...]` picks columns,
    falling debris crushes only the chunk under its centre (frame layout). One column (index 3): the bay above it
    (column chain, infill on both sides, two slab cells per storey) falls and breaks into ~2600 pieces, the rest of
    the building stands (424 of 618 chunks stand after three columns; 369 after all seven front columns: the front
    bays peel off, the back half stands on the interior columns).
  - Tests: `destruction_load` (longest chains with a stub, bending on a diagonal slab, a bay over a lost column with
    and without bending), `destruction_debris` (overhang slides off a post, a centred slab rests); Vulkan and GLES
    twins bit-exact incl. the new `Bend` pass (lavapipe / llvmpipe).
