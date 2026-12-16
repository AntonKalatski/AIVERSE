# Native/Lua v2 · Shared match queries · 2026-12-16

Local claude/project-thread-pmoarn, code 61a82c7333827a456c23ae5c19b34d498a78d2d8. Merged origin/main 67f600ec70 in cdc854a1f68e4670cba4ddb1f1d392ac57612dbd before work.

- engine/game/GameQueries.h, GameCore.h/.cpp, GameCoreAccess.cpp, Dungeon.cpp, Skills.cpp, SkillObjects.cpp,
  MechEconomy.cpp, Lanes.cpp, Routes.cpp. Shared ECS lookups for hostility, costs, card readiness,
  positions, routes, screens and grid height. Access declarations include immutable inputs.
- engine/game/Script.h, ScriptEngine.cpp and ScriptApi.cpp. Shared immutable command definitions, one
  cooldown owner in ScriptStore. Const sparse reads, including the radius grid. Actions stay in the
  simulation VM. Both VMs can read modes and player abilities. Stats still use GameHost::stat.
- engine/game/ScriptRoutes.cpp, ScriptTerritory.cpp, ProgressionApi.cpp, ServicesApi.cpp, DrivingApi.cpp,
  EncountersApi.cpp, RaidApi.cpp, CommerceApi.cpp, GridFieldsApi.cpp, NativeLua.cpp. Config lookups
  use the world. Raid and commerce policies use existing GameHost operations. No module ABI changes.
- tests/game/script_data.cpp exercises both VMs with a null Vm::module and checks unchanged saves.
  tests/game/script_queries.py audits direct access in bound bodies, not transitive dependencies.
  CMakeLists.txt registers script_query_access. API and owner notes in docs/native-modules.md,
  docs/scripting.md, docs/agents/ecs.md and skills/workflow/aiverse-lua-gameplay/SKILL.md.
- Scope and paths in docs/features/native-lua-api-v2.json, docs/devlog/systems.json and
  native-lua-api-v2-initial.md. Read docs/agent-handoffs/lua-lab-seat-indices.md before any further
  tests/checksums/baseline.txt change. Only the three proven E1.1 index changes were recorded.

## Verification

Focused deterministic Mac arm64 Apple Clang C++20 -O1 -DNDEBUG, read-only Release archives as in
ecs-only-migration-e4-3b.md. Rebuilt affected game objects plus Combat, PlaytestHost, Save, Script,
headless main and test consumer to account for the private ScriptEngine layout. Link local objects
before the archives. The first ScriptTerritory compile caught a const queue in the set_position
action. Restored that mutable lookup and rebuilt. Dedicated targets aiverse_script_data_test,
aiverse_headless. A clean integration build must rebuild all Script.h consumers.

Command and results in docs/evidence/native-lua-v2-queries-mac.json and companion .log.txt. PASS script_data, 112 bindQ registrations,
all 2629 checksum records and 3 final references, seed 1 replay and three 100-tick restore checks,
ECS debt, registry, layers and strict skill audit. First paired 120 s trial before commit was
430 vs 427 ms median. Clean code repeat below. Both measurements include other disk and CPU load.
Do not infer a speedup from small differences.

before sim ms [454, 435, 428, 458, 425, 460, 425] median 435
after sim ms [480, 420, 418, 430, 419, 417, 417] median 419

NOT RUN complete template matrix, full Mac quick (integrator), CI, float, other platforms and GPU.
No new independent vector kernel. See docs/agents/ecs.md for sparse joins and ordered control.
Next E7 presentation storage on the ECS side. Native lifecycle, typed NativeState and SDK migration
remain outside the query work. Leave PR #621, renderer, Studio and network changes with their owners.
