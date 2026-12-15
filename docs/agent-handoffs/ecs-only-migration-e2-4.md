# ecs-only-migration — stage E2.4 handoff (arsenal crates and nature-fall plant bindings are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E2.3 landed in main as cf491b0e). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/Arsenal.h/.cpp`: `ArsenalCrate{kind, respawnAt}` is a component on the pickup unit;
  `ArsenalStore::crates` and `findCrate` are gone. Adoption adds the components after the unit walk; the crate pass
  walks `entitiesByIndex<ArsenalCrate>`; save `ioByIndex` (rejects an unknown pickup kind).
- `engine/world/PhysisNatureFallHost.h`: `NatureFallBinding` + `NatureFallHostState::bindings` → persistent
  component `NatureFallPlant{plant}` ("world.physis_nature_fall_plant" v1); the resource schema is v2 (revision and
  records only). `natureFallPlantOf`, load validator `natureFallPlantsValid` (no empty or shared plant, at most
  kMaxBindings). bind / unbind add / remove the component and bump the revision.
- `engine/world/PhysisTerraWeaveFallBridge.h` and the two PHYSIS tests read the component.
- `Save.cpp kModulePoolList` + `ArsenalCrate`; `kModuleComponentCount` = 10.
- `tools/ecs/ecs_debt.json` lowered: 383 → 381.
- Old saves with arsenal crates or nature-fall v1 do not load (accepted for 5.0.0).

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed (arsenal crates, ammo, shop, respawn; save / replay).
- `physis_nature_fall_host`: PASS (binding, pending, ack, replay, save and rollback).
- `physis_terraweave_fall_bridge`: not built here (needs `AIVERSE_ENABLE_PHYSICS`, off in this tree); the test
  translation unit compiles with `-fsyntax-only`. Runs on the Mac gate if physics is on there.
- Full CTest: 990/994; environment failures only (`aiverse_net_tests` no IPv6; three GPU tests without a device).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E2.5: `TrafficStore` cars / people / used. Car records outlive destroyed entities today (the first pass of
`Traffic::cars` still runs `dropCall` / `busGone` for a car that is no longer alive), so the move needs a release
path for responders before the component goes with the entity.
E2.6: Vision cache entries, Commerce accounts, Modes point counters, `GameCore::gatherCount_`.
