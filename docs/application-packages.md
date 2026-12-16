# Application packages for native C++ projects

12 reusable packages extend the existing gameplay catalog. They are C++20 host policies and
composition APIs. They do not automatically replace the client, deploy a backend or generate a
finished game. Engine mechanics, command validation, RmlUi and meta economy remain authoritative.

## Public integration

```cmake
aiverse_native_module(ID my_game VERSION 1 ENTRY createMyGame SOURCES MyGame.cpp)
target_link_libraries(aiverse_native_my_game PRIVATE AIVERSE::libraries)
```

Include `<aiverselib/app/Binding.h>` etc. `libraries/` is included in source exports. The native consumer
example compiles these APIs from an external project and after relocation. Application UI/session
objects belong in the presentation host, **not** persistent NativeModule members or sim callbacks.
For gameplay command creation use the existing `AIVERSE::gameplay_native` adapter.

| Catalog ID | Header / API | Configuration and coverage |
|---|---|---|
| ui-binding | Binding.h / BindingModel, Actions | Bool/int64/string snapshot, changed-key coalescing, invalidation, bounded actions |
| screens | Screens.h / Screen, ScreenStack | HUD/build/unit/inventory/technology/pause/results descriptors, configurable rows, disabled reasons, modal routing, escaped markup |
| themes | Theme.h / layout, uiScale, themeStyles | Safe insets, column width/gaps/count, finite scale limits, validated RGB colors, spacing and font size |
| match-bridge | MatchBridge.h / grantMatch | Stable match/player identity, meta Economy transaction; repeated/conflicting grants handled by existing receipts |
| app-lifecycle | Lifecycle.h / send, loaded | Boot/menu/loading/playing/paused/results/error/stopped, generation ticket rejects cancelled loads |
| network-session | Session.h | Content fingerprint handshake, bounded reconnect, epoch rejection, ordered stream deduplication |
| content-mods | Content.h / resolveContent | Required dependencies, inclusive integer version bounds (maximum 0 means unbounded), conflicts, cycle rejection, stable order |
| balance-lab | Balance.h / roundRobin, addSample | Mirrored starts/seeds, per-faction win/loss/draw counts |
| play-scenarios | Scenario.h / ScenarioRunner | Exact tick actions + inclusive metric bounds; missing metric/rejected action/skipped tick fails |
| performance-budgets | Performance.h | Median, nearest-rank p95, peak, minimum sample count, absolute and relative baseline gates |
| change-planner | Planner.h / planChanges | Explicit recipe dependency closure, topological order, deduplicated touched files and checks |

Configuration lives in typed public structs; the host can populate them from its validated project
configuration. These are **not** new keys in the engine's game.json or generated gameplay settings.
The CLI accepts strict JSON examples from `examples/libraries/app/*.json`; unknown fields and
fractional integers fail. Do not invent settings consumed by neither loader nor host.

## UI and RmlUi

`examples/libraries/app` is a standalone CMake consumer. Its executable emits an RML document and
routes an enabled build action through the C++ screen model. The seven screen kinds share the row
model; projects supply labels, values, icons/custom markup and authoritative action callbacks.
This is a reusable screen composition layer, not seven fully styled production layouts.

For real documents include `libraries/adapters/rmlui/ScreenBinding.h` with engine root and
`third_party/rmlui/Include` include directories, linking the existing `aiverse_ui` host target.
Create `RmlScreenBinding` against a persistent root element, call `show(screen, translator)`,
and drain Actions into the ordinary command path. Destroy bindings before the document is closed
or reloaded. Supply `Localization::tr()` as translator. Runtime values are markup-escaped.
`applyBindings(root, model.drain())` updates text elements by ID; inspect missing IDs and call
`invalidate()` after root replacement/language changes. The host still owns visibility/focus,
scrolling, accessibility, platform safe areas and per-frame snapshot updates.

The RmlUi adapter is compiled against the real vendored headers. It has not yet been visually
verified in the client/editor; do not treat a generated RML document as completed visual QA.

## Match completion and meta

```cpp
#include <aiverselib/app/MatchBridge.h>
#include "engine/meta/Meta.h"
// economy is the authoritative profile's existing Economy, with durable Commit CAS.
auto result = aiverse::lib::app::grantMatch(economy, {matchId, playerId, "gold", 100});
// nullopt = invalid envelope/player; otherwise inspect meta::Result.
```

