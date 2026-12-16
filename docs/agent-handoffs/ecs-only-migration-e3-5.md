# ECS-only migration E3.5 — progression, encounters, environment, grid fields, traffic, driving and direct control leave GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `engine/game/Progression.*`, `Encounters.*`, `Environment.*`, `GridFields.*`, `Traffic*` (+ `TrafficInternal.h`,
  `ServiceCustody.*`, `ServiceCarry.inc`), `Driving.*`, `DirectControl.*`: subsystem classes removed. Each one's
  parsed rules / runtime config is a world resource set only when the game uses the block (`ProgressionConfig`,
  `EncounterConfig`, `EnvironmentConfig`, `GridFieldsConfig`, `TrafficConfig`, `DrivingConfig`, `DirectControlConfig`);
  state stays in the existing store resources and components. Heavy read-only data (environment def, grid field
  layers, traffic network, driving surfaces) sits behind `shared_ptr` inside the resource, so non-COW snapshots copy a
  pointer. Methods are free functions over `Simulation&` / `World&`; helpers are file-static. Functions that pay,
  damage, spawn or ask other GameCore parts take the `GameHost&`.
- `GameHost` virtuals 32 → 25; GameCore members, accessors and friends removed.
- `libraries/include/aiverselib/BehaviorGameDirector.h`: `dispatchAiDirectorEncounter` lost its `Encounters&` param.
- Disabled stubs `engine/game/disabled/{Encounters,Traffic,Driving,DirectControl}.cpp` follow the new API.
- Callers: GameCore, Save, Units, Combat, Avoidance, Vision, Effects, ScriptEngine/ScriptApi, the `*Api.cpp` bindings,
  ComputerPlayer, RaidBot, Arsenal, Commerce, CityNet / CityMirror, GameView, DirectControls, clients, editor
  SimTools, battle server, `apps/city`, bunker-wars AI, AI director examples, tests.
- Docs: `docs/native-modules.md`, `docs/game-format.md` (EN/RU), `docs/traffic.md`, `docs/direct-control.md`.
- Save layout and state hash unchanged.

## Evidence (Linux container, build-rel)
- Full build, `aiverse_tests`, CTest and `check_ecs --lower`: see the landing commit message.

## Next
E3.6: GameCore `sys*` methods → free systems, `Rules` as a resource, `gatherCount_` and the Vision cache,
`Strategic::treasury_`.
