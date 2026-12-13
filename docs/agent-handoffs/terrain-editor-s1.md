# terrain-editor — stage 1 handoff (4.1.0)

Owner: world. Branch `claude/project-thread-pw5q8w`, code commit `bf063964` (base main `377b9384`).
User guide: docs/terrain-editor.md. Manifest: docs/features/terrain-editor.json.

## What existed before

Studio already had the Terrain panel Scene brush (Sculpt, Open world, Paint, Objects) on InputFlow scene contexts,
one History step per stroke, and MCP ops terrain_sculpt / terrain_paint_material / entity_place. Missing: a shared
engine kernel (the dab code lived in apps/editor), a GPU twin, a vegetation brush with placement rules and erase, and
terrain edits on pause in MARKUP.

## What this stage adds

- `engine/world/TerrainBrush.h`: sculpt (raise, lower, smooth, flatten, noise, set, erode, stamp) and splat paint,
  moved verbatim from `apps/editor/core/TerrainDetailOps.cpp`; the editor now calls it.
- `engine/world/GpuTerrainBrush.h`: GPU twin (one GLSL/MSL body per kernel: target, sculpt, copy, splat). Catalog
  rows `world.terrain_sculpt`, `world.terrain_splat` (Tolerance: one height step, one splat step).
- `engine/world/TerrainScatter.h` + `apps/editor/core/TerrainScatterOps.cpp` (op `terrain_scatter`), exempt row
  `world.terrain_scatter`. Studio brush kind `scatter` ("Vegetation") in StudioSession + SceneBrushBar.
- `engine/livepatch/TerrainPatch.h`: Kind Logic target `terrain`; GameClient `currentLivePatchTerrain` /
  `installLivePatchTerrain` (view detail surface swap; heightfield-simulation maps refuse height changes, paint only);
  MARKUP task text lists the target and map size.

## Tests actually run (Linux x86_64, Debug, this container)

- CTest `terrain_brush`: 320 sculpt dabs and 200 splat dabs bit-identical to the frozen editor code; scatter rules;
  payload parsing. PASS.
- CTest `livepatch_terrain`: Session stage / preview / rollback / accept, refusals, kernel equality. PASS.
- CTest `compute_gpu_vulkan` (lavapipe) and `compute_gpu_gles` (llvmpipe): terrain brush fixture, 0 of 100,104 samples
  differ for every op and splat paint. PASS. Record: docs/evidence/terrain-editor-bf063964.json.
- `numeric_mode_debt` PASS; `tools/layers/check_layers.py` OK; `check_engine_genre_free.py` no new hits.
- MARKUP end to end (AiverseGame Debug with bridge flags, Xvfb, `--gfx vulkan`, real run_bridge.py, scripted agent
  `e2e_agent.py --kind Logic --target terrain --payload-file <strokes>`): paused, marked, sent, agent proposal
  received, preview verified on the refreshed paused frame, Accept, receipt `accepted` on the bridge.
  Frame: docs/evidence/terrain-editor-markup-before-after.png.
- MCP over stdio (aiversemcp --no-editor): terrain_detail, terrain_sculpt, terrain_paint_material, terrain_scatter
  add/erase, map_save; the saved map opened in AiverseGame. Frame: docs/evidence/terrain-editor-scatter-in-game.png.
- Studio web `tsc --noEmit` clean; `apps/studio-native/StudioSession.cpp` `g++ -fsyntax-only` clean.

Not run: Studio host (not buildable on Linux), Mac quick gate, Metal twin, phones, full `aiverse_tests` (does not
compile on main: tests/geometry/runtime.inc includes the old tools/modeling path). `compute_twin_catalog` fails on
main for libraries/modeling/AssetPack (not this feature).

## Next

Mac: Studio Vegetation brush visual check and `compute_gpu_metal`. Optional later: use the GPU twin from Studio for
large brushes through ComputePolicy; vegetation density masks for TerraWeave forest overlays.
