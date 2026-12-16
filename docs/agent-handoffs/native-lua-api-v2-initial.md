# native-lua-api-v2 — initial handoff

Owner: ecs
Branch claude/project-thread-pmoarn at ef407bfe5d28e3217382f664a1162d12ddc5400b
First slice reads committed ScriptData from const World without a GameCore or Lua VM. Preserve same-handler Lua reads.
Paths in docs/features/native-lua-api-v2.json.
Tests: NOT RUN
Risk of stale handles, unintended component writes or lost pending edits. ABI, Studio, E7 and network excluded.
Next verify a declared read-only consumer, same-handler Lua parity, rollback and saves.

## Player queries · 2026-12-16

Local continuation from c6878c1a61a948c630556711007c8e09b45865bf. Share a checked const World seat query across native systems and
Lua player, player_alive, players and team. Test out-of-range integers before narrowing, generation
checks, read declarations, snapshot and save continuation. Leave hostility and ABI to their owners.

## Local 5.0 follow-up · 2026-12-16

From cdc854a1f68e4670cba4ddb1f1d392ac57612dbd with origin/main 67f600ec70. Cover all bindQ functions and shared filter helpers. Check hostility including neutral slots, resources, stats, command cooldowns and abilities. Keep actions and ABI out of this change. Recheck all three historical golden rows before any targeted changes.
