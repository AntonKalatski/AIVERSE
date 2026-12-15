# ECS-only migration E3.2 — careers leave GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `engine/game/Career.h/.cpp`: class `Career` removed. `CareerRules` resource (with the `CareerStore` marker) set by
  `setupCareers(sim, rulesJson)` only when the rules have "careers"; all queries and actions are free functions
  `career*` over `World` (`careerRules(world)` is null when the game has no careers).
- `engine/game/disabled/Career.cpp`: stub follows the new functions (rules with "careers" still fail at setup).
- `GameCore.h/.cpp`, `Save.cpp`, `GameHost.h`: `career_` and the `career()` virtual removed.
- Callers: `CareerApi.cpp` (Lua `career` table), `engine/net/city/CityNet.cpp`, `apps/client/ClientCommerce.cpp`,
  `tests/tests_career.inc`; docs `city-server.md`, `commerce.md`.
- Save layout and state hash unchanged.

## Evidence (Linux container, build-rel)
- `aiverse_tests`: 280057 checks, 0 failures (career filter 23/0).
- `aiverse_client`, `aiverse_city`, `aiverse_net_city`, `aiverse_net_city_meta` build; disabled stub passes
  `-fsyntax-only` with the aiverse_game flags.
- `tools/ecs/check_ecs.py --lower`: debt 376 → 375 (GameHost.h virtual_sim 37 → 36).
- Full build + CTest: see the landing commit message.

## Next
E3.3: Commerce (rules → resource, object methods → free functions, `disabled/Commerce.cpp` stub).
