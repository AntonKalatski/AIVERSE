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

# E4.3a · 2026-12-16 · ecs-only-migration

Local branch `claude/project-thread-pmoarn`, merge `595623f0f72f5354d27713efc08327545026fb5d`
from origin/main `25a0faacfc5449aeab361aedf61a7bbc0989a699`.
Code `9348ba35ad2d85401346989e2d8350efad23b7a5`.

- engine/game/ScriptEngine.cpp, Script.h and docs/scripting.md. Setup and the declared scripts system publish
  touched game.data tables to ScriptData. Observing a restored world skips stale pending VM writes during
  save validation. Global state is committed by scripts.flush at the end of each tick. No save layout, ABI, network, Studio or E7 changes.
- CMakeLists.txt registers tests/game/script_data.cpp. Scope recorded in docs/features/ecs-only-migration.json,
  docs/devlog/systems.json, docs/agents/{ecs,ecs-only-audit}.md, docs/ecs-mechanic-composition.md and the E4 plan.
- Original implementation failed the new first-tick nonempty blob check. Focused Mac arm64 deterministic
  build used `bash "$B/build.sh" tests/game/script_data.cpp engine/game/ScriptEngine.cpp` (local helper).
  Apple Clang C++20 with -O1 -DNDEBUG, linked read-only Release archives using the collider_shape link line
  from the compatible 615395ddde checkout (no engine source diff against the merge). No shared CMake cache
  changes. Reproduce in a dedicated tree by building aiverse_script_data_test and running CTest -R '^script_data$'.
- Clean commit run via `python3 tools/agents/evidence.py --id ecs-e43a-script-data-mac -- sh -c '"$B/script_data" && python3 tools/ecs/check_ecs.py'`
  passed. Checks include immediate blob and hash, clearing, timer dispatch, deep and COW rewind, eight per-tick
  checksums, identical final saves, dirty VM load, corrupt checksum rejection and no access violations.
  ECS debt 313, none new. Report in docs/evidence/ecs-e43a-script-data-mac.json.
- NOT RUN full quick, complete headless/template matrix, float mode, GPU, other platforms or CI (local only,
  disk load constraint). No new bulk algorithm. Per-tick serialization cost remains unmeasured.

Next use the committed component for native and Lua queries. E4.3b still needs timers and area membership
out of ScriptStore. E4.1b NativeState awaits owner decision. ABI belongs to PR #621.
