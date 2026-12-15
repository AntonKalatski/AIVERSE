# topdown-module-actions — initial handoff

Owner: game
Branch/SHA: claude/taiga-engine-hooks; SHA in the commit that adds this file.
Architecture/API: `game.json` `topDown.moduleActions: [{action, command, param}]` →
`DirectControlControlConfig::moduleActions`. In `GameClient::directControlEvent` each triggered project InputFlow
action (when no UI widget / text field has input) issues `Command{type = command, param}`; it reaches
`NativeModule::command` through the normal command stream. Entries outside 32768..65535 or without an action are ignored.
Changed paths: engine/view/game/DirectControls.{h,cpp}, apps/client/ClientDirectControl.cpp,
tests/tests_direct_control.inc, docs/direct-control.md, docs/features/topdown-module-actions.json.
Tests: unit test `direct_control_module_actions_parse_and_reject_out_of_range` (see commit message for the run);
web build of aiverse_client with AIVERSE-Demo-Bear: headless Chrome pressed E, F, J and the module logged
swat / interact / journal.
Mac quick gate: NOT RUN.
Risks: none for games without the block.
Next: HUD override in the consumer project (engine HUD is project-overridable already).

## Test evidence (6750cb9d)
- Linux release host build, `$BUILD_ROOT/aiverse_tests direct_control_module_actions`: 3 checks, 0 failed
  (docs/evidence/topdown-module-actions-2026-12-14.json). Built on the parent d7c23a09 plus this diff; the
  fast-forward to 071639ae (terrain-season-cover) touches none of these files.
- `aiverse_tests direct_control`: all pass except `direct_control_arena_template_bots_finish`, which needs the fetched
  templates package (absent on this host; unrelated to this change).
- Web (Emscripten 6.0.13) with AIVERSE-Demo-Bear: headless Chrome pressed E, F, J; taiga_core received swat,
  interact, journal. Smoke test passed.
- Mac quick gate: NOT RUN.

## Follow-up: keydown while paused
`ui.on("keydown")` view handlers now also get keys while the match is paused, with `screen` = `"playing"` /
`"paused"` (same as `back`); docs/scripting.md. Reason: a game panel that pauses the match (AIVERSE-Demo-Bear field book)
must close on its own key. Checked: the file compiles in the Linux host build (syntax-only). No automated test covers
client key routing; the consumer project verifies it in its web build. Mac quick gate: NOT RUN.
