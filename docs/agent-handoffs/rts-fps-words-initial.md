# rts-fps-words — no-genre stage H4a

Owner: no-genre. Base: main 14717cb1. Branch: claude/project-thread-2wnq63.

- `libraries/include/aiverselib/bots/Rts.h` -> `Commander.h` (`RtsBot` -> `CommanderBot`, `rtsConfig` -> `commanderConfig`);
  `engine/bots/Fps.h` -> `Combatant.h` (`fpsConfig` / `fpsCommand` -> `combatantConfig` / `combatantCommand`). Skills,
  catalogs, docs and examples follow.
- Stale references to removed `Rts*.cpp` files point at the current files (Save.cpp, GameCore, Mech, Combat, MapGrid, ...).
- RTS / FPS / MOBA / RPG as genre words in `engine/` and `libraries/` comments, error messages and the actor editor
  UI strings (`engine/assets/lang` en/ru `actor.editor.*`) now say unit module / unit orders / actor host /
  character project. FPS as frame rate is left alone.
- Guard: the `word` kind also counts the acronyms RTS / FPS / MOBA / RPG / MMORPG (frame-rate lines skipped).
  New baseline debt: `engine/platform/EnhancedInputPresets.h` word 9 (published input context ids `RTS.*` and
  `FPS`, renamed with aliases in H4b). Total: 12 files, ident 54, game 0, word 9.

## Tests (Linux, Release)

- Rebuilt `aiverse_game`, `aiverse_game_view`, `aiverse_fps`, `aiverse_tests`, `aiverse_fps_tests` and the bot /
  vehicles-sports library tests: 0 errors.
- Passed: `fps`, `library_aiverse_bots`, `library_fps_bots`, `library_navmesh`, `library_vehicles_sports`,
  `library_vehicles_sports_example`, `skill_catalog`, `genre_free_engine`; `aiverse_tests` filters direct_control
  (256 checks), bot (124), lang (3), trigger (14), victory (5), script (380), save (562), 0 failed.
- NOT RUN: full aiverse_tests, client / editor builds, Mac quick gate.

## Next

H4b: input context ids with aliases, `aiverse_fps` target, `fps` rules section, `apps/fps`, `apps/battle/RtsBattle`.
