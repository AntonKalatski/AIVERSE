# E4.3b · 2026-12-16 · ecs-only-migration

Local branch claude/project-thread-pmoarn, code ecadda9a6902be9f253b22f294d88a2f27f6072b, base e4ddfd5db3.
Origin/main 25a0faacfc remains integrated. No release or remote operations.

- engine/game/Script.h, Internal.h, ScriptEngine.cpp, GameCore.cpp, GameCoreAccess.cpp and Save.cpp.
  ScriptTimers and ScriptAreaMembership move out of ScriptStore. The first permanent seat anchors
  the match data across defeat. Maps without seats use world resources. The global Lua table, disabled
  flags and script command cooldowns remain in ScriptStore. No new entity allocation or save version.
- tests/game/script_data.cpp covers same-tick FIFO, nested timers, enter/leave/re-entry, seatless
  callbacks, deep and copy-on-write rollback, fresh disk continuation, access audit and rejected loads
  with reordered timers and missing membership rows. Both rejected loads leave the destination unchanged.
- See docs/agents/ecs.md, docs/agents/ecs-only-audit.md, docs/ecs-mechanic-composition.md, docs/scripting.md,
  docs/devlog/systems.json, docs/features/ecs-only-migration.json and ecs-only-migration-e4-plan.md.
- The initial seatless test failed on an empty save. A local probe showed 108 pools instead of 109.
  Materializing the counted PlayerInfo pool produced 1439 bytes and restored successfully. Fixed in
  Save.cpp at pool registration. The two-player control matched before and after the fix.

## Local verification

Focused deterministic Mac arm64 Apple Clang C++20 -O1 -DNDEBUG, same read-only archives and flags
as E4.3a. Recompiled the six implementation units including Script.cpp and ScriptApi.cpp and linked
them ahead of the archives with the test and headless objects. Local helper bash "$B/focused.sh".
Dedicated CMake targets aiverse_script_data_test and aiverse_headless. No shared cache modifications.
Local harness used the scheduledMatch fixture with the pre-stage and new engine. Compared checksums
after each of 12 steps and serialized bytes after steps 1 and 12. All matched. SHA-256 of saves in order

- 93f4047ae7f6780280b9b4c3ff6580c82813593d86df860f88ee1a49cc373c02
- 6f5f4772b0514b11a30bc5774695eec28d3bf7ac2d9131cb7e8d799facb4e859

Clean code command and log in docs/evidence/ecs-e43b-schedule-mac.json and companion .log.txt. PASS focused test,
all 2629 checksum rows on lua_lab seeds 1–3 vs the pre-E4.3a runner, snapshot/disk/fresh disk
100 ticks each, replay, ECS debt, registry and layers. FAIL against the historical golden on all three.
See docs/agent-handoffs/lua-lab-seat-indices.md for the isolated E1.1 index experiment. No baseline edit.

NOT RUN full Mac quick (disk load constraint), CI, float, template suite, GPU, other platforms or benchmarks.
Next continue native-lua-api-v2 player reads. E4.4 AI and the E4.1b NativeState decision remain open.
No ABI, network, Studio, E7 or renderer edits.
