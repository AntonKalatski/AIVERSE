# agent-playtest — final handoff (2026-12-12)

Branch `claude/project-thread-u6al7d`; stage 1 6daa6f2e, stage 2 449977d6; evidence re-recorded at 8dcaec1c after merging origin/main (6256865a).

Delivered: `engine/playtest` (Observer, report), `engine/game/PlaytestIntent.cpp` + `PlaytestHost.cpp`, `aiverse_headless
--playtest/--playtest-report`, `tools/playtest/playtest.py`, MCP `playtest_run` / `playtest_report_get`, Studio tool
panel `playtest`, skill `aiverse-playtest`, `docs/playtest.md`, tests `playtest_test`, `tool_playtest`,
`playtest_headless`, `playtest_mcp`. Evidence: `docs/evidence/agent-playtest-{native,driver,headless,mcp,guards}-2026-12-12.*`
(all exit 0, Linux x64 Release). Studio web: tsc + test:web pass locally.

Pass over 10 template games (2 seeds, 900 s): no crashes, script errors or nondeterminism. Skirmish: Red workers jam
repeatedly at about (57, 19) on every map and seed (cause not investigated); metaltide and underlord had one timeout each.

NOT RUN: macOS quick gate, native Studio capture, Windows/phones/web. Next: coordinator Mac gate; investigate the
skirmish base jam; `playtest.intent` for the actor module.
