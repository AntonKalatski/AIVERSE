# ECS-only migration E3.1 — sensors and prompts leave GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `engine/game/Sensors.h/.cpp`: class `Sensors` removed. `SensorRules` resource (enabled, targeting, types) set by
  `setupSensors(sim, module, rulesJson)` only when enabled; queries are free functions (`onRadar`, `radarBlips`,
  `radarTargeting`, `beginRadarTargeting`, `radarTracked`, `weaponHitsTarget`, `anyWeaponHitsTarget`).
- `engine/game/Prompts.h/.cpp`: class `Prompts` removed; free functions over the prompt store resource
  (`setupPrompts`, `promptStore`, `promptCommand`, `hashPrompts`, `ioPrompts`, `promptOf`, `promptPicks`,
  `showPrompt`, `closePrompt`).
- `GameCore.h/.cpp`, `GameHost.h`: `sensors_`, `prompts_` and the `sensors()/prompts()` virtuals removed.
- Callers: `Combat.cpp`, `ComputerPlayer.cpp`, `GameView.cpp`, `Save.cpp`, `PromptApi.cpp`,
  `apps/client/ClientCommerce.cpp`, tests `tests_fieldops.inc`, `tests_career.inc`.
- Docs: `docs/game-format.md`, `docs/ru/game-format.md` sensor API lines.
- Save layout and state hash unchanged.

## Evidence (Linux container, build-rel)
- `aiverse_tests`: 279947 checks, 0 failures.
- `tools/ecs/check_ecs.py --lower`: debt 378 → 376 (GameHost.h virtual_sim 39 → 37); `ecs_only_engine` PASS.
- Full build + CTest: see the landing commit message.

## Next
E3.2: Career subsystem (with `engine/game/disabled/Career.cpp` stub), then Commerce, FieldOps, Raid, ...
