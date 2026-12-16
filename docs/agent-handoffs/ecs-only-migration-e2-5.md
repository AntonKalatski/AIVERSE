# ecs-only-migration — stage E2.5 handoff (traffic cars, people and used cars are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E2.4 landed in main as 24184de8). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/Traffic.h`: `TrafficCar`, `TrafficPerson` and `TrafficUsedCar{since}` are components on the vehicles
  and pedestrians; `TrafficStore::cars/people/used` are gone. `TrafficCar` / `TrafficPerson` keep `e` (their own
  entity) because the records are handed alone to many helpers. New `TrafficStore::gone` and `Traffic::unitDied`.
- `engine/game/GameState.h`: `byIndex<T>(w)` (snapshot range in ascending entity index, re-fetching each step, skips
  entities that lost T), `gatherByIndex<T>` / `scatterByIndex<T>` for components that carry `e`.
- `engine/game/Traffic.cpp`, `TrafficCity.cpp`, `TrafficCommute.cpp`, `TrafficGangs.cpp`, `TrafficPopulation.cpp`,
  `ServiceCustody.h`, `TrafficPriority.h`, `apps/city/main.cpp`: lookups `tryGet<TrafficCar>`, walks `byIndex`,
  erase loops → `remove<T>` over an entity snapshot.
- Lifetime: the old store kept a car's record after its entity was destroyed, and the next `Traffic::cars` pass ran
  `dropCall` for it (silent crew removal, incident back to open). The death pass (`Combat.cpp`, next to the native
  death hook) now calls `Traffic::unitDied`, which copies the record into `gone`; `Traffic::cars` drops those calls
  first, then clears the list. `gone` is saved and hashed.
- Save: cars and people stream in the former sorted-list layout; used cars as (entity, since) rows; `gone` appended.
- `Save.cpp kModulePoolList` + the three components; `kModuleComponentCount` = 13.
- `tools/ecs/ecs_debt.json` lowered: 381 → 378 (Traffic.h entity_store 3 → 0).
- `tests/tests_traffic.inc`: `tcars()` / `tpeople()` copies replace `tstore().cars/people`.
- Old saves with traffic do not load (accepted for 5.0.0).

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed (traffic: lanes, signals, buses, services, incidents, gangs, commute,
  population, save / replay bit-identity).
- Full CTest: 990/994; environment failures only (`aiverse_net_tests` no IPv6; three GPU tests without a device).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E2.6: Vision cache entries (derived, rebuilt on load), Commerce accounts, Modes point counters, `GameCore::gatherCount_`.
