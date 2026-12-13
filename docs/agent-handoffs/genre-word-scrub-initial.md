# genre-word-scrub — no-genre stage H3c-2b

Owner: no-genre. Base: main 3d2c479f. Branch: claude/project-thread-2wnq63.

- Every "genre" word in `engine/`, `libraries/include`, `libraries/adapters` (comments, two area agent notes,
  two building recipe descriptions) is rewritten: "genre-neutral / genre-independent / any genre" -> "game-independent /
  any game", "genre dependency" -> "game-specific dependency", plain "genre" -> "game". "(NO GENRE SPLIT)" tags removed.
  `MapGen.h` preset comment now names the `hint` field (H1 renamed it).
- Guard: the word check ignores the rule name "no-genre-split" (doc file names); debt now 12 files, ident 56,
  game 0, word 0.

## Tests (Linux, Release)

- Rebuilt `aiverse_game`, `aiverse_game_view`, `aiverse_fps`, `aiverse_tests`, `aiverse_library_building_feature_tests`
  after the header edits: 0 errors.
- `library_building_features`, `genre_free_engine`, `fps` pass; `aiverse_tests building` 10091 checks and
  `aiverse_tests direct_control` 256 checks, 0 failed.
- NOT RUN: full aiverse_tests, client/editor builds, Mac quick gate.

## Next

H4: Rts*/Fps* names (Rts2DView, RtsLook, RtsFog, RtsBot), RTS/FPS words, `aiverse_fps` target, `fps` rules section,
`RTS.*` input preset ids, ex-RTS core in engine/game.
