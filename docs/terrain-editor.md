# Terrain editor (Studio, MCP, MARKUP on pause)

Shape the ground, paint its materials and plant vegetation and props by brush, in Studio, from an agent through MCP,
and on a paused game in MARKUP without a rebuild. One brush kernel serves all three, so an edit looks the same
wherever it was made. The brushes work on any flat map (strategy, shooter, city, sandbox).

Target release: 4.1.0. Feature manifest: `docs/features/terrain-editor.json`.

## In Studio

Open the **Terrain** panel and arm the Scene brush. Tools:

| Tool | What it does | Op behind it |
|---|---|---|
| Sculpt | raise, lower, smooth, flatten, set height (with height picker), noise, erode, stamp (crater, mesa, dunes, rocks or a PNG) | `terrain_sculpt` |
| Open world | sparse TerraWeave chunks: create, raise, lower | `terraweave_sparse_paint` |
| Paint | material layers 0..3 into the detail splat, or per-cell materials on the base grid | `terrain_paint_material`, `terrain_material` |
| Vegetation | trees, bushes, rocks or any object types: density, minimum spacing, slope and height rules, random rotation and scale; Erase | `terrain_scatter` |
| Objects | one type per dab in a sunflower cluster | `entity_place` |

Input goes through InputFlow (the Scene viewport's edit and shortcut contexts): drag paints, Alt+drag orbits,
`[` / `]` resize, Shift inverts (raise/lower, add/erase), Esc puts the brush down. Each stroke is one History step
(Undo / Redo), however many dabs it has.

Vegetation brush settings: **Types** (pick several: one is chosen per object, deterministic), **Density** (objects per
100 square units before the rules), **Min spacing** (also kept to objects already on the map), **Max slope** (degrees),
**Min / Max height** (ground band), **Scale min / max**, **Random rotation**. Placed objects are ordinary map entities
with `components.Transform` yaw / scale, so they save, load, play and edit like any other object. Trees and rocks made
by the modeling generators are ordinary types and scatter the same way.

## For agents (MCP)

Every Studio tool is an MCP op with the same parameters:

```json
{"op": "terrain_sculpt", "params": {"op": "raise", "x": 40, "y": 32, "radius": 6, "strength": 1.5, "hardness": 0.3}}
{"op": "terrain_paint_material", "params": {"x": 40, "y": 32, "radius": 5, "layer": 2, "strength": 0.8}}
{"op": "terrain_scatter", "params": {"x": 40, "z": 32, "radius": 12, "types": ["pine", "birch"], "density": 6,
  "spacing": 2.5, "maxSlope": 30, "scaleMin": 0.8, "scaleMax": 1.3, "seed": 7}}
{"op": "terrain_scatter", "params": {"x": 40, "z": 32, "radius": 4, "mode": "erase", "types": ["pine"]}}
```

Check the result with `view_screenshot` and `map_validate`. Each call is one undo step.

## On pause in MARKUP (no rebuild)

The game's Debug build accepts terrain strokes as a LivePatch on the paused frame: Kind `Logic`, target `terrain`.
The paused screenshot shows the new ground at once; Accept keeps it, Rollback restores the exact previous terrain.

```json
{"strokes": [
  {"tool": "sculpt", "op": "flatten", "points": [[30, 20], [32, 21], [34, 22]], "radius": 4, "strength": 0.8},
  {"tool": "sculpt", "op": "stamp", "stamp": "crater", "points": [[50, 40]], "radius": 6, "strength": 2},
  {"tool": "paint", "layer": 1, "points": [[30, 20], [34, 22]], "radius": 3, "strength": 0.9, "hardness": 0.2}
]}
```

- x, z and radius are in map cells; strength as in Studio. Up to 64 strokes of 512 points; stamps are the built-in
  ones (no file access from a packet).
- The MARKUP task text lists the target and the map size.
- New vegetation and props on pause: Kind Object edits or Kind Logic target `types` with `spawn` (already in MARKUP).
- Maps whose simulation uses the heightfield (`rules.terrain.model: "heightfield"`): units stand on the heights, so
  on pause only material paint is accepted; heights there are edited in Studio and saved with the map.
- Network matches refuse LivePatch edits (as for every other kind).
- To keep a paused edit, repeat the same strokes in Studio (or through MCP) and save the map: the result is the same
  because the kernel is the same.

## Code

| Piece | Where |
|---|---|
| Brush kernel (CPU reference) | `engine/world/TerrainBrush.h` |
| GPU twin (Vulkan / GLES / Metal) | `engine/world/GpuTerrainBrush.h`; catalog `world.terrain_sculpt`, `world.terrain_splat` (Tolerance: one height step, one splat step) |
| Scatter placement | `engine/world/TerrainScatter.h` (`world.terrain_scatter`, exempt: order-dependent, at most 1,024 candidates per dab) |
| Editor ops | `apps/editor/core/TerrainDetailOps.cpp`, `apps/editor/core/TerrainScatterOps.cpp` |
| Studio brush | `apps/studio-native/StudioSession.cpp` (`strokeDabImpl`), `apps/studio-web/src/panels/SceneBrushBar.tsx` |
| MARKUP / LivePatch | `engine/livepatch/TerrainPatch.h`, `apps/client/GameClientLivePatch.cpp` |
| Tests | CTest `terrain_brush` (kernel bit-identical to the old editor code, scatter rules, patch payloads), `compute_gpu_vulkan` / `compute_gpu_gles` / `compute_gpu_metal` (twin parity) |

The kernel was moved, not rewritten: the editor's results are bit-identical to before (the test keeps a frozen copy
of the old functions).
