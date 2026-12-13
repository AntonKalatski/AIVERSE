# genre-free-engine-guard — initial handoff

Owner: no-genre (stage H0 of docs/no-genre-split-audit.md "Stage H")
Branch: claude/project-thread-2wnq63, base origin/main 68786e76. SHA: see the branch commit that adds this file.

What changed:
- `tools/genre/check_engine_genre_free.py` (CTest `genre_free_engine`, same invocation): scans `engine/`,
  `libraries/include/`, `libraries/adapters/` for genre identifiers (old Rts/Fps rule plus Genre, Royale, Moba,
  TopDown, Platformer, Shooter, TowerDefense, Kingston, BwAI, Bw<Upper> segments), concrete game names
  (comments and strings included; file-format readers in `engine/render` exempt for game names only) and the word
  "genre". Debt per file and kind in `tools/genre/engine_genre_debt.json`; new or larger debt fails, shrunk debt
  fails until `--lower` writes the smaller limits (it never raises one).
- `docs/no-genre-split-audit.md`: Stage H audit and plan. `CMakeLists.txt`: comment of the test only.

Tests (Linux cloud container, not Mac):
- `python3 tools/genre/check_engine_genre_free.py`: rc 0, "411 files with debt, ident 1553, game 188, word 599".
- Red runs: a new header with `int genreX` fails (ident + word); a comment naming a game fails (game + word);
  removing `kingstonStride` from `engine/view/game/GameAnimate.cpp` fails with "debt shrank ... --lower".
- `python3 tools/agents/check_feature.py docs/features/genre-free-engine-guard.json`: 0 errors.
- NOT RUN: CTest on Mac (merged-tree quick gate).

Risk: other branches that add a "genre" word or genre name to engine code now fail `genre_free_engine`; that is the
rule. Branches that remove debt must run `--lower` in the same commit.
Next: H1 (genre lists to Studio templates) after the owner confirms scope.
