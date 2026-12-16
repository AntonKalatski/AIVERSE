# ECS-only migration E3.10: triggers, match modes, AI seat rules and the vision cache leave GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- Authored triggers and areas (`TriggerSet`, read-only after setup) are the world resource `TriggersConfig`
  (`triggerSet(world)`). GameCore keeps a `shared_ptr<const TriggerSet>` to the same object for the Lua bridge
  (`GameCore::triggers()`), as with `RulesConfig` in E3.7. Overlays and editor scenario ops read the world.
- Match modes (`ModesRules`, read-only after `modesSetup`) are the world resource `ModesConfig` (`modesRules(world)`);
  `GameCore::modes()` reads the shared object. Bunker Wars AI reads the world.
- Map `players[i].ai` rules are the world resource `AIPlayersConfig` (by slot), read with
  `aiPlayerRules(sim, slot)`; `GameCore::aiPlayer()` is gone and `ComputerPlayer::applyRulesConfig` takes the sim.
  Not a seat component: every component pool must be in the save's pool list, and this is immutable map data.
- The derived vision cache is the world resource `VisionScratch` (never hashed or saved).
- GameCore now holds no per-match world data of its own beyond shared read-only config pointers, host services
  (compute devices, GPU steppers, the Lua VM) and setup JSON.

## Tests
See the landing commit message for the run on the merged tree.

## Next
E4: Native/Lua API v2 (use the shared API version constant from engine/core, owned by the 5.0 release thread).
