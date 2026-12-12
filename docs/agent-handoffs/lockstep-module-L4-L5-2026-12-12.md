# lockstep-module L4-L5 — module facade, target, project setting, MCP, Studio, skill, docs

Owner: network. Branch: claude/project-thread-pe2gdo. Stage commits: L4 28a02ed9, L5a 921ab98e, L5b bb68f38e; evidence commits 82066044..660ce395.

## What changed
- L4: `engine/net/lockstep/Lockstep.h` facade (mode guard, Rollback, NetClient, Replay v2, ReplayKeyframes, Desync, MatchRecord, ProjectMultiplayer); CMake INTERFACE target `aiverse_lockstep` (alias `AIVERSE::lockstep`) over aiverse_net + aiverse_net_server; `engine/net/lockstep/ProjectMultiplayer.h` checks game.json `multiplayer.mode` (none/server/lockstep): lockstep needs an EXPLICIT `simulation.numericMode: "deterministic"`, missing or float is an error; `aiversebuild` refuses such projects.
- L5a: editor ops / MCP tools `lockstep_project_get`, `lockstep_project_set`, `lockstep_replay_verify`, `lockstep_desync_report`, `lockstep_desync_diff` (apps/editor/core/LockstepOps.cpp; paths confined to the project; module "game"); audit family "lockstep"; CTest `lockstep_mcp`.
- L5b: Studio "Lockstep" panel (studio-web tool panel, dock-right, gameplay group; native StudioTools group); skill `skills/network/aiverse-lockstep`; docs/lockstep.md, link from docs/battle-net.md, docs/numeric-mode.md rows updated.
- GPU-TWIN: exempt — networking, recording and diagnosis are control/IO.

## Tests (Linux x64 clang Release, deterministic build; evidence JSON in docs/evidence/lockstep-module-*-2026-12-12)
- aiverse_tests: 279648 checks, 0 failed.
- aiverse_net_tests: all lockstep/replay/desync/rollback tests pass; full run has 1 failure, `transport_udp_survives_packet_loss` (IPv6 loopback absent in the container; transport code untouched; fails 3/3 on retries).
- lockstep_mcp: verify 1200 ticks / 60 checkpoints; desync report 579 sections at tick 400; diff of equal reports "no difference".
- tools/mcp/audit_registry.py PASS; Studio web: tsc, npm run test:web, vite build OK.
- Guards: numeric_mode_debt ok; genre guard unchanged (ident 0, game 0, word 5); skills catalog check and strict audit OK; check_contracts 0 errors.
- NOT RUN: AiverseGame link and interactive client session, native Studio capture, Mac quick gate, other platforms, float build (engine-wide float compile is still the numeric thread's work).

## Limits
- In-client desync report replays the whole match synchronously once.
- In-client playback of network-match replays is not wired (aiverse_headless verifies them).

## Next
Mac quick gate on the merged tree plus a Studio Lockstep panel capture (via coordinator); squash to main after user approval; devlog + roadmap done + site publish; notify the fixed-point thread that L2 (Hash.h sections) is in main.