Link `aiverse::meta` (registered native modules use `aiverse_native_use_meta`). Grant only after authoritative
finalization, never on replay/prediction. Keep the match ID stable across retries. The first version
accepts one currency per receipt; use an explicit common extension for multi-currency match rewards,
not separate calls with the same match ID. The helper does not validate server signatures or persist
anything itself. Economy owns limits, receipts, conflicts and durable storage.

## Sessions and content

Session timestamps are host-supplied monotonic units; retryDelay uses the same unit. Pass epoch
on transport completion and message callbacks. Delivery sequence is one monotonically increasing
ordered stream for the whole logical session, preserved on reconnect. Use a separate session/stream
policy for independent channels; do not use this as a UDP reordering buffer. No sockets, matchmaking,
authentication, encryption or lockstep transport are installed by this package.

Content digests are metadata here. Verify bytes with existing catalog/content tools before mounting.
Resolution returns dependency order, not a path loader or override policy. Apply explicit project
mount rules and reject traversal/symlinks as appropriate. Native plugins remain trusted executable
code; dependency ordering is not a sandbox.

## Tools

Build either root target `aiverse_app_tools` or the standalone tests project:

```sh
cmake -S tests/libraries -B build/.temp/app-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/.temp/app-tests
build/.temp/app-tests/aiverse_app_tools plan examples/libraries/app/plan.json
build/.temp/app-tests/aiverse_app_tools balance examples/libraries/app/balance.json
build/.temp/app-tests/aiverse_app_tools performance examples/libraries/app/performance.json
build/.temp/app-tests/aiverse_app_tools content examples/libraries/app/content.json
build/.temp/app-tests/aiverse_app_tools scenario examples/libraries/app/scenario.json
build/.temp/app-tests/aiverse_app_tools screens examples/libraries/app/screens.json
```

All except screens emit JSON; screens emits RML. Exit 1 means validation/gate failure, 2 wrong usage.
`scenario` validates definitions; execution requires ScenarioRunner callbacks in the test host.
`plan` is read-only: it neither guesses semantics nor applies edits. Use existing `gameplay.py
recipe/apply` for supported rules mutations with staged engine validation and stale-base protection.

`playlab.py` runs the actual headless engine against prepared project variations:

```json
[{"id":"baseline-seed3","project":"/absolute/game","seed":3,"seconds":1800,"timeout":300}]
```

```sh
python3 tools/libraries/playlab.py --headless /absolute/aiverse_headless \
  --cases /absolute/cases.json --output /absolute/report
```

It records command, checksum, winner, sim milliseconds, wall seconds and separate logs. Time limits,
errors and process timeouts fail the run and are never counted as draws. The balance API needs the
actual player-to-faction mapping; do not infer factions from display names. Use mirrored starts and
identical seed lists. Timing measurements require the same hardware/build/quality and warm-up;
whole-match milliseconds are not frame latency samples. Genre kits list capability and acceptance
recipes; they do not manufacture maps, assets or acceptance metrics.

## Verification

Run `catalog.py check`, `tests/libraries/run.py`, `tests/libraries/native_consumer.py`, and
`tests/libraries/app_tools.py --binary /absolute/aiverse_app_tools`. Tests cover modal blocking,
escaping, cancelled loads, reconnect epochs, reward duplicate/conflict handling with real meta,
dependency cycles, scenario missed ticks, p95 boundaries and CLI failure exits. Integration into
simulation still requires engine determinism/restore and sample matches. Windows, mobile and web
SDK builds and actual RmlUi screenshots remain separate platform/integration checks.

### Template kits are Studio data

Genres exist only in Studio, as templates chosen at project creation. The sixteen kits (packages, acceptance
checks, display family, host integration) are `apps/studio-native/template-kits.json`, checked by CTest
`studio_template_kits`; see `skills/editor/aiverse-template-kits/SKILL.md`. No library or engine package names a genre.
The card, match-3, platformer and racing prototypes that once lived in `modules/genres` are removed;
their mechanics are library packages (`aiverselib/mechanics`) on the one host.

## Fit level presets to a difficulty target

