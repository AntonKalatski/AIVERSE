---
name: aiverse-shatter
description: Use AIVERSE SHATTER for full destructibility - buildings, walls, props and vehicles that break at the hit point into Voronoi pieces, carry load through columns and slabs, collapse when supports fail and fall as deterministic debris.
---
# SHATTER — destruction

## When to activate
Anything that must break in the game: shooting or blowing up walls, cutting columns until a building collapses,
crushing a car, breakable props. SHATTER owns chunks, bonds, damage, load, runtime Voronoi fracture and debris.
For the support graph alone see `aiverse-fracture`; for legacy box structures (`StructureDestruction`) and
breakables, `engine/destruction/Adapters.h` imports them into SHATTER.

## Canonical code and API
- ECS core: `engine/destruction/Destruction.h`. `destruction::install(sim)` once in `Simulation::setup`.
  Components: `Destructible`, `Chunk`, `fracture::Member`/`Bond`, `Breakage`, `SplitPiece`, `DebrisBody`,
  `DebrisPiece`; world settings `Settings` and `DebrisSettings` on the root entity.
- Build by hand: `createDestructible`, `addChunk`, `addBond`; or from an asset: `parseAsset` + `instantiate`
  (`engine/destruction/Asset.h`, file `models/<name>.destruction.json`).
- Damage: `applyDamage(world, {key, chunk, amount})`, `applyAreaDamage(world, {key, centre, radius, amount})`.
  Keys grow strictly. A broken chunk splits at the hit point into Voronoi pieces (`RuntimeFracture` on the owner).
- Read back: `chunkBox(world, chunk)` (current box, moved with its debris body), `stats(world)`,
  `dirtyRegion(world)` (rebuild collision / navmesh / visibility there), `Breakage`/`Collapse` events.
- Settings as JSON: `applySettingsJson(world, json, &why)`; unknown keys and out-of-range values are refused and
  nothing changes.
- Shards for rendering: `engine/destruction/Shards.h` (exact convex pieces, interior faces, UVs).
- Network: `engine/destruction/Net.h` (lockstep damage commands, server view/diff). Float mode: Box3D bodies via
  `engine/destruction/DestructionDebris.h` (`DebrisSettings::external`).
- GPU twins (bit-exact): `GpuDestructionLoad.h` (area damage, load paths incl. shared load and bending),
  `GpuDestructionDebris.h` (debris tick), runtime split kernel.

## Realistic buildings (columns, load, collapse)
1. Model load-bearing parts as their own chunks: columns per storey, slab cells between column lines, walls as
   non-bearing infill (bond an infill panel only to the slab under it and the columns beside it).
2. `Settings::sharedLoad = true`: each chunk's weight is shared over all its supports and supports act only from
   below (a slab never hangs from the column above). Columns then carry different loads by place (corner < edge <
   interior, less on upper storeys). A chunk left without support from below tears its bonds and falls.
   Add `Settings::bendingLoad = true` (JSON `"bendingLoad": true`): a slab held only at one edge (its column gone,
   the column above still standing on that corner) carries the moment in its joints and tears, so the bay over a
   lost column falls and the neighbouring bays stand. Overloaded joints give worst-first within the tick.
3. Size bond strength from the intact load: `loadPathsReference(graph, true)` + `loadShare(graph, result, i, j)`;
   strength = area x base + (share + bending) x safety, bending from `bendingStress(graph, result)` (graph boxes in Q8). Give columns a larger reserve (x2.5) than slab joints (x1.3) so a bay
   drops when its column goes but the rest stands. See `examples/destruction/building_demo.cpp` (frame layout).
4. Debris: `brittle = true` (one body per chunk) and `splitOnImpact` (m/s, e.g. 3): the storeys above fall as they
   stood and break into Voronoi pieces where they land; `splitOnDetach` breaks a chunk as soon as it loses support.
   `scatter` (m/s), `tumble` (Q8) and `topple` (Q14 rad/tick) shape the heap.
5. Budgets: 16384 chunks (split parents stay as entities), 65536 bonds, 4096 standing chunks in the load solve,
   `maxBodies` up to 4096. 6 `pieces` per split fit a 600-chunk building.

## Agent workflow (MCP / modeling CLI)
1. `destruction_bake {"name", "node", ...}` — fracture a modeled object into `models/<name>.destruction.json`.
2. `destruction_inspect {"name"}` — chunks, bonds, anchors, warnings.
3. `destruction_preview {"name", "shots": [{chunk, amount} | {at:[x,y,z], radius, amount}], "ticks",
   "runtimeFracture": {...}, "settings": {"sharedLoad": true, "bendingLoad": true, "debris": {"brittle": true, "splitOnImpact": 3}}}`
   — headless run with the game's tick: chunk states, split pieces, debris bodies, checksum. Adjust and repeat.

## Determinism and checks
Integer kernels; the deterministic numeric mode compares bit for bit (lockstep, replays). Tests:
`ctest -R ^destruction`, GPU twins in `aiverse_compute_gpu_vulkan` / `_gles` (Metal on the Mac gate).
Owner rules and stage log: `docs/agents/destruction.md`.
