---
name: aiverse-balance-lab
description: Reuse AIVERSE C++ mirrored round-robin cases and aggregate faction outcomes when implementing balance-lab in an external native game project or host tool.
---

# balance-lab

Read `docs/application-packages.md`, `libraries/include/aiverselib/app/Balance.h` and the matching catalog entry.

1. Use roundRobin with identical seed lists and swapped starts. Record actual player-to-faction mapping. Use addSample only for completed matches/draws; keep time limits separate. Run playlab.py against prepared project variations; report sample counts and seeds, not unsupported confidence claims.
2. Link `AIVERSE::lib_balance_lab` from the project's native target; keep host presentation and tools outside NativeModule tick callbacks. Use `AIVERSE::lib_balance_lab` only for engine Command adapters.
3. Follow `examples/libraries/app` and `tests/libraries/app_tests.cpp` for compiling API usage. For rewards also read `tests/libraries/app_meta_tests.cpp` and `skills/meta/meta-game/SKILL.md`.
4. Pin with `python3 tools/libraries/catalog.py pin balance-lab --project /absolute/project`. Check the pin on upgrades; never copy a fork into the game.
5. Run `python3 tests/libraries/run.py`, `python3 tests/libraries/native_consumer.py`, `python3 tools/libraries/catalog.py check`. Run `python3 tests/libraries/app_tools.py --binary /absolute/aiverse_app_tools` for tool workflows.

Keep coverage claims exact. This package does not install client/editor hooks automatically.
Persist any gameplay-affecting state through NativeState and include it in restore checks.
For visual wiring inspect real engine screenshots; compile-only RmlUi checks are not visual QA.

Build selection: `AIVERSE::lib_balance_lab`; native OBJECT modules call
`aiverse_native_use_libraries(target balance-lab)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

For an offline loss-rate curve or per-level bounds, run
`python3 -I -B tools/balance/curve.py examples/libraries/app/difficulty.json`.
Follow docs/application-packages.md for matched Playlab trials with a local
headless binary. Report counts, seeds and unmet targets. Recheck with unseen
seeds before using the proposed sequence of preset IDs.

For Studio authoring open Balance → Difficulty. Call balance_curve_get,
then balance_curve_preview with the measured spec. Compare warnings,
loss rates and signed deviations for all levels. Preserve mirrored starts
on report import. After review call balance_curve_set with that same spec
and expectedVersion from the read. Reload on conflict. Project history owns
the saved plan, and a live match never changes through these operations.
See docs/application-packages.md and tests/difficulty_curve_mcp.py.

For adaptive curves read balance_curve_catalog. Choose a first-attempt
loss shape and check its sampled endpoints. In Studio use Save targets
with empty presets until actual counts are available. For built-in
two-player controllers run balance_curve_trial once per seed and candidate.
One call already mirrors the seats. Keep map and rules
revision fixed, discard incomplete seeds for all candidates, and inspect
start bias. Use cohorts with increasing from levels and identical ordered IDs.
Import examples/libraries/app/difficulty-profiles.json for an illustrative
three-stage campaign. To test real hero progression, set heroLevel on
balance_curve_trial and use previewOnly to check both starts. Omit heroLevel
for map defaults. Keep the requested level with its measured profile for each
cohort. Bot economic style is independent of hero XP. Use balance_curve_evaluate to check policy limits,
low samples, exclusions and ranked suppression. Carry forward each player's
state with increasing checkpoints. Never apply gameplay adjustments in
ranked PvP. Review the saved plan with its game owner before runtime use.

For parameter search enumerate balance_curve_catalog with tuning, then use
the same allowed lists and variant IDs in balance_curve_trial. Compare both
starts and identical seeds, keeping only complete rows across both builds.
Use the grid in the reviewed spec and read settings by ID. Test the chosen
plan on unseen seeds. The heatmap uses measured deviations and flags a
20 percentage point difference between hero levels. Check the sample count
before drawing conclusions. For power, pass project scores as actual and
reference pairs under observation.build or supply powerPercent directly.
See docs/application-packages.md and examples/libraries/app/difficulty-search.json.

## Forecast and A/B review (5.1)

Use balance_curve_study with source target or measured for a draft. Set forecast
players, attemptSeconds, maxAttempts, retryPercent, initial, cost and reward.
Separate blocked attempts from exits and report the assumptions with the outcome.
For a saved measured A and same-length draft B use balance_curve_experiment
with start, a fresh id, percentB, spec and expectedVersion. Route on the host
with meta::difficultyArm. Count deduplicated first attempts with DifficultyAttempts.
Use only aggregates shaped like examples/libraries/app/difficulty-study.json.
Send rows, experimentId and current expectedVersion without spec to study.
Compare the intervals against A targets. Treat small samples as inconclusive.
A and B forecast sources require at least 30 players per level in that arm.
After review promote or rollback using the latest version. After promote,
rollback restores A until finish releases the backup. Keep player identities
on the server. Review deployment separately from project edits.

For a configured server feed use balance_curve_study with server=true and
expectedVersion. Omit spec, experimentId and rows. The operator selects one
local AIVERSE_DIFFICULTY_REPORT at host launch. Compare capturedAt with the
review window. Refresh replaces the counts. Reject stale, mismatched and
partial reports. On the host, create a meta::DifficultyWindow per deployed
manifest and reporting window. Record deduplicated outcomes and atomically
publish each nonempty snapshot. See docs/application-packages.md.