Use `tools/balance/curve.py` for offline Balance Lab calibration. Difficulty
is the observed loss rate for a specified side. The designer orders the preset
IDs from easiest to hardest. Supply a curve of [level, probability] points
starting at level 1, or one [minimum, maximum] loss probability rule per level.
A curve has linear segments and may include recovery levels. For example, replace
the curve in the example with `"rules": [[0, 0.15], [0.2, 0.4], [0.5, 0.8]]`.

```sh
python3 -I -B tools/balance/curve.py examples/libraries/app/difficulty.json
```

The example counts are illustrative. With measured counts, use the same maps,
bots, seeds, mirrored starts and game version across variants. To obtain counts
directly, provide a trusted local configuration like the following. Prepare
two projects per preset, exchanging the starting positions. Each win/loss
label identifies the exact winner reported by the headless runner for that
start. Adjust the labels when changing sides. Paths are relative to the spec.

```json
{
  "seeds": [3, 7],
  "rules": [[0.1, 0.3], [0.3, 0.6]],
  "presets": [
    {"id": "intro", "starts": [
      {"project": "intro-left", "win": "Blue", "loss": "Red"},
      {"project": "intro-right", "win": "Blue", "loss": "Red"}]},
    {"id": "regular", "starts": [
      {"project": "regular-left", "win": "Blue", "loss": "Red"},
      {"project": "regular-right", "win": "Blue", "loss": "Red"}]}
  ]
}
```

```sh
python3 -I -B tools/balance/curve.py "$SPEC" --headless "$HEADLESS" --out "$BUILD_ROOT/calibration"
```

Keep the Playlab logs local. The output folder must be fresh. Check the prepared
maps yourself for symmetry and unique labels. Draws, timeouts, missing results
and unexpected winners invalidate this binary metric. Use a separate seed list
to test the resulting progression before adoption. Bot win rates may differ
from a human player's experience.

The fitter minimizes total squared distance to the target bands. Optional
`maxStep` bounds adjacent changes in preset index, including decreases. Ties
favor fewer changes in index distance. Inspect each level's signed deviation
and `allInRange` in the output. Unattainable targets still produce the closest
sequence. The game owner maps the selected IDs to existing settings. No live
rules or save files are modified. A preset's loss rate is pooled across starts
and reused on all levels, so use separate calibrations for different map pools.

GPU-TWIN: exempt — bounded offline host analysis of aggregate outcomes, up to 32
presets and 1024 levels. The match runner owns simulation.

Inspect `samples[].starts` when calibrating. `oppositeStartOutcomes` means a
preset won every observed game on one start and lost every game on the other.
Investigate map and slot effects before changing the game. With multiple presets
and identical observed rates, `identicalLossRates` leaves every selected preset
null. The reported rate and deviations still describe the common measurement.

### Studio balance panel

Open **Balance → Difficulty** with a game open. Draw target loss rates over
levels, or edit the level numbers and percentages. The first point stays at
level 1. Convert a curve to per-level intervals of ±5 percentage points,
clipped to 0–100%. The reverse operation uses each interval's midpoint.
Undo and redo preserve the last 50 draft edits. Reload discards a modified
draft after confirmation.

Under **Measured presets**, enter losses and total matches in the intended
preset order. Alternatively import the JSON in
[the example](../examples/libraries/app/difficulty.json) or paste a complete
calibration report from curve.py. Report import keeps the draft targets
and uses the measured samples, including mirrored side counts. Changing
a total clears that preset's side counts. A maximum step of zero keeps a
single preset throughout. The dashed series shows the selected presets'
observed loss rates. Review the deviation in percentage points from the
nearest allowed bound. Equal rates across multiple presets block applying
an arbitrary choice.

The native Workspace and MCP expose the same operations through Studio.

* `balance_curve_get({})` returns the saved spec, ordered preset IDs and an opaque version.
* `balance_curve_preview({spec})` validates the spec and calls the existing offline solver.
  This operation accepts aggregate measurements only. It cannot launch matches.
* `balance_curve_set({spec, expectedVersion})` recomputes the plan, verifies
  the saved version and writes `game.json.difficultyCurve`. The project document
  history owns undo and redo. Use the returned version for the next edit.

The project can read `difficultyCurve.presets[level - 1]` to select an authored
preset. The editor never mutates an active match or interprets a game's rules.
The project owns the mapping from these IDs to gameplay settings. The 128 KiB
specification limit accommodates 1,024 levels and 32 ordered presets. Python 3
and the engine tools directory are required. The GPU twin exemption covers
editor gestures, document transport and bounded offline fitting.

