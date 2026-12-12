---
name: aiverse-playtest
description: Let bots play an AIVERSE game to find crashes, script errors, stuck objects, dead ends, idle players, frozen worlds, unwinnable matches and nondeterminism, with frames, replays, repro commands and bot-vs-bot balance numbers.
---

# Agent playtest

Reference: `docs/playtest.md`. Code: `engine/playtest/Playtest.h`, `engine/game/PlaytestHost.h`, `tools/playtest/playtest.py`. No library target to link; it ships in `aiverse_game`.

1. Pick the entry point.
   - Whole game, every map, hard crashes caught: build `aiverse_headless`, then
     `python3 tools/playtest/playtest.py --headless <build>/aiverse_headless --project <game> --seeds 1,2,3 --max-seconds 900 --jobs 2 --out playtest-out`.
   - Open map from MCP or Studio: `playtest_run {"runs": 4, "seed": 1, "seconds": 900}`; read back with `playtest_report_get`. Studio: panel **Playtest**.
   - One run by hand: `aiverse_headless --project <game> --seed 3 --playtest out/`, then `aiverse_headless --playtest-report out/`.
2. Read `summary.json` (or the MCP result) first: `failed`, `classes`, `incidents` by kind, `imbalance`. Open `report.html` for frames.
3. Failures first (`crash`, `script-error`, `nondeterministic`). Reproduce with the run's `repro` command or replay (`aiverse_headless --replay <rpl>`, `lockstep_replay_verify`). Nondeterminism: `skills/verification/aiverse-determinism-triage`.
4. Findings next. `stuck`: frame shows the objects (red ring) and their goal (gold line); check terrain, blockers and pathing at that spot (`skills/ai/aiverse-bots-debug`). `dead-end`: the player commands but nothing of theirs changes; check costs, prerequisites and rules for what the bot keeps ordering. `idle`: the bot has nothing to do; check the map's start resources and the bot config. `frozen` / `timeout`: missing or unreachable victory condition, stalemate.
5. Balance: win rates count decided matches; `imbalanced` needs at least 6 decided matches. Confirm with `balance_batch` (`mirror` on) and fix units with `skills/workflow/aiverse-unit-balance`, not the bot.
6. Fix, then rerun the same seeds and compare `summary.json`. Report seeds, sample size, findings before/after; a bot-vs-bot result is not proof against people.

Rules: bots act only through the player command stream (`Simulation::submit`), never through internal hacks; the observer is read-only. A gameplay module that wants stuck detection registers the `playtest.intent` diagnostic source (format in `engine/playtest/Playtest.h`); do not add a second observer or report format.
