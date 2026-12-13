# games-bunker-wars-ai — initial handoff (no-genre stage H2b, Bunker Wars part)

Owner: no-genre. Branch: claude/project-thread-2wnq63 from origin/main 32044891. Owner decision 2026-12-11: game code
goes to `games/<game>/native` of this repository.

- `engine/game/BwAI*` -> `games/bunker-wars/native/bw-ai/` (native module `bw_ai`, entry `createBwAIModule`, no
  per-match state). The controller kind `bw` registers itself at static initialization through the new generic
  `AIControllerRegistrar` (`engine/game/AIControllers.h`); `registerGameExtensions`, `engine/game/GameExtensions.cpp`,
  `engine/game/disabled/BwAI.cpp`, CMake option `AIVERSE_GAME_WITH_BWAI` and the aiversebuild `bw-ai` module are gone.
  Code moved unchanged apart from include paths and the registration function.
- Tests: `tests/tests_bwai.inc` -> `games/bunker-wars/tests/BwAITests.inc`, run by the new executable
  `aiverse_bunker_wars_tests` (CTest `bunker_wars_ai`); removed from `aiverse_tests`.
- About 70 engine comments that cited Bunker Wars source classes (`BW ...`, `agent-bw-*`) now describe the behaviour;
  the guard also flags `BW` and `agent-bw`. Debt: 342 files, ident 871, game 0, word 483.
- Docs: `games/README.md`, `games/bunker-wars/README.md`, `docs/overview.md`, workflow ownership row.

A Bunker Wars project now adds the module in its own `native/CMakeLists.txt`
(`add_subdirectory("${AIVERSE_NATIVE_ENGINE_ROOT}/games/bunker-wars/native/bw-ai" bw-ai)`); without it rules
`ai.controller: "bw"` fail with "unknown controller".

Tests (Linux cloud container, CMake Ninja Release, templates installed):
- `aiverse_bunker_wars_tests`: 9 cases, 44 checks, 0 failed (real-game case skipped: `AIVERSE_BW_GAME_DIR` unset).
- `-DAIVERSE_NATIVE_DIR=games/bunker-wars/native`: `ninja aiverse_native_bw_ai` compiles.
- `ninja aiverse_game`: 0 failures. `tools/layers/check_layers.py`: OK. `genre_free_engine`: rc 0.
- NOT RUN: full `aiverse_tests` build/run, Mac quick gate.

Kingston part of H2b is open: the engine still declares `kingston::` friend classes in `GameView.h` and reads the
animation parameters `kingstonWeapon` / `kingstonAiming` with a fixed clip suffix list in `GameAnimate.cpp`; removing
them needs the Kingston project changed at the same time.