### Difficulty profiles in Studio 5.0

In Balance → Difficulty, choose a template and campaign length, then **Use preset**.
The target is the fraction of comparable first attempts expected to fail. The
short preview shows the beginning, midpoint and end of the source shape.
Studio resamples it at integer levels. A single level uses the opening value.
Short campaigns can skip intermediate peaks. Inspect the chart after applying.

| Template | Start / middle / end | Design intent |
| --- | --- | --- |
| Tutorial | 2 / 10 / 20% | Practice a new action in safety |
| Story | 5 / 15 / 30% | Keep retries infrequent |
| Classic | 10 / 30 / 50% | Increase steadily with unlocks |
| Waves | 10 / 35 / 55% | Alternate challenges and recovery |
| Steps | 10 / 30 / 50% | Hold a plateau before jumping |
| Accelerating | 5 / 20 / 75% | Let builds mature before the finale |
| Hardcore | 30 / 55 / 80% | Expect retries from the start |
| Boss peaks | 10 / 25 / 75% | Three spikes separated by recovery |
| Even contest | 50 / 50 / 50% | Constant odds |
| Survival | 5 / 40 / 95% | Test endurance in the last waves |

These are authoring suggestions. **Save targets** accepts an empty presets
array and stores no preset assignments. The host must check for this before
indexing. A fitted plan includes its measurements. The
[Studio import example](../examples/libraries/app/difficulty-profiles.json)
uses illustrative counts for novices at levels 1–3, average players at 4–8
and experts at 9–11, with hero levels 1, 2 and 3 respectively. The fitter minimizes squared deviations across the whole
campaign. Every cohort must keep the same ordered IDs, including at the
boundaries where maxStep still applies. Up to nine changes are supported.
Importing a single calibration report replaces the cohort tables.

Use `balance_curve_catalog` to enumerate the ten source shapes, virtual players
and opponents. Profiles supply editable example observations for manual probes.
For **Bot calibration**, `balance_curve_trial` accepts profile, preset, positive
seed and optional seconds (1–1800, default 900). It runs two independent
GameCore matches on copies of the open two-player map using the built-in
computer players. The profile changes seats. Returned win, loss, draw and
timeout refer to that profile. Check the revision across calls to avoid mixing
maps or rules. Studio tests easy, normal and hard on seeds 1 through N
(1–256) and drops a seed across all candidates if any leg is inconclusive.
A stop takes effect between pairs. One series is a smoke test. Check a larger
sample and unseen seeds before adoption. Inspect side bias and validate
against player data. For inventories, alternate controllers, different level
maps or human telemetry, import measured counts per cohort.

#### Testing hero progression

**Hero level** applies independently of the AI profile. The high and low
progression profiles still vary economy settings. Leave the field at 0 to
keep the map's original heroes. Set it to 1–255 and use **Check both starts**
to inspect level, XP, maximum health and armor on each side before a batch.
Each profile hero alive at setup must support the requested level. A missing
hero, a lower target than its starting level or unreachable XP thresholds
stop the measurement. The inspector handles up to 64 starting heroes per side.

For a map with heroes supporting level 3, call the following through
`balance_curve_trial` and remove `previewOnly` to play both legs.

```json
{"profile":"average","preset":"normal","seed":7,"heroLevel":3,"previewOnly":true}
```

Omit heroLevel for the original map. The two arrays in heroes contain the
profile player's starting units in each leg. Preview returns no outcomes.
The host invokes GameCore::addHeroXp on disposable simulations, using each
unit type's own cumulative XP thresholds. GameCore::stat reads effective
values from ECS. No inventory or skill choices are synthesized. This is
setup and inspection using existing systems, with no additional bulk solver.
The level travels with the profile when sides swap. Studio keeps the level
in spec.heroLevel or the corresponding cohorts entry with measured counts.
It describes the sample population and never overrides the live player's
level. Importing aggregate counts alone clears the previous attribution.
See tests/difficulty_curve_mcp.py for a symmetric hero fixture.

