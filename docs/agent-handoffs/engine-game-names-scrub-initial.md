# engine-game-names-scrub — initial handoff (no-genre stage H2a)

Owner: no-genre (docs/no-genre-split-audit.md "Stage H"). Branch: claude/project-thread-2wnq63 from origin/main 7f9be033.

Comments in engine code and engine libraries no longer name concrete games (Warcraft, StarCraft, Age of Empires,
Red Alert, Dune, Mushroom Wars, Dungeon Keeper, Total War, XCOM, Factorio, Drone Fall, Kingston, ...). Each mechanic
is described by what it does. Only comments changed, plus one local variable (`kingstonStride` -> `strideScale` in
`engine/view/game/GameAnimate.cpp`); no behaviour, data key or save format changed.

`tools/genre/check_engine_genre_free.py`: more game names; `Civilization` dropped (building style names), `Quake`
narrowed to `Quake 3|Quake III` (PHYSIS earthquakes); Quake III BSP readers join the format-reader exemption.
Debt now 352 files, ident 1470, game 11 (all in `engine/game/BwAI*`, moved in H2b), word 483.

Left for H2b (needs the owner's choice where game code goes): Bunker Wars computer player `engine/game/BwAI*`;
Kingston animation parameters `kingstonWeapon` / `kingstonAiming` and fixed clip suffixes in `GameAnimate.cpp`,
`kingston::` friend classes in `engine/view/game/GameView.h`, Kingston trigger-variable protocol.

Tests (Linux cloud container):
- `python3 tools/genre/check_engine_genre_free.py`: rc 0.
- CMake Ninja Release (Linux, tests+headless on, client/server/Studio off): `ninja aiverse_game aiverse_game_view` 337/337, 0 failures.
- NOT RUN: Mac quick gate.
