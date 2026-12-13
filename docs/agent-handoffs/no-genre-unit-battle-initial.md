# No-genre H4c-2: unit battle, tests, presets, lighting names

Base: origin/main c9846ea7.

- `apps/battle/RtsBattle.{h,cpp}` -> `UnitBattle` (`UnitBattleOptions`, `unitBattleGame`), library `aiverse_battle_units`. Game id string `rts-<id>` kept for server reports.
- `apps/editor/EditorGenreUi.h` -> `EditorEngineText.h`.
- `apps/studio-native/StudioFpsLighting{Contract,Document}.h` and tests -> `StudioActorLighting*`; functions `validActorLightingChange`, `editActorLighting`, `actorLightingView`, `actorLightingIndex`. Studio panel migration `FpsWindow` -> `actor` kept.
- Tests: `tests/view/unit_{preview,selection}_presentation.cpp`, `tests/unit_authored_pose_test.cpp`, `tests/ecs_native_unit_integration_test.cpp`, `tests/libraries/enhanced_units_input_tests.cpp`, `tests/libraries/bots/combatant_tests.cpp`; CTest names follow.
- `examples/libraries/bots/fps-*.json` -> `combatant-*.json`, `rts-*.json` -> `commander-*.json`.

Tests (Linux, not Mac): aiverse_battle_tests, view_unit_selection_presentation, view_unit_preview_presentation, ecs_native_unit_integration_test, library_enhanced_units_input, library_combatant_bots, genre_free_engine passed. unit_authored_pose_test not built (EGL headers missing here). Editor and Studio not built. Mac quick gate not run.

Next: docs/fps.md and site id, remaining RTS/FPS words in apps/ and tests/ comments.
