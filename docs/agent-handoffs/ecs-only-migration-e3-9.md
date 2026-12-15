# ECS-only migration E3.9: access discovery; every GameCore system declares its access (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `WorldAccessAudit` (`engine/core/ECS.h`) now also records const reads (`has`, `tryGetConst`, `eachExistingConst`,
  `countExisting`, `resourceConst`), structural calls (`create`, `destroy`, `destroyLater`, `add`, `remove`),
  `setResource` / `eraseResource`, and typeid names while attached. Only the thread that attached it records, so
  parallel lanes (PHYSIS) no longer corrupt it; their access is not seen.
- `Simulation::setAccessDiscovery(true)` / `discoveredAccess()` (`engine/sim/Simulation.h`, `DiscoveredAccess` in
  `SystemAccess.h`): per system name, what it really read and wrote, declared or not. `AIVERSE_ECS_ACCESS_DISCOVERY=<file>`
  turns it on for every Simulation of a process and appends one JSON line per system when the Simulation ends
  (catalogued in `tools/flags/runtime_flags.json`; `--update` also catalogued 16 flags that were unlisted in main).
- `tools/ecs/declare_access.py <file> [--undeclared] [--system NAME] [--strip NS::] [--json]` merges the lines and
  prints the `SystemAccess` builder per system.
- `engine/game/GameCoreAccess.cpp`: `coreSystemAccess(name)` returns the declaration of each of GameCore's 42 tick
  systems (generated from discovery over `aiverse_tests` and CTest, then reviewed). All are `hasOrderedEffects()`
  (they emit events / commands whose order triggers, scripts and replays see), so `dependencyWaves()` keeps them
  sequential. `GameCore.cpp` registers every system through it; an unknown name throws.
- `tools/ecs/check_ecs.py` accepts `addSystem(fooAccess("x"), ...)` as declared. Debt 364 -> 322 (GameCore.cpp 42 -> 0).

## Tests
- CTest `ecs_system_access`: discovery records reads, writes, resources and structure per system, declared or not,
  and leaves the checksum unchanged.
- aiverse_tests `gamecore_systems_stay_inside_declared_access`: bot matches (400 ticks) on every shipped template with
  the access audit on report no undeclared write.
- Discovery run (before the declarations): aiverse_tests 280057 checks, 0 failed; CTest without GPU/net tests: only
  `ecs_only_engine` (source edited mid-run) and `physis_parallel` / `physis_streaming` (the lane race, fixed above;
  both pass without discovery).

## Notes for the next stages
- Declarations measured by discovery cover the paths the runs took. Lua-driven systems (`waves`, `victory`,
  `triggers`, `scripts`) touch what the Lua API reaches; the audit test is the guard. When a system starts touching
  a new type, add it to its entry (or rerun discovery and regenerate).
- Mutable reads (`resource<T>()`, `get<T>()`, `each<T>()`) count as writes. Moving them to the const API narrows the
  declarations and lets `dependencyWaves()` group systems; that is E4+ work, not needed for correctness.
- Next: remaining GameCore members (vision cache, triggers/modes/AI-player config), then E4 (Native/Lua API v2).
