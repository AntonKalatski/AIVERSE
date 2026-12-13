# modeling-sculpt — brush sculpting in Studio (4.1.0)

Owner: studio. Branch `claude/project-thread-gi5qwb` (from main `06ba516f`, modeling library M0–M8). Roadmap
`studio/modeling-sculpt`, target 4.1.0. Manifest `docs/features/modeling-sculpt.json`.

## Stage 1 — brushes, symmetry, mask, GPU twin, MCP, Studio tool

Code commit `bd7560d990` (see `git show --stat bd7560d990` for the exact paths).

- `libraries/include/aiverselib/modeling/Sculpt.h` (new, header-only CPU reference): `SculptStroke` → `sculptDabs`
  (spacing × radius along the polyline, pressure and normal interpolated, mirrored copies per symmetry axis with a
  half-space clip so each vertex is moved by one dab of a mirrored set), `sculptDab` (pull/push, smooth, flatten,
  mask, mask invert/clear on float4 position + mask over `MeshTopology` from MeshOps.h), `sculptApply`.
- `libraries/include/aiverselib/modeling/GpuSculpt.h` (new): GPU twin, one body for Vulkan / GLES 3.1 / Metal, one
  dispatch per dab, ping-pong buffers. Catalog `modeling.sculpt` (Tolerance) in `engine/compute/ComputeTwinCatalog.h`.
- `libraries/include/aiverselib/modeling/SculptDocument.h`, `libraries/modeling/Sculpt.cpp` (new): stroke JSON,
  `sculpt` modifier replay (hooked into `modifier()` in Geometry.cpp, listed in the catalog in Document.cpp),
  `sculptDocument` (append to the trailing sculpt modifier), `sculptScreenStroke` (preview points → node-local surface
  points through `pickModel`; `radiusView` → node-local radius).
- MCP `modeling_sculpt` (`apps/editor/core/ModelingOps.cpp`), allowlisted for the Studio `modeling` panel
  (`apps/studio-native/StudioTools.h`).
- InputFlow (`apps/studio-native/StudioPanelInput.h`, `StudioPanelInputHost.h`, `apps/studio-web/src/ui/panelInput.ts`,
  `types.ts`): optional sample field `pressure` (pens only; DOM forwards `PointerEvent.pressure`), action `Pressure`
  bound to the absolute pointer axis `MouseAxis` code 2 (mapping id 16); pen strokes carry it as `amount` on
  dragStart/drag/dragEnd. Mouse behaviour and existing events are unchanged (amount stays 0).
- Studio web: `apps/studio-web/src/panels/ModelingSculpt.tsx` (new controls), Workbench tool `Sculpt` in
  `ModelingWorkbench.tsx` (stroke overlay, one `modeling_sculpt` per stroke or click, undo/redo through InputFlow,
  mask buttons, show mask, prepare mesh = remesh modifier).
- Docs: `docs/modeling.md` "Sculpting (4.1.0)", `docs/compute-gpu.md`, skill `aiverse-modeling`.
- Reuse check: VIVID `studio.humanSculpt*` is a face landmark morph for digital humans, not a mesh brush; MeshOps.h
  topology and the M6 picking are reused.

## Tests (real, Linux GCC Release, container)

Before the commit, on the same sources (built from the c1zkqs tip, identical sculpt code):
- `aiverse_modeling_sculpt_tests`: PASS (41 checks: dab spacing and mirrors, pull/push amounts, far vertices fixed,
  determinism, arc accumulation, smooth lowers a bump, flatten, mask/unmask/invert/clear, showMask tint, x symmetry
  equal halves, document append / new modifier / JSON round trip / errors, preview stroke pick with pressure and
  radiusView, dab budget).
- `aiverse_compute_gpu_vulkan` (lavapipe) and `aiverse_compute_gpu_gles` (llvmpipe, `EGL_PLATFORM=surfaceless`):
  `modeling sculpt: 6050 vertices, 475 dabs, 1293 moved, max error 0, mask error 0`, `COMPUTE GPU twins PASS`.
- `studio_panel_input` sources compiled by hand with the CMake target's file list
  (`g++ -std=c++20 -I. apps/studio-native/tests/StudioPanelInputTests.cpp engine/data/Json.cpp engine/core/Fixed.cpp
  apps/editor/EditorSpeech.cpp`; the Studio CMake subtree is not configured on Linux): PASS incl. the pen case.
- Studio web `npx tsc --noEmit` and `npm run build`: PASS.
- Static: `check_twin_catalog.py` OK (76), `check_numeric_mode.py` ok, `check_layers.py` OK, genre guard unchanged.

