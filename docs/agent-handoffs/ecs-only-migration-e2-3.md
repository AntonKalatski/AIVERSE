# ecs-only-migration — stage E2.3 handoff (raid interactions, progression units, blizzard health are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E2.2 landed in main as fc5d7d18). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/Raid.h/.cpp`, `RaidBot.cpp`: `RaidUse` (no `entity` field) is a component on the interactable;
  `RaidStore::uses` is gone. Hash walks `entitiesByPacked<RaidUse>`; save keeps the row layout (packed key first).
- `engine/game/Progression.h/.cpp`, `ProgressionApi.cpp`: `ProgUnit{player, slot, bearer}` is a component on the
  unit; `ProgressionStore::units` and `find()` are gone (use `world.tryGet<ProgUnit>(e)`). Save writes one row per
  unit in packed order and fails on an unsorted, dead or duplicate entity.
- `engine/game/Environment.h/.cpp`: `EnvUnit` + `EnvState::units` → `EnvBlizzard{blizzard, resist}` on the unit;
  save `ioByIndex<EnvBlizzard>`, hash per entity index.
- `Save.cpp kModulePoolList` + the three components; `kModuleComponentCount` = 9.
- `tools/ecs/ecs_debt.json` lowered: 386 → 383 (Raid.h, Progression.h, Environment.h entity_store 1 → 0).
- Old saves of raid / progression / winter maps do not load (accepted for 5.0.0).

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed (raid, progression, environment, save / replay bit-identity).
- Full CTest: 990/994; environment failures only (`aiverse_net_tests` no IPv6; three GPU tests without a device).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E2.4: `TrafficStore` cars / people / used (about 250 uses), `ArsenalStore::crates`, `PhysisNatureFallHost` bindings.
E2.5: Vision cache entries, Commerce accounts, Modes point counters, `GameCore::gatherCount_`.
