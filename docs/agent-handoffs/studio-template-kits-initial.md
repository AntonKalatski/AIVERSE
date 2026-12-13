# studio-template-kits — initial handoff (no-genre stage H1)

Owner: no-genre (docs/no-genre-split-audit.md "Stage H"). Branch: claude/project-thread-2wnq63 from origin/main 408f0c95.

Genres exist only in Studio, as templates chosen at project creation. Changes:
- `libraries/include/aiverselib/app/Genre.h` (package `template-kits`, `AIVERSE::lib_template_kits`) deleted; the
  sixteen kits are Studio data `apps/studio-native/template-kits.json` (same ids, families, packages, acceptance,
  integration; aliases `rts`, `rpg`). Checked by CTest `studio_template_kits`
  (`apps/studio-native/tests/template_kits_check.py`). Package removed from `libraries/catalog.json` and
  `examples/native/libraries`; `aiverse_app_tools genre` command and its fixtures (`examples/libraries/app/genre.json`,
  `examples/genres/recipes/*`) removed. Skill moved to `skills/editor/aiverse-template-kits` (Studio data, no package).
- `engine/game/gen/MapGen.cpp` presets: field `genre` replaced by a neutral `hint`, game names removed from titles
  (map params unchanged, so generated maps are identical); editor `GenWindow` and MCP `gen_presets` text follow.
- `engine/assets/lang/{en,ru}.json`: unused `hub.genre.*` keys removed (no code read them).
- `libraries/presets/{mobile,desktop}-rts.json` renamed `mobile-touch.json` / `desktop-mouse.json` (content unchanged).
- `tools/genre/check_engine_genre_free.py`: the word rule no longer matches `GenRequest` / `genRegions`; debt lowered
  to 398 files, ident 1475, game 183, word 483.

Tests (Linux cloud container):
- `python3 tools/genre/check_engine_genre_free.py`: rc 0. `python3 apps/studio-native/tests/template_kits_check.py`: 16 kits, 0 errors.
- `tests/libraries` CMake (Ninja, Release): `aiverse_app_tests` "Application package tests passed";
  `python3 tests/libraries/app_tools.py --binary <build>/aiverse_app_tools` "C++ application CLI checks passed".
- `python3 tools/libraries/catalog.py check`: 164 entries; `python3 tools/skills/catalog.py check`: 317 skills.
- `python3 tests/libraries/native_consumer.py`: "External game native module compiled with selected per-skill libraries", "Relocated source layout compiled ...".
- NOT RUN: Mac quick gate on the merged tree; editor/Studio build (GenWindow change is a string field rename).
Next: H2 (concrete games out of the engine).
