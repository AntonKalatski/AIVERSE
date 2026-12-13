# action-bots-naming — initial handoff (no-genre stage H3a)

Owner: no-genre. Branch: claude/project-thread-2wnq63 from origin/main 3ad341fc.

Renames by capability, behaviour unchanged:
- `libraries/include/aiverselib/bots/Genre{Bots,BotConfig,BotPersistence,Common}.h` -> `ActionBots.h`,
  `ActionBotConfig.h`, `ActionBotPersistence.h`, `ActionBotCommon.h`; types `GenreBot*` -> `ActionBot*`,
  `hashGenreBot` -> `hashActionBot`. Gameplay settings section `genreBots` -> `actionBots` (`engine/gameplay/Configuration.h`,
  `libraries/spec/gameplay*.json`, `examples/libraries/mechanics/bot-settings.json`); no installed template used the old key.
- Tests: `tests/libraries/genre_*_tests.cpp` -> `*_tests.cpp` (targets `aiverse_library_*_tests`, CTest `library_*`,
  `library_genre` -> `library_action_bots`); `tests/ecs_cross_genre_*` -> `ecs_cross_host_*`,
  `ecs_real_genre_replay_test` -> `ecs_real_host_replay_test`. Example NativeState keys `genre.*` -> `mechanics.*`.
- Skills, catalogs and docs follow. Debt: 337 files, ident 796, game 0, word 322.

Tests (Linux cloud container):
- `tests/libraries` (Ninja, -Werror): action_bots, vehicles_sports, production_survival, puzzles pass.
  `aiverse_library_cards_turns_tests` does not compile with GCC 14 `-Werror=dangling-reference` in the untouched
  `libraries/include/aiverselib/mechanics/TacticsData.h:77` (pre-existing, not this change).
- Root CMake: 7 `aiverse_ecs_cross_host_*_test` + `aiverse_ecs_real_host_replay_test` build and exit 0.
- skill/library catalog checks, `genre_free_engine`: pass. NOT RUN: Mac quick gate.