Evidence on the committed tree `ecd32b2c` (code `bd7560d990` + manifest/handoff):
- `docs/evidence/modeling-sculpt-s1-ecd32b2c.json`: ctest `modeling|model_inspector|surface_proxy|compute_gpu_vulkan|
  compute_gpu_gles` 17/17 PASS (modeling_sculpt, modeling_authoring with the MCP sculpt/undo checks, GPU fixture).
- `docs/evidence/modeling-sculpt-s1-mcp-ecd32b2c.json`: `tools/mcp/audit_registry.py` on the built aiversemcp,
  `modeling_sculpt` registered.
- `docs/evidence/modeling-sculpt-s1-panel-input-ecd32b2c.json`: studio_panel_input sources with the pen case PASS.
- `compute_twin_catalog` FAILS on clean main `06ba516f` too: `engine/render/ModelTextureBudget.h` has an exempt marker
  but no catalog entry (another thread's file). The `modeling.sculpt` entry passes the checker (76 algorithms) on the
  c1zkqs base before that file arrived.

NOT RUN here: `compute_gpu_metal`, Studio native build and live WebView sculpting, pen hardware, Windows, Android.

## Next

Mac run through the coordinator (ctest modeling|studio_panel_input|compute_gpu_metal, live Sculpt tool, frames for
the devlog), then squash into main with the devlog entry and `modeling-sculpt` → done. Later ideas: field (SDF)
sculpting before meshing, dynamic topology, incremental replay cache for long stroke lists.

## Stage 1b — main merged in (0f85efab)

Merged `origin/main` (asset packs 377b9384, Mac-gate fixes f02db8d1) into the branch; conflicts only in
`docs/modeling.md` and `docs/agents/feature-policy.json` (both sides kept). Re-recorded on the merged tree:
`docs/evidence/modeling-sculpt-s1-merged-0f85efab.json` (19/19 PASS incl. the new modeling_asset_pack),
`modeling-sculpt-s1-mcp-0f85efab.json`, `modeling-sculpt-s1-panel-input-0f85efab.json`. `compute_twin_catalog` fails on
main for `libraries/modeling/AssetPack.cpp` (exempt marker, no catalog line; asset-pack thread notified via the
coordinator). Next unchanged: Mac run and frames, then squash with the devlog entry.

## Stage 2 — Mac live check fixes (workbench input, node choice)

Mac live run (0f85efab, Metal): Sculpt tab shown but clicks and strokes did nothing (revision stayed 1); in Orbit a
click did not pick either; mask / prepare buttons stayed disabled with no picked node.
- Cause: `ModelingWorkbench` re-created `run` whenever the parent re-rendered (ToolPanel passes an inline
  `onChanged`), so the InputFlow effect (deps `[name, run]`) detached and re-attached the panel input on every parent
  render; detach cancels the gesture, so presses never completed. M6 picking/gizmos had the same defect. Fix: keep
  `onChanged` in a ref, `run` has no deps, the input stays attached per model.
- Sculpt controls get a **Node** list (nodes with their own geometry); the target defaults to the chosen node, then
  the picked node, then the first such node, so mask / show mask / prepare mesh work without a preview hit. Strokes
  restrict to the chosen node only after the user picks one in the list (otherwise the first hit).
- Files: `apps/studio-web/src/panels/ModelingWorkbench.tsx`, `apps/studio-web/src/panels/ModelingSculpt.tsx`.
- Checks: `npx tsc --noEmit` and `npm run build` PASS. NOT RUN: live WebView (Mac recheck requested).

## Stage 2b — main merged again (c71bffc0), evidence, landing

Merged origin/main (curves, edges, texture bake, image/text, generators, asset packs and many engine commits).
Conflicts in CMakeLists.txt, StudioTools.h, ComputeTwinCatalog.h, Document.cpp, Geometry.cpp, compute_gpu_fixture.h,
ModelingWorkbench.tsx/.css, modeling.cpp, docs and skill: both sides kept (sculpt entries added to main's lists).
Evidence on c71bffc0: `docs/evidence/modeling-sculpt-s2-c71bffc0.json` (ctest 25/25 PASS),
`modeling-sculpt-s2-mcp-c71bffc0.json`, `modeling-sculpt-s2-panel-input-c71bffc0.json`. `compute_twin_catalog`
fails on clean origin/main for `engine/compute/GpuFixedPoint.h` (moved by the layers commit; not this feature).
Roadmap `modeling-sculpt` set to in-progress; it flips to done with the devlog entry once the Mac recheck gives real
frames of the working Sculpt tool. User approved landing without a card (2026-12-12 22:50 UTC, "Вливай без
разрешения").

## Stage 3 — Mac recheck fixes on main 816566bc

Mac recheck (Debug, Metal, showcase ball): Node list, Prepare mesh, all brushes, mask and Mirror X worked. Open:
- Cmd+Z in Sculpt: "This operation is not available in Studio panels: modeling_undo". Fix: `modeling_undo` and
  `modeling_redo` added to the Modeling panel allowlist (`apps/studio-native/StudioTools.h`); the panel already sent
  them for InputFlow Undo/Redo in every tool.
- Orbit pick "selects nothing": the pick result was shown only as a hint line below the preview (off-screen in the
  Mac window). The preview now shows a marker at the clicked point (while the view is unchanged) and a
  "Selected: <node>" / "No face under the cursor" label on the preview (`ModelingWorkbench.tsx/.css`).
- Mirror X looked weaker on the left: checked numerically on a remeshed (Prepare mesh) ball with a stroke drawn from
  the default view (yaw .65, pitch .4): max growth +x 0.04951, -x 0.04949. The difference is the oblique view (the
  mirrored side faces away). New check in `tests/modeling/sculpt.cpp` (43 checks).
- First quick stroke lost: the host input path gives dragStart/drag/dragEnd for a fresh owner with a 5-sample stroke
  in one or several batches (probe against `StudioPanelInput`). Most likely the Studio window was not focused yet:
  `studio.panelInput` cancels gestures from an unfocused WebView by design. Not changed; Mac recheck to confirm.
Evidence on 7458abb8: `docs/evidence/modeling-sculpt-s3-7458abb8.json` (ctest 23/23 PASS). `npx tsc --noEmit`,
`npm run build` PASS; numeric mode debt ok. NOT RUN: live WebView (Mac recheck requested).

## Stage 4 — instant click selects (Mac recheck of 6da56009)

Mac recheck: pick marker and label, Cmd+Z / Cmd+Shift+Z (r15 push, r16 undo, r17 redo) and a quick stroke after
focusing the window all work. Open: an instant click (pointer move, down and up in one frame) picked nothing.
- Cause: `StudioPanelInput` summed `PointerMotion` into the press travel, including the jump to the press point that
  arrives with the press sample, so an instant click after a hover elsewhere became a tiny drag (Orbit) and no
  `select`. Fix: travel is the largest distance from the press point (`apps/studio-native/StudioPanelInput.h`).
  Regression case in `apps/studio-native/tests/StudioPanelInputTests.cpp` (hover at 90,90, then down+up at 160,120
  in one batch -> select at 160,120); the old code gave dragStart/drag/dragEnd for that input.
- Undo/redo as new revisions is by design: `modeling_undo`/`modeling_redo` swap documents and revisions always
  increase (expectedRevision locking).
Checks: studio_panel_input built by hand (g++ test + Json.cpp + Fixed.cpp + EditorSpeech.cpp) PASS, see
`docs/evidence/modeling-sculpt-s4-panel-input-52e8fd6e.json`. NOT RUN: live WebView (Mac recheck requested).

## Stage 5 — instant click, DOM side (Mac recheck of 4730eda9)

Mac: an instant click (down and up in one input poll, even with no cursor move) still picked nothing; a 0.15 s click
did. The host path gives `select` for that input, so the press was lost in the DOM capture.
- Cause (likely; WebKit behaviour, not observed directly here): WebKit on macOS fills `PointerEvent.buttons` from the
  current device state, so when the release is already queued, `pointerdown` reports buttons 0. The transport then sent
  buttons 0, 0 and the host never saw a press. Fix: `pointerdown` keeps the bit of its own `button`
  (`apps/studio-web/src/ui/panelInput.ts`); the host still resolves the action.
- Regression case in `apps/studio-web/tests/markupPanelInput.test.mjs` (pointerdown and pointerup both with buttons 0
  -> samples buttons 1 then 0); fails on the old code, passes now. `npm run test:scene` 55/55, `tsc` PASS, see
  `docs/evidence/modeling-sculpt-s5-web-e7ad58f1.json`. NOT RUN: live WebView (Mac recheck requested).

## Stage 6 — Mac confirmed, devlog and roadmap

Mac on main 66d390a3: instant clicks pick (triangle 224126, then 232041); no other sculpt remarks. Devlog entry
`docs/devlog/entries/2026-12-13-modeling-sculpt.json` with the Mac Studio frames (mask, sculpted ball) in
`docs/devlog/media/2026-12-13-modeling-sculpt/`; roadmap `modeling-sculpt` done (2026-12-13); live feed regenerated;
`tools/site/build.py check` 0 errors. Manifest checks studio and publishing set to pass. Remaining not_run:
performance and platforms (no device runs beyond Mac Studio). Feature complete.
