# ECS-only migration E4.2b: the command phase is a declared system (2026-12-16)

Branch `claude/project-thread-pmoarn`. Plan: `ecs-only-migration-e4-plan.md`.

## What changed
- `engine/sim/Simulation.h/.cpp`: the command loop of `stepWithInput` (native `filterCommand`, rules `command`,
  script commands) runs as the system `commands` through `runSystem`, so the access audit and discovery see it like
  any other system. `Simulation::setCommandAccess(SystemAccess)` declares it; `commandAccess()` returns it (nullptr
  while undeclared, then the loop runs undeclared as before).
- `engine/game/GameCore.cpp`: declares it after loading native modules with `coreSystemAccess("commands")`.
- `engine/game/GameCoreAccess.cpp`: entry `commands` = `nativeOpsAccess(All)` + `orders` + the writes measured with
  `AIVERSE_ECS_ACCESS_DISCOVERY` over every shipped game (`tools/ecs/declare_access.py <file> --system commands`),
  `changesStructure`.
- `filterCommand` stays a native hook by design: it is a per-command predicate inside the declared system, not a
  per-entity behaviour (Native.h comment, native-modules.md "Command filter hook").
- Docs: ecs.md (E4.2b), ecs-only-audit.md, native-modules.md, plan.

## Evidence (Linux container, build-rel)
- First run: `gamecore_systems_stay_inside_declared_access` failed on undeclared writes of the new system
  (DirectControlPilot, DirectControlStore, Weathering, SideAutoBuilt); fixed by declaring the measured set.
- After the fix: aiverse_tests 280063 checks, 0 failed; `check_ecs.py` PASS, 313 debt hits, none new.
- Not run this stage: full CTest and the Studio build (the container was restarted twice mid-build; the user asked to
  land now). The change is additive in Simulation.h. The Mac gate on main covers both.

## Next
E4.3: Lua module state -> ScriptData components (plan file). Decision pending: NativeState as a world resource
(recommended) vs typed components (E4.1b).
