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
| Load paths + island labelling (`Load.h` `loadPathsReference`) | D3 | `GpuDestructionLoad.h`, catalog `destruction.load_paths` | bit for bit in both modes (integer BFS + atomic sums) |
| Deterministic debris integrator (`Debris.h` `debrisStepReference`) | D4 | `GpuDestructionDebris.h`, catalog `destruction.debris` | bit for bit in both modes (int32 kinematics, truncating division) |
| Debris islands, spawn/expiry (`Destruction.h` `debrisStage`) | D4 | exempt: bookkeeping, part of `destruction.core` | — |
| Box3D debris bridge, float mode (`engine/physics/DestructionDebris.h`) | D4 | exempt: I/O glue between owners; motion is Box3D's | — |
| Runtime Voronoi split | D5 | planned | bit for bit (deterministic), tolerance (float) |
| Interior faces / UV generation | D6 | planned | tolerance |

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
  `engine/physics/DestructionDebris.h` (ignored in the deterministic build). Cosmetic destructibles get no bodies.
  Dirty region grows on rest and expiry, not while bodies fly.
