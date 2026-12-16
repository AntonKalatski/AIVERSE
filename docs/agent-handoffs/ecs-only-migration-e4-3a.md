# ECS-only migration E4.3a: Lua state lands in components every tick (2026-12-16)

Branch `claude/project-thread-pmoarn`. Plan: `ecs-only-migration-e4-plan.md`.

## What changed
- `engine/game/GameCore.cpp`: games with their own scripts register `scripts.flush` right after `scripts`; it calls
  `ScriptEngine::flush`, so `ScriptStore::state` and the touched `ScriptData` blobs are written every tick.
- `engine/game/GameCoreAccess.cpp`: entry `scripts.flush` (write ScriptData, writeResource ScriptStore, ordered).
- `engine/game/ScriptEngine.cpp`, `Script.h`: comments (flush is per tick; the observer flush stays as a no-op guard).
- `tests/tests_world.cpp`: `script_g3_state_lazy_flush` -> `script_g3_state_flushed_every_tick` (state is current
  after a step without any observer; a checksum changes nothing).
- Checksums are unchanged: the hash already flushed before reading the same data.
- Docs: ecs.md (E4.3a), ecs-only-audit.md, plan.

## Evidence (Linux container, build-rel, tree = main 173de23c + merge + this change)
- Full build rc=0; aiverse_tests 280066 checks, 0 failed; ctest (without vulkan/gles/metal/net_tests) 959/959.
- Not run: aiverse_studio (no Studio source touched); per-tick flush cost was not measured separately (it serializes
  only tables touched in the tick, which the checksum path did every tick in multiplayer already).

## Next
E4.3b: `ScriptStore` timers -> entities with `ScriptTimer`, `cmdReady` -> seat component, save version 19.