`balance_curve_evaluate` takes level, observation, optional spec (defaults to
saved), checkpoint and prior returned state. Start at checkpoint 1. Advance
strictly for the same policy and player. Base, target and signed offset use
thousandths of loss probability. The base is the midpoint for ranges. Missing
metrics are neutral by default. Observation inputs are project-owned.

| policy.mode | Observation and behavior |
| --- | --- |
| off | Default. Use authored settings |
| level | levelPercent relative to recommended level, 100 means equal |
| power | powerPercent relative to expected build, compensate powerShare / 1000 of the gap |
| winRate | Recent comparable wins and games. Compare to 1 − base loss after minGames. Differences of 10 or 20 percentage points give 5 or 10 points of correction |
| rating | Player rating minus reference rating in ratingGap, 100 points give 5 percentage points |
| assistance | failures in a row. Suggest hint at 3, resources at 4, ease at 5 and 7, offer easy mode at 10 |
| performance | Game aggregates health, time, resources and losses into performance, 0–1000 with a neutral 450–550 band |
| director | pressure at least 800 suggests recovery, at most 200 suggests challenge. Three checkpoints between cues |
| smart | Integer weights for base, power, performance, wins and retries. Default 40/20/20/15/5. Total 100 |

Defaults are ease 250, harden 200, step 50, minGames 10 and powerShare 600.
The step limits the change in correction per checkpoint. Authored difficulty
changes remain independent. Excluded levels and ranked observations suppress
adaptation. Ranked results have no suggested gameplay preset. Use only the
matchmaking owner in competitive play. A recommendation may keep the authored
ID if no measured alternative improves the target within the correction and
index bounds. Hints and resource suggestions are intents. The game owns
authorization, one-shot delivery, per-player state, saves and replay.

For native checkpoints use `aiverse::lib::adviseDifficulty` from
`aiverselib/BehaviorAdaptive.h` with DifficultyPolicy, AiDirectorState,
DifficultyObservation, base loss and a monotonic checkpoint. Reset state when
switching players or policies. The function is bounded host control around
the existing AI director. The editor uses the same policy and existing
simulation driver. No additional bulk compute kernel or ECS authority is added.
See tests/libraries/behavior_adaptive_tests.cpp and tests/difficulty_curve_mcp.py.

### Measured parameter search and difficulty heatmap

Use **Balance → Difficulty → Bot calibration → Parameter search** to test
specific allowed values. Each comma-separated field defines a list of integers.
A blank field leaves that setting untouched. Studio starts from the normal
opponent. Each candidate uses all chosen values together. The game and map
files remain unchanged until the author explicitly saves a reviewed plan.

| Key | Allowed values | Meaning in the trial |
| --- | --- | --- |
| hpPercent | 10–300 | Scale maximum and current HP on starting non-structure units of the opponent, preserving the initial health fraction |
| thinkTicks | 1–3600 | Number of ticks between built-in AI decisions |
| waveCountPercent | 10–300 | Scale each opposing spawn group's count, rounding to the nearest integer with a minimum of one |
| waveIntervalPercent | 10–300 | Scale opposing wave times and repeat intervals from the start of the match |
| rewardPercent | 10–300 | Scale positive resource bounties on all unit types for both sides |

For percentages 100 keeps the original magnitude. Each selected setting needs
applicable project data. Wave tuning requires opposing waves on both starts.
Health adjustment uses the existing ECS buff system at setup. Newly spawned
units keep their normal stats. These are bounded editor operations on copies
of the simulation inputs. The existing game systems still own the simulation.

The native Workspace and MCP flow uses the existing operations.

1. Call balance_curve_catalog with a tuning object to enumerate 2–32 distinct
   combinations. The order follows the table above, alternating direction
   at each boundary to change one parameter between consecutive candidates.
   The author controls ordering within each list. maxStep limits index jumps,
   which may differ from measured difficulty jumps.
2. Pass the same tuning object and each returned variant ID as preset to
   balance_curve_trial. Each call plays both starts. previewOnly reports
   the first loaded wave and bounty when available. Run identical seeds for
   every variant and discard the whole seed if any leg draws or times out.
   Changing the map or rules aborts the batch. To measure sensitivity,
   run the same set again with a second heroLevel. Studio does this with
   **Compare level**. Its default 0 disables the comparison.
