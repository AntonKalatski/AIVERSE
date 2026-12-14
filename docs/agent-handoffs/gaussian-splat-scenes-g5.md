# Gaussian splat scenes — G5 handoff (scene component, client draw, MCP, Studio, demo)

Stage commit: `f7edb6a6` on `claude/project-thread-gn64qd` (on top of G4 `874aebc7`). Main is frozen until the
v4.1.0 tag: G4 and G5 are NOT in main yet; land them with one squash after the freeze.
Area doc: docs/splats.md ("Scenes with scans (G5)").

## What changed
- `engine/render/splat/SplatComponents.h`: ECS `SplatScene` (schema `aiverse.splat.scene` v1; path, offset mm,
  yaw/pitch/roll millidegrees, scale and LOD bias permille, visible), `registerSplatComponents`, `splatSceneLocal`.
- `SplatSceneDocument.h`: map/Studio `components.SplatScene` read/write (path must be content-relative).
  `engine/game/GameCore.cpp` registers the component when a map uses it and adds it per entity.
- `apps/client/ClientSplats.h/.cpp` (+ GameClient wiring, CMake): scan read and decoded off the frame thread
  (`std::async`, synchronous on Emscripten), one draw instance per entity with the file's chunk table, drawn after
  `fx_->drawModels` (between beginScene and render) with entity position/facing times `splatSceneLocal`.
- `SplatPreview.h`: CPU orbit preview composed from the reference path (no new algorithm).
- `apps/editor/core/SplatOps.h/.cpp`: MCP `splat_list`, `splat_info`, `splat_convert`, `splat_preview`,
  `splat_place` (entity_place + entity_update; keeps the object's other components).
- Studio: window `splats` ("Scans", Look workspace, render group) `apps/studio-web/src/panels/SplatPanel.tsx`.
- Skill `skills/visuals/aiverse-splats/SKILL.md` (+ catalog.py entry, catalog.json regenerated).
- Demo `demos/splat-scene` (synthetic garden from `tools/splat/make_demo_scan.py`, `.aspl` 543 KB) + soldier.
- Tests: `splat_scene` (C++), `splat_ops` (Python over aiversemcp, CTest label SPLAT;MCP).

## Evidence (Linux cloud)
- docs/evidence/gaussian-splat-scenes-g5-scene.*: component archive round trip, schema, document + 10 refusals,
  transform, preview colours.
- docs/evidence/gaussian-splat-scenes-g5-ops.*: MCP end to end on the demo (list skips mesh .ply, info 40 000
  splats / 157 chunks, convert, preview base64 + file, place new + existing keeping components, map_save, refusals).
- docs/evidence/gaussian-splat-scenes-g5-client.* + `-client.png`: AiverseGame on Vulkan (lavapipe) under Xvfb,
  240 frames: the scan drawn in the map with the soldier model standing in it; the evidence frame is pixel-identical
  to an earlier manual run.
- check_layers OK, check_twin_catalog OK, numeric mode OK; gcc/clang -Wall -Wextra -Wpedantic -Werror -DNDEBUG
  clean for ClientSplats.cpp, SplatOps.cpp, GameCore.cpp. Studio: tsc --noEmit clean, test:dock 96/96.

## Not run
- Studio window not captured in a running Studio; Metal, Windows, Android, web build of the client path.

## Next
- G6: depth from alpha (scan occludes meshes), mesh shadows on scans, light probe from a scan, proxy mesh (+ twin).
- G4 leftovers: compaction before the sort, chunk streaming from .aspl.
