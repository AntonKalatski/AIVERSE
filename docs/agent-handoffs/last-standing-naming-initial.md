# last-standing-naming — no-genre stage H3b

Owner: no-genre. Base: main e4b57320. Branch: claude/project-thread-2wnq63.

## What changed

The battle-royale mechanics are named by capability (last team standing in a shrinking play space):

- `engine/mechanics/royale/` -> `engine/mechanics/laststanding/` (`BattleRoyale.h` -> `LastStanding.h`); types and
  functions `Royale*` / `royale*` -> `LastStanding*` / `lastStanding*` (`readLastStanding`, `lastStandingSave`,
  `hashLastStanding`, `stepLastStandingLobby`, ...). Logic is unchanged.
- Library package `battle-royale` -> `last-standing`; CMake target `AIVERSE::lib_last_standing`, with
  `AIVERSE::lib_battle_royale` kept as an alias in `libraries/CMakeLists.txt` (so `aiverse_native_use_libraries(t battle-royale)`
  still links).
- Skill `aiverse-battle-royale` -> `skills/gameplay/aiverse-last-standing`; skill and library catalogs regenerated.
- Actor host: `ActorRoyale.cpp` -> `ActorLastStanding.cpp`, `apps/fps/RoyaleHud.h` -> `LastStandingHud.h`.
- Rules: the block is `lastStanding` (top level or in `actor`, or in the map) and the mode is `lastStanding`. The old
  names `royale` and `battleRoyale` still load; using both block names at once is an error. `Data.h` default error
  root is now `lastStanding.`.
- Examples: `examples/fps/battle-royale` -> `examples/fps/last-standing` (mode `lastStanding`),
  `examples/libraries/mechanics/royale/royale.json` -> `examples/libraries/mechanics/last-standing/last-standing.json`.
- Tests: `tests/libraries/royale_tests.cpp` -> `last_standing_tests.cpp` (CTest `library_royale` -> `library_last_standing`),
  `tests/fps/royale.inc` -> `last_standing.inc` with a new check that the legacy names give the same run.
- Unchanged on purpose: i18n keys `actor.royale.*`, save record kinds 120..127 and the save format, the
  `fps_survival` template data (it uses the legacy names and still loads), template tags in `tools/pkg/export_templates.py`.
- Guard: debt of renamed files moved to the new paths, then `--lower`. Also fixes the debt of
  `bots/ActionBotConfig.h` (8) and `bots/ActionBotPersistence.h` (2), which H3a dropped when it renamed
  `GenreBotConfig.h` (15) and `GenreBotPersistence.h` (5); main had `genre_free_engine` red since #402.
  Now: 320 files, ident 451, game 0, word 318.

## Tests (Linux, Release, Ninja)

- Built: `aiverse_fps`, `aiverse_authority`, `aiverse_fps_tests`, `aiverse_fps_transport_tests`,
  `aiverse_fps_animation_actions_tests`, `aiverse_library_last_standing_tests` (root and tests/libraries trees),
  `aiverse_library_fps_bot_tests`.
- Passed: `fps` ("lastStanding: winner 1 after 131 ticks", "FPS ... tests passed"), `fps_transport`,
  `fps_animation_actions`, `library_last_standing` (both trees), `library_fps_bots`, `skill_catalog`,
  `genre_free_engine`, `studio_template_kits`; `tools/skills/catalog.py check`, `tools/libraries/catalog.py check`,
  `tools/layers/check_layers.py`.
- NOT RUN: the FPS client (`apps/fps/client.cpp`, client build off here), the full `aiverse_tests`, the Mac quick gate.

## Next

H3c: `TopDown*` (direct control), `ShooterBot`, race/raid/sports/card names, `bots/Rts.h`, `engine/bots/Fps.h`,
genre-named tests and docs, and the remaining "genre" words in engine comments.
