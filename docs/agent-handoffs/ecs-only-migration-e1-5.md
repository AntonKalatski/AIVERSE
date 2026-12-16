# ecs-only-migration — stage E1.5 handoff (more per-slot lists are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.4 landed in main as 0d770dd5). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 / 2.4.

## What changed

- `EnvState::fogSeen` → `SideFogSeen{cells}` (Environment.h); Environment setup assigns it, io gathers/scatters.
- `MechState::decks` → `SideDeck{abilities}`; `MechState::allyRequest` → `SideAllyRequests{to}` (GameState.h).
  `Save.cpp`: `io(MechState)` became `ioMech(a, world, mech)` so the stream keeps the old lists; hash order unchanged.
  `libraries/include/aiverselib/BehaviorGameAlliance.h` reads the side components.
- `ProgressionStore::magnet` / `kills` → `SideProgression{magnet, kills}` (Progression.h); Lua `progression.player`
  kills, `progression.magnet`, headless report, tests.
- `Save.cpp kSidePoolList` + SideFogSeen, SideDeck, SideAllyRequests, SideProgression; `kSideComponentCount` = 17.

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed.
- Full CTest: 989/994. Failures not from this change: `aiverse_net_tests` (no IPv6), `compute_twin_catalog`, GPU
  tests without a device (`terraweave_vulkan_forest`, `terraweave_gles3_forest`, `studio_vulkan_panel`).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.6: `ModesState` per-slot lists (zone, ruleOn, level, decayTimer, lastStock, lastGain, stats, abilityUses, outcome)
→ one side component. E1.7: `Strategic::treasury_`, `DirectControl` pilots. Trigger fired/edge go with E5 (triggers
as entities); Commerce accounts with E2.
