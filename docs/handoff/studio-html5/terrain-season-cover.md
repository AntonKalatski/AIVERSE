# Terrain seasonal bindings in HTML Studio

Branch `claude/taiga-engine-hooks`, commit `51076d5fc0895b836a8b44863c1dcb215dcaf76a`.
The branch merged main `67f600ec70` in `b323ed8343` before this stage.

## Editing

On a map, open Terrain → Seasonal cover. Select snow and ice fields independently.
A shared field can give a direct amount or hold a threshold for PHYSIS. The two
numeric inputs are snow lift in metres and the allowed rise of the lake. The
simulation still owns the live values. Applying saves one project history step
in game.json. Off clears a field binding. Use map_save for changes to painted fields.

- `apps/editor/core/TerrainDetailOps.cpp` uses mapFieldDefs and set_manifest.
  The getter resolves split rules and project overrides. The setter validates
  shared field names, modes, lift and rise before saving. Existing ice settings
  and a string water mode survive edits.
- `apps/studio-native/StudioTools.h` registers both operations for Terrain.
  `apps/studio-web/src/panels/toolPanels.ts`, `ToolPanel.tsx` and
  `TerrainSeasonInspector.tsx` use the existing typed studio.ops / studio.op
  bridge with expectedProject on submit. This is a form built from Studio UI
  controls. There is no physical input mapping, new panel or bridge method.
- `engine/view/game/GameTerrainLook.cpp` reads an explicit amount override
  and preserves inherited water mode and renderer for a floodMax-only edit.
  `tools/mcp/audit_registry.py` requires both operations.

## Verification

- `tests/terrain_season_mcp.py` ran on the standalone native server. It verifies
  seven invalid edits, readback, undo/redo, field paint, save, reopen and unbind.
  The registry has 728 operations and all 36 required groups passed.
- `tests/terrain_season_studio.py` ran against the background macOS HTML Studio
  host and a new project. editor_ui selected four dropdowns. editor_ui_state
  confirmed their values. view_screenshot captured only the Studio window.
  The connected MCP setter persisted the choices. Native automation does not
  press an ordinary submit button. The capture is
  `docs/devlog/media/2026-12-16-terraweave-seasonal-cover/04.png`.
- `apps/studio-web/tests/terrainSeasonForm.mjs` mounted the actual React form
  in Chromium with a test bridge. It clicked Apply, checked a rejected rise
  above 10 m, a simulated stale-project error, the complete numeric payload
  and exactly one refresh on success. Run from the Studio web package with
  Playwright available to Node. Native storage was tested separately above.
- Eight design system and three content layout tests passed. The frontend used
  a private staging tree, existing dependencies and the project asset layout.
  The native host used cached release objects and freshly compiled terrain ops,
  StudioSession and terrain view sources. This is focused QA, not a clean
  whole-application rebuild. Report in `docs/evidence/terrain-season-50.json`.

Next include the registered CTests in the integrator's merged-tree suite.
No publication, PR, push, CI or change to main from this branch.
