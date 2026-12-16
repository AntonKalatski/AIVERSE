# ecs-only-migration — stage E2.2 handoff (encounter bosses, adds and mobs are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E2.1 landed in main as 8ea25801). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/Encounters.h`: `EncBossState`, `EncAdd{boss, phase, wave}`, `EncMobState` are components on the
  units (the mirrored `entity` handle field is gone); `EncounterStore` keeps casts, nextCast and the schedule.
  `tickBoss` / `tickMob` / `spawnAdds` take the entity.
- `engine/game/Encounters.cpp`: discovery, schedule spawns, adds, boss and mob ticks, cleanup of the defeated / dead
  read the components; `ioStore(a, world, store)` streams them in packed-handle order (same layout as before).
- `engine/game/GameState.h`: `entitiesByPacked<T>(w)`.
- Lua `encounters.boss`, `encounters.mob`, `encounters.bosses` and the encounter tests read the components.
- `Save.cpp kModulePoolList` + the three components; `kModuleComponentCount` = 6.
- `tools/ecs/ecs_debt.json` lowered: 389 → 386 (Encounters.h entity_store 3 → 0).
- `CMakeLists.txt`: `nav_sparse_anyangle` timeout 240 → 480 s (about 200 s alone; timed out three times in four Mac
  gates on a loaded shared Mac; asked by the coordinator, no owner).

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed (encounters: bosses, adds, mobs, telegraphs, save / replay bit-identity).
- Full CTest: 990/994; environment failures only (`aiverse_net_tests` no IPv6; three GPU tests without a device).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E2.3: Traffic stores, Raid uses, Progression units, EnvState units, Vision entries, Modes point counters.
