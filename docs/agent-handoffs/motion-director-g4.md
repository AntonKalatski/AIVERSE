# Motion Director — stage G4 handoff (2026-12-12): Studio panel and generic sequencer

Branch `claude/project-thread-jxw6nw`. Area file: `docs/agents/motionweave.md` (Motion Director, "Studio (G4)").

## What landed
- `apps/studio-web/src/panels/SequencerTimeline.tsx/.css` — generic sequencer: ruler with scrub, lanes of point keys and
  ranges, playhead, click-to-select, arrow / Shift+arrow nudge (1 / 10 frames), Delete, Escape. No track semantics, so
  camera, cutscene and event tracks reuse it.
- `apps/studio-web/src/panels/motionDirectorModel.ts` — `*.motion.json` document types and pure edits (lanes, key
  times, add target/key/key pose/prompt/root path/point, move with frame snap and clamping, remove, top-down
  projection, Catmull-Rom polyline matching the engine's reflected open ends).
- `apps/studio-web/src/panels/MotionDirectorPanel.tsx/.css` — StudioPanel: sequence list and create, Save /
  Undo / Redo / Discard with revisions and conflict reload, sequence settings (duration, fps, skeleton model,
  provider), top-down overlay of the path, targets and the sampled root/effectors at the playhead (`motion_sample` on
  the unsaved draft), transport with previous/next key, inspectors per lane kind, Generate dry run + Write clip with
  the per-constraint report, link to the Animation panel.
- Registration: `nestedDock.ts` (`motion_director`, on-demand, `GATED_PANELS` + `availableStudioPanels()`),
  `windowGroups.ts` (animation), `StudioPanelRenderer.tsx`, `App.tsx` (asks `studio.ops` on connect/project change;
  menus, palette and panel inventory use the available list), `NestedDockWorkspace.tsx` (Add Tab, Panels list).
- Native: `StudioTools.h` group `motion_director` (motion_* + `modeling_list`), `motion_providers` read-only;
  `StudioSession.cpp` treats `motion_generate` with `dryRun` as read-only.
- Tests: `apps/studio-web/tests/motionDirector.test.mjs` (in `test:dock`), `tests/nested-dock.mjs` on-demand list.
- Capture: `docs/evidence/motion-director-g4-panel.png` — the real panel bundle served by Vite, driven by a
  Playwright shim that forwards `studio.op` to the headless `aiverse_modeling` workspace (flag ON build); the dry-run
  report shows real provider output (world-space wave targets out of reach are honestly reported as not met).

Also in this branch since G3: main 22cf3f39 layer fix (engine no longer includes `libraries/`; `MotionRequest::suggestRoles`).

## Tests actually run (Linux container)
- `npm run typecheck`, `npm run build`, `npm run test:web` — PASS.
- `python3 -m unittest discover -s tools/studio -p 'test_*.py'` — 74 run, 3 failures, the same 3 fail on main without
  this change (test_reference_pin_zoom x2, test_scene_tools capture lifecycle).
- `StudioTools.h` syntax check with g++ `-fsyntax-only`. The native Studio host was not built (macOS/Windows only).
- Not run: native Studio WebView on macOS/Windows, Mac quick gate.

## Next
G5 viewport gizmos (path points and targets) through InputFlow; G6 GPU twin of frame evaluation; G7 external/AI
provider adapter; 4.1.0: flag ON by default and MCP baseline update.
