# agent-playtest — initial handoff (2026-12-12)

Owner: agents. Branch `claude/project-thread-u6al7d`. Target 4.1.0, roadmap item `agents/agent-playtest` (in-progress).

Existing pieces reused (no duplicates): `aiverse_headless` bot-vs-bot runner and `.rpl` replays (`engine/sim/Replay.h`),
`ComputerPlayer` bots acting through `Simulation::submit`, `tools/bots/sweep.py` map discovery, `Simulation`
diagnostic sources, MCP `balance_*` / `match_run` (balance remains their job; the playtest reports slot win rates only),
`lockstep_replay_verify` for replay checks, the generic Studio tool panels.

Plan: (1) `engine/playtest` observer + report, GameCore `playtest.intent` source and match driver, `aiverse_headless
--playtest/--playtest-report`, `tools/playtest/playtest.py`, MCP `playtest_run`/`playtest_report_get`, Studio panel,
skill, docs, tests; (2) evidence, manifest, squash into main, devlog, site.
