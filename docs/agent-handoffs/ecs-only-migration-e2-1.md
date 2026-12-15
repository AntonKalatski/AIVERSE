# ecs-only-migration — stage E2.1 handoff (field-operation unit state is components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1 complete in main, last 0f71b87f). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/FieldOps.h`: `FieldOpsStore::selfDestruct/stocks/runs` (sorted by entity index) became the components
  `FieldSelfDestruct{at}`, `FieldStockpile{count, progress}`, `FieldAttackRun{target, goal, dir}`; the store keeps the wind.
- `engine/game/FieldOps.cpp`: arm/disarm, countdowns, stockpile build/use, interceptor charges, attack runs read
  and write the components. Dead units drop them with the entity (was `dropDead`).
- `engine/game/GameState.h`: `entitiesByIndex<T>(w)` (entity index order) and `ioByIndex<T>(a, w, fields)` (save
  stream: count, then entity + fields; loading replaces all T).
- Hash and save keep the former order and layout. `Save.cpp kModulePoolList` / `kModuleComponentCount` = 3; the
  editor pool-count test adds it.
- `tools/ecs/ecs_debt.json` lowered with `check_ecs.py --lower`: 392 → 389 (FieldOps.h entity_store 3 → 0).

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed (tests_fieldops: self-destruct, stockpiles, interceptors, attack runs).
- Full CTest: 990/994; failures are environment only (`aiverse_net_tests` no IPv6; `terraweave_vulkan_forest`,
  `terraweave_gles3_forest`, `studio_vulkan_panel` no GPU). `ecs_only_engine` passes.
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E2.2: Encounters bosses / adds / mobs (sorted by packed handle: needs packed order, not index order).
