# direct-control-naming — no-genre stage H3c-1

Owner: no-genre. Base: main 9a0304a4. Branch: claude/project-thread-2wnq63.

## What changed

- `engine/game/TopDown.{h,cpp}`, `TopDownInput.cpp`, `disabled/TopDown.cpp` -> `DirectControl*`;
  `engine/view/game/TopDownControls.{h,cpp}` -> `DirectControls.{h,cpp}`, `TopDownPrediction.h` ->
  `DirectControlPrediction.h`; `apps/client/ClientTopDown.cpp` -> `ClientDirectControl.cpp`;
  `tests/tests_topdown.inc` -> `tests_direct_control.inc`; `docs/topdown.md` -> `docs/direct-control.md`.
- Identifiers `TopDown*` / `topDown*` -> `DirectControl*` / `directControl*`, namespace `topdown` -> `direct_control`,
  commands `kCmdTopDown*` -> `kCmdDirectControl*` (same values), in 85 C++ files (identifiers and comments only).
- Unchanged on purpose: rules / game.json key `"topDown"`, its error paths, MCP / Lua command names `topdown` and
  `topdown_ability`, template ids (`topdown_arena`), save and hash layout.
- Guard lowered: 288 files, ident 109, game 0, word 318.

## Tests (Linux, Release)

- Built `aiverse_game`, `aiverse_game_view`, `aiverse_battle_load`, `aiverse_battle_rts`, `aiverse_tests`,
  `aiverse_battle_tests`.
- `aiverse_tests direct_control`: 28 tests, 256 checks, 0 failed; `aiverse_tests hero` 86 checks and
  `aiverse_tests raid` 65 checks, 0 failed; `aiverse_battle_tests` passed; `genre_free_engine` passes;
  skill / library catalogs and layers OK.
- NOT RUN: client and editor builds (off here; `apps/client`, `apps/editor`, `apps/city` sources were renamed by
  script), the full `aiverse_tests`, the Mac quick gate.

## Next

H3c-2: Shooter, Race*, Raid*, Sports/Card/Puzzle bots, settings sections, "genre" words in comments.
