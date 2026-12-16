# Native and Lua API v2 · component query · 2026-12-16

Local branch `claude/project-thread-pmoarn`, code `70f296e4dc1feb1b0d22a90c0f3bcfcb237883c6`,
after E4.3a `9348ba35ad2d85401346989e2d8350efad23b7a5` and handoff `ef407bfe5d28e3217382f664a1162d12ddc5400b`.

## Contract and scope

- engine/game/Script.h and Script.cpp expose `game::hasScriptDataKey(const World&, Entity, const char*)`.
  ScriptEngine.cpp and ScriptApi.cpp use the const component lookup for committed reads. Pending handler edits
  still use Lua. No new VM, pool, save fields, ABI or simulation algorithm. NativeModule still has GameCore
  lifecycle parameters. This is the first read query only. No PR #621, E7, network, Studio or renderer edits.
- tests/game/script_data.cpp checks a declared reader after scripts, live Lua key tests and filtering, false
  values, missing data, reused indices, clearing, timer delivery, both snapshot modes and disk recovery.
- docs/native-modules.md, docs/scripting.md, skills/workflow/aiverse-lua-gameplay/SKILL.md, docs/agents/ecs.md.
  Roadmap and policy reference docs/features/native-lua-api-v2.json. The dependency is the ScriptData publication
  in ecs-only-migration. Both roadmap entries stay in progress.

## Verification

Focused deterministic Mac arm64 Apple Clang C++20 with -O1 -DNDEBUG for local objects. Read-only Release
archives from 615395dddef426f6cf3b03297f183d4c0d9ccb89, identical engine, apps/headless and lua_lab sources
to merge 595623f0f72f5354d27713efc08327545026fb5d. Recompiled ScriptEngine.cpp, ScriptApi.cpp and Script.cpp
and linked them before the archives in both executables. Recompiled the test and apps/headless/main.cpp.
Local helper `bash "$B/build.sh" tests/game/script_data.cpp engine/game/ScriptEngine.cpp engine/game/ScriptApi.cpp engine/game/Script.cpp`.
The first headless helper selected the test object by mistake and stopped before linking. Corrected to main.cpp.o.
For a dedicated CMake build use targets aiverse_script_data_test and aiverse_headless. No shared cache edits.

Clean-SHA command and log in docs/evidence/native-lua-v2-key-mac.json and .log.txt. PASS script_data, lua_lab
seed 1 with `--verify-restore-at 2 --verify-restore-ticks 100` (snapshot, disk and fresh disk from tick 40),
`--replay` (9221 ticks, 396 commands, 461 checkpoints), check_ecs.py (313 existing), check_registry.py and
check_layers.py (zero inversions). `python3 tools/skills/audit.py --strict` reported zero errors and warnings.
`python3 tools/agents/audit_compliance.py --base 25a0faacfc --allow-partial` passed two manifests.

Compared the same headless runner with and without the three new objects, each using
`--project tests/checksums/games/lua_lab --seed N --quiet --checksum-log "$LOG"`.
All 2629 checksum rows including final rows match byte for byte. The checked-in tests/checksums/baseline.txt
differs in all three cases on **both** builds. The golden comparison fails and the baseline is unchanged.

| Seed | Rows | Control and branch | Repository baseline | SHA-256 of each matching log |
|---|---:|---|---|---|
| 1 | 462 | fb4eba5b78b09493 | 83641ec906094002 | 919769fe0340b2fdf7f0921807d2fd3df69548a959d6d643634c2c50ca2fd079 |
| 2 | 1527 | b137b821323ec7e4 | 54be03adc4f9c9af | 70c7d018212516f08c4ce6bce05cd065cc8ffad9f9a26017728e0c2a36aa17f5 |
| 3 | 640 | 9e268bd3d0da00af | 96bd5e21f9a3ef7f | d5efc84440b4188c78ff1238cf1c4a9f228bfe8bc3596f1c0baaf5e2d2d9ad1c |

NOT RUN full Mac quick (disk load constraint), all templates, float, other platforms, GPU and CI (local only).
No performance acceptance. Next isolate the inherited golden drift before any baseline update. For E4.3b move
timer ordering and area membership from ScriptStore into saved components with an explicit compatibility plan.
Continue replacing GameCore-dependent reads incrementally. NativeState choice remains open.

## Player seats · 2026-12-16

Local claude/project-thread-pmoarn, code 0932c8298781820057213bc833370185378021a6, after E4.3b
ecadda9a6902be9f253b22f294d88a2f27f6072b and handoff c6878c1a61a948c630556711007c8e09b45865bf.

- engine/game/Script.h and Script.cpp provide game::playerInfoAt(const World&, int64_t). It borrows
  the PlayerInfo component via PlayerRoster and validates full-width slots and entity generations.
  ScriptApi.cpp uses it for player, player_alive, team and player argument checks. players iterates
  ConstPlayerList. player reads the optional economy through the const overload.
- In a local copy of tests/game/script_data.cpp linked to E4.3b, Lua observed game.player(257).slot == 1
  and game.player_alive(257) == game.player_alive(1). The old binding narrowed before lookup.
  The checked-in test now requires nil and false. Also checks player lists, valid teams and liveness,
  negative and large slots, missing components, defeated seats, stale handles and declared read access.
- Updated docs/native-modules.md, docs/scripting.md, docs/agents/ecs.md, skills/workflow/aiverse-lua-gameplay/SKILL.md,
  docs/devlog/systems.json, native-lua-api-v2-initial.md and both applicable test reports in docs/features/.
- Focused deterministic Mac arm64 build as in ecs-only-migration-e4-3b.md. Recompiled ScriptApi.cpp,
  Script.cpp and tests/game/script_data.cpp and relinked both local runners. Dedicated CMake targets
  aiverse_script_data_test and aiverse_headless. No shared cache modification.
- Clean-SHA run in docs/evidence/native-lua-v2-players-mac.json and companion .log.txt. PASS focused tests, access audit,
  deep and COW rollback, disk continuation, seatless saves, all 2629 checksum rows vs the pre-E4.3a
  control, three 100-tick restore paths, seed 1 replay (9221 ticks, 396 commands, 461 checkpoints),
  ECS debt (313 existing), registry, layers and strict skill audit. FAIL historical golden for
  seeds 1–3. See docs/agent-handoffs/lua-lab-seat-indices.md. No golden changes.
- NOT RUN full quick (disk load constraint), CI, float, other platforms, GPU or benchmarks.
  Next migrate remaining GameCore-dependent reads, including resource lookup and hostility with
  neutral semantics. This stage leaves native lifecycle signatures and ABI, Studio, network, E7 and
  rendering untouched. Both features remain in progress. E4.1b NativeState awaits an owner decision.

## 2026-12-16 · 5.0 local integration checkpoint

Shared query code 61a82c7333827a456c23ae5c19b34d498a78d2d8, see native-lua-api-v2-queries.md.
Presentation history code 01d68ea2ccf06cf71ab6bdfb41458f1db50620bc, see ecs-only-migration-e7-1.md.
Three E1.1 index changes are verified and recorded. Both reports supersede the earlier golden failure.
Platform and release acceptance remain pending.