3. Put the measured rows in catalog order in spec.presets and each cohort.
   Include spec.tuning. Optional comparison counts on every row in a cohort
   must use the same second hero level and match count as their primary row.
   The existing global fitter in balance_curve_preview selects the plan
   against the primary counts alone. Comparison measurements only affect
   diagnostics. Remeasuring the first stage on a different grid replaces
   incompatible stages in the draft. Undo restores them.
4. Save with balance_curve_set and the prior version. Look up a level's
   settings using game.json.difficultyCurve.settings and the saved ID at
   presets[level - 1]. balance_curve_evaluate returns the selected settings
   for non-ranked use. A game adapter must authorize and apply settings at
   the appropriate setup boundary. The editor never patches a live match.

The following catalog request yields four choices.

```json
{"tuning":{"hpPercent":[80,120],"thinkTicks":[12,6]}}
```

Import [the Studio example](../examples/libraries/app/difficulty-search.json)
in the panel or send it as spec to balance_curve_preview. Its counts are
illustrative. The native operation owns the tuning grid. The standalone
curve.py fitter accepts measured tables without the Workspace tuning object.

Select a heatmap cell to inspect the nearest target bound, measured losses,
sample size and chosen parameters. Green is on target, amber is within five
percentage points outside the target, red is harder and blue is easier.
Purple takes precedence if changing hero level shifts the measured rate by
at least 20 percentage points in either direction. Gray indicates identical
candidate rates and prevents an arbitrary assignment. Fewer than 20 games
triggers a small sample label. This threshold is an editorial warning.
Validate conclusions on unseen seeds and representative project maps.

#### Player strength at checkpoints

For Power and Smart modes, the project can pass either observation.powerPercent
or observation.build. The latter contains pairs of actual and reference
values from project-owned equipment and upgrade scores, skill and talent
scores, party composition, resource valuation and recent performance.
The game defines units and scores for each category. Use the same units
within each pair, with nonnegative actuals and positive references up to
one billion. Native hosts can call aiverse::lib::difficultyPowerPercent
with the same five pairs in the order shown. Use the returned value in
DifficultyObservation.powerPercent.

```json
{"level":1,"observation":{"build":{"equipment":[150,100],"skills":[100,100],"team":[100,100],"economy":[100,100],"form":[100,100]}}}
```

The five weights are 30%, 20%, 25%, 15% and 10% respectively. Each relative
metric is capped at ten times its reference. This example yields 115%.
The policy's compensation fraction, caps and per-checkpoint step still
apply. Studio inputs here are hypothetical observations, not player saves.
Use the game's actual scores in production. Ranked matches suppress
gameplay recommendations.

### Campaign study and controlled difficulty changes (5.1)

In Studio open Balance → Difficulty → Campaign forecast. Choose target midpoints for a draft, measured presets for a fitted plan or first attempts from one arm of a saved experiment. Use **Keep settings in draft** and save the curve to persist the assumptions in `difficultyCurve.spec.forecast`. Results and imported counts stay out of the manifest.

Call `balance_curve_study` with a draft `spec` or omit it to use the current project. Optional `source` is `target` (default), `measured`, `A` or `B`. Optional `forecast` replaces saved assumptions, with defaults for omitted fields.

```json
{"source":"target","forecast":{"players":1000,"attemptSeconds":90,"maxAttempts":3,"retryPercent":80,"initial":10,"cost":1,"reward":1}}
```

Every level starts with the surviving balance distribution. Each attempt costs the same amount, each success pays one reward and advances the player. A failure retries with the specified conditional probability until the attempt limit, including the first try. An attempted entry or retry with insufficient funds stops that path. The shortfall counts only the missing amount for this immediate attempt. Exits include exhausting the attempt limit. Each level reports expected counts, including fractional players, and total seconds across players. The headline duration averages over all starters. The model assumes independent attempts at the same loss rate within a level, no refills and no learning. Changing the assumptions can change the forecast substantially. This is a scenario estimate.

#### Test a candidate and restore the baseline

