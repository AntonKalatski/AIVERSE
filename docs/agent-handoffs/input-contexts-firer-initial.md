# input-contexts-firer — no-genre stage H4b

Owner: no-genre. Base: main 5ce44812. Branch: claude/project-thread-2wnq63.

- InputFlow presets: `rtsReference` / `fpsReference` -> `unitsReference` / `characterReference`; contexts `RTS.*` ->
  `Units.*` (`RTS.TopDown*` -> `Units.DirectControl*`), `FPS` -> `Character`. `enhanced_config::canonicalContextName`
  maps the old names when reading assets and rebind profiles. Recorded as InputFlow Stage 68 in
  `docs/enhanced-input-agent-handoff.md`.
- The role "shooter" in engine identifiers is "firer" (`HitscanResolvedEvent::firer`, reactive-target events,
  `SceneObject::firerType`, Progression / Sensors parameters); `RangeShooterInputComponent` -> `RangeStationInputComponent`.
- Guard: ident 0, game 0; word 5 = the legacy context names inside `canonicalContextName` (debt moved from the presets).

## Tests (Linux, Release)

- Rebuilt aiverse_game, aiverse_game_view, aiverse_fps, aiverse_tests, ECS hitscan / reactive-target tests and the
  InputFlow library tests: 0 errors.
- PASS: `library_enhanced_input`, `library_enhanced_input_adapter`, `library_enhanced_input_config` (new legacy-name case),
  `library_enhanced_rts_input`, `ecs_hitscan_resolution_test`, `ecs_reactive_targets_test`, `fps`, `genre_free_engine`;
  `aiverse_tests` progression (98 checks), sensor (12), light (266), direct_control (256), 0 failed.
- NOT RUN: client / editor / Studio builds (they call the renamed presets), full aiverse_tests, Mac quick gate.

## Next

H4c: `aiverse_fps` target, `fps` rules section, `apps/fps`, `apps/battle/RtsBattle`, test names `rts_*` / `fps`.
