# Agent playtest

Bots play your game on their own and look for problems a person would otherwise find by playing: crashes, script
errors, objects that try to move but stay where they are, players who keep giving orders that change nothing, players
who stop playing, a world where nothing happens any more, matches nobody wins and simulations that do not replay the
same way. Every finding comes with a top-down frame of the moment, every run with a replay and the exact command that
reproduces it, and all runs together give bot-vs-bot balance numbers. The result is a report page (`report.html`,
`report.md`) and a `summary.json` for agents. Since 4.1.0.

Skill: `skills/verification/aiverse-playtest/SKILL.md`.

## Three ways to run it

| Where | Command | Catches hard crashes |
|---|---|---|
| Terminal, every map x seed | `python3 tools/playtest/playtest.py --headless <build>/aiverse_headless --project <game> --seeds 1,2,3 --max-seconds 900 --jobs 2 --out playtest-out` | yes: each run is its own process |
| Terminal, one run | `aiverse_headless --project <game> [--map maps/x.json] --seed 3 --max-seconds 900 --playtest out/` then `aiverse_headless --playtest-report out/` | no |
| MCP / Studio | `playtest_run {"runs": 4, "seed": 1, "seconds": 900}`, `playtest_report_get`; Studio panel **Playtest** (Gameplay group) | no (exceptions only) |

The terminal driver runs `aiverse_headless --playtest` once per map and seed. When a runner dies (signal, abort) or
hangs past `--wall-timeout`, the driver writes a `crash` run itself: the last tick the runner reported
(`Playtest-tick:` lines), the end of its error output, the partial replay it saved every 30 game seconds and the repro
command. The simulation is deterministic, so the same seed reproduces the crash. Exit code 1 when any run crashed, hit
a script error or was nondeterministic.

`playtest_run` plays the open map inside the editor or the MCP server and writes into a project-relative folder
(default `playtest/latest`). It never changes game data. A C++ exception becomes a `crash` finding; a fault that kills
the process needs the terminal driver.

Knobs (all three): difficulty 0/1/2, `stuckSeconds` (30), `deadEndSeconds` (180), `idleSeconds` (240),
`frozenSeconds` (90), frames on/off, determinism check on/off.

## What it finds

| Kind | Meaning | Fails the run |
|---|---|---|
| `crash` | exception, signal, abort, hang or setup failure | yes |
| `script-error` | a game script reported an error | yes |
| `nondeterministic` | the run's recorded commands, re-simulated in a fresh simulation, end with a different checksum | yes |
| `stuck` | objects that want to move (the module's intent source) but stay within 1 world unit for `stuckSeconds`, farther than 2 units from their goal (closer is waiting in a crowd at the destination); nearby ones form one finding with their goal, and later jams at the same spot add to it (`repeats`) | no |
| `dead-end` | a player keeps issuing commands, but for `deadEndSeconds` none of their objects appear or disappear and no event is theirs | no |
| `idle` | an alive player issues no command for `idleSeconds` (sides the map marks `waves` / `monsters` are exempt) | no |
| `frozen` | nothing moves and no event happens anywhere for `frozenSeconds` | no |
| `timeout` | no winner by the time limit (stalemate, unreachable objective, missing victory condition) | no |

A run's class is its failure (`crash`, `error`, `nondeterministic`) or else its outcome (`win`, `draw`, `timeout`).
Findings are listed separately for review: a stuck worker in a long match is worth a look, not a red build.

## Report

`OUT/report.html` (and `report.md`): result, a table of runs (class, winner, length, findings, replay, repro), balance,
findings with their frames, timeline frames. `OUT/summary.json` (`aiverse.playtest.summary/1`): classes, findings by
kind, per slot games / decided / wins / win rate with a 95% Wilson interval, expected share and an `imbalanced` flag
(at least 6 decided matches and the expectation outside the interval), commands and peak objects per game, module
counters (built / trained / lost / gathered per type on GameCore), match length. `OUT/runs/<map>-s<seed>.json`
(`aiverse.playtest.run/1`) holds one run; `OUT/frames/` the PNG frames; `OUT/replays/` the `.rpl` replays, which
`aiverse_headless --replay` and `lockstep_replay_verify` check.

Win rates count decided matches only. Bot-vs-bot numbers measure the built-in bots on the chosen seeds; they are no
proof of balance against people (deeper balance work: `balance_batch`, `balance_duel`, `balance_matrix`).

Frames are top-down pictures of the simulation state, not rendered screenshots: blocked cells grey, objects coloured by
player, the finding circled in red and, for stuck objects, a gold line to where they wanted to go. Watch the moment in
the game client by opening the run's replay.

## How it works

- `engine/playtest/Playtest.h` — `playtest::Observer` and the report functions. It only reads the simulation:
  `Transform` / `Owner` through const ECS iteration, the tick's events, executed commands and the optional diagnostic
  source `playtest.intent`. It never submits commands, never writes state and is not part of any checksum (the tests
  compare checksums with and without it).
- `playtest.intent` (`Simulation::registerDiagnosticSource`): any gameplay module may register it to report the map
  rectangle, blocked cells for frames and `movers` (objects that currently want to move, with their goals). GameCore
  registers it in `engine/game/PlaytestIntent.cpp` from `Mobile`; without the source stuck detection is off
  (`stuckDetection: false` in the run) and everything else works.
- `engine/game/PlaytestHost.h` — `runPlaytestMatch`: ComputerPlayer bots in every seat, acting only through
  `Simulation::submit` (the player command stream, the same input a human player's UI sends; no internal shortcuts),
  per-player counters from events, script-error watch, replay with checksums, and the determinism check.
- `aiverse_headless --playtest` / `--playtest-report`, `tools/playtest/playtest.py` (reuses `tools/bots/sweep.py` map
  discovery), `apps/editor/core/PlaytestOps.cpp` (`playtest_run`, `playtest_report_get`), Studio tool panel `playtest`.

Scope: projects on the GameCore host (grid and world-space maps through HostSystems). Stuck detection needs a module
that publishes `playtest.intent`; projects of the separate `actor` module run their own headless path and are not
covered yet.

GPU twin: `GPU-TWIN: exempt` for `engine/playtest/Playtest.cpp` (catalogue row `playtest.observer`). The observer is
diagnostic bookkeeping sampled once per game second plus a rare debug raster of a few dozen report frames; it never
feeds the simulation and is dominated by the simulation step it watches. The report, driver and intent snapshot are
control / I/O code.

Tests: `playtest_test` (observer on a probe module: stuck, dead end, idle, passive slot, frozen, timeout, crash class,
frames, report pages, Wilson flag, checksum unchanged), `playtest_headless` (real template game, replay verify, same
checksum as a plain run, report, driver), `tool_playtest` (driver: signal crash and hang become crash runs with tick,
partial replay and repro), `playtest_mcp` (`playtest_run` / `playtest_report_get`, project confinement, game data
unchanged, replay verifies).
