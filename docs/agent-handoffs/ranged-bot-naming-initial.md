# ranged-bot-naming — no-genre stage H3c-2a

Owner: no-genre. Base: main 1492af2c. Branch: claude/project-thread-2wnq63.

- `libraries/include/aiverselib/bots/ShooterBot.h` -> `RangedBot.h`; `ShooterBot*`, `ShooterDecision`, `ShooterInput`,
  `stepShooterBot`, `shooterBotConfig` -> `Ranged*` / `stepRangedBot` / `rangedBotConfig`.
- Settings keys `actionBots.shooterMinRangeMilli`, `shooterPreferredRangeMilli`, `shooterMaxRangeMilli`,
  `shooterStrafeTicks` -> `ranged*` (Configuration.h, libraries/spec, examples, docs). No template used them.
- `engine/game/Mech.cpp` `refreshShooters` -> `refreshGunners`. Catalog summary no longer says "genre bot policies".
- Kept: `shooter` as the name of the firing entity (role, not genre), ECS component `RangeShooterInputComponent`
  (shooting-range station; renaming an ECS component type is left for a separate stage).
- Guard lowered: 283 files, ident 56, game 0, word 318.

## Tests (Linux, Release)

`library_action_bots`, `library_fps_bots` pass; `aiverse_tests bot` 124 checks, `mech` 471, `transport` 17, 0 failed;
catalogs OK. NOT RUN: full aiverse_tests, Mac quick gate.

## Next

Race*, Raid*, Sports/Card/Puzzle bots, settings sections, "genre" words in comments.