1. Save measured plan A. Edit a measured draft B of equal length. Open **Plan experiment** and confirm the start with a fresh ID and B allocation (1–99%). In Workspace use `balance_curve_experiment` with `action=start`, `id`, `percentB`, `spec` and the `expectedVersion` returned by `balance_curve_get`. Keep the ID and allocation stable for the whole reporting window.
2. Deploy the reviewed configuration through the game's normal server configuration process. The editor makes no live deployment. On the trusted server include `engine/meta/DifficultyExperiment.h`. Call `aiverse::meta::difficultyArm(curve, playerKey, ranked)` with the saved difficultyCurve block. Empty means skip both assignment and counting. A uses the baseline, B uses `curve["experiment"]["variant"]`. For an editor probe pass only the arm to `balance_curve_evaluate` with a level and observation while the experiment is active. Ranked play ignores B and returns no gameplay preset.
3. Maintain one `aiverse::meta::DifficultyAttempts` per experiment, arm, level and time window. Deduplicate terminal events at the source. Call `record(attemptNumber, lost)` once per outcome (one-based). Export nonempty `row(level, arm)` values. Include only completed first attempts with a defined outcome. Exclude retries, unresolved outcomes and personal identifiers. See `examples/libraries/app/difficulty-study.json` for illustrative counts on four levels.
4. Paste the aggregate JSON in **First attempts** or send those two fields and `expectedVersion` to `balance_curve_study` without a draft. Use an empty experimentId for baseline A alone. One row per arm and level. The target stays fixed at A. Each Wilson 95% interval lying wholly above or below the target prompts review for easing or hardening respectively, with at least 30 first attempts. Partial counts are fine with target or measured forecasts. Forecasting from an arm requires 30 or more at every level. These are per-group diagnostics. They do not establish an A/B winner or correct for repeated comparisons or survivor selection.
5. Review the results. Use `action=rollback` to drop B, or `promote` to apply B and retain A. After promotion `rollback` restores the complete A document and `finish` releases that backup. Each operation requires the latest expectedVersion and uses project history. Ordinary saves are locked until the experiment or backup is resolved. Redeploy after a decision.

GPU-TWIN: exempt — bounded offline editor analysis, document I/O and per-event host control. The shared fitter owns preset selection and Meta owns cohort routing. Forecasting rejects more than two million balance transitions per report. No simulation tick reads the estimates.

#### Refresh a report from the game server (5.1)

Use one `aiverse::meta::DifficultyWindow` per deployed plan and reporting window on the trusted game server. This wraps the first-attempt counters above. Recreate it when the deployment or reporting window changes. Pass the original parsed game manifest, including its nonempty id. The host supplies deduplicated terminal outcomes in order on one owner thread.

```cpp
// Once at deployment
aiverse::meta::DifficultyWindow window(manifest);

// Once per deduplicated terminal event
window.record(playerKey, ranked, level, attemptNumber, lost);

// At the reporting boundary, on the same thread
auto report = window.snapshot(unixSeconds);
if (!report.isNull()) {
    // When linked with engine/pack/PackWriter.h, use one writer per destination.
    if (!aiverse::pack::writeFileAtomic(reportFile, report.dump(-1)))
        return false;
}
```

The report contains schema 1, gameId, plan, experimentId, capturedAt (UTC seconds) and aggregate rows. The plan field uses the engine's FNV-1a 64-bit checksum of the compact saved difficultyCurve document, including its key order. Preserve the deployed document. This checksum detects a configuration mismatch. Restrict write access to the trusted publisher.

Expose the complete file to the Studio host using the project's trusted local storage or existing sync process. Set `AIVERSE_DIFFICULTY_REPORT` in the environment of Studio or the MCP host to the absolute filename at launch. Use a regular file up to 512 KiB. Symbolic links are rejected. Studio makes no network requests for the file. The report stays outside game.json.

In **Campaign forecast**, enable **Use server report** and click **Refresh report**. Workspace callers pass `server=true` and the saved expectedVersion to `balance_curve_study`. Omit spec, rows and experimentId. Each refresh reads a complete snapshot once. Counts replace the previous view. Imported reports must match the game ID, exact plan and experiment and be no more than 24 hours old, with at most 60 seconds of forward clock skew. If the check fails, verify the host clock and publish a fresh report from the deployed plan. Do not mix multiple deployments in one window.

To exercise this without live data, build the aiverse_difficulty_report_fixture target from tests/meta. Pass it a saved four-level game.json. It writes one synthetic report to standard output. Set AIVERSE_TEST_DIFFICULTY_REPORT to this executable when running tests/difficulty_curve_mcp.py to exercise the full native producer and Workspace consumer.
