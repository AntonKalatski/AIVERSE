# ECS-only migration E3.3 — commerce leaves GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `engine/game/Commerce.h/.cpp`: class `Commerce` removed. `CommerceRules` resource (with `CommerceStore`) set by
  `setupCommerce(sim, host, rulesJson, map)` only with rules "commerce"; methods became free functions `commerce*`;
  private helpers (pay, vacate, liquidate, endDay, endWeek, ...) are file-static. Functions that need other
  GameCore subsystems (money via addResource, arsenal, hero, spawn) take `GameHost&`.
- `engine/game/disabled/Commerce.cpp`: stub follows the new functions.
- `GameCore.h/.cpp`, `Save.cpp`, `GameHost.h`: `commerce_` and the `commerce()` virtual removed; the "commerce"
  system calls `tickCommerce(sim, host)`.
- Callers: `CommerceApi.cpp` (Lua `commerce` table), `engine/net/city/CityNet.cpp`, `CityMirror.cpp`,
  `apps/client/ClientCommerce.cpp`, tests `tests_commerce.inc`, `tests_career.inc`, `tests_city_net.inc`;
  docs `city-server.md`, `commerce.md`.
- Save layout and state hash unchanged.

## Evidence (Linux container, build-rel)
- `aiverse_tests`: 280057 checks, 0 failures (commerce 88/0, career 23/0, city 231493/0).
- `aiverse_client`, `aiverse_city`, `aiverse_net_city`, `aiverse_net_city_meta` build; disabled stub passes
  `-fsyntax-only` with the aiverse_game flags.
- `tools/ecs/check_ecs.py --lower`: debt 375 → 374 (GameHost.h virtual_sim 36 → 35).
- Full build + CTest: see the landing commit message.

## Next
E3.4: FieldOps / Raid / Arsenal subsystems, same pattern.
