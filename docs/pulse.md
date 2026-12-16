# PULSE 5.0.0 · Investigate a slow frame

[Русская версия](ru/pulse.md)

Start with a recording of the turn, fight or first view that feels slow. Find where the game lost time,
choose a frame and check what changed against faster views of the same place. Repeat the workload before
attributing the delay to code or an asset. PULSE observes the presentation host and leaves simulation
authority and scheduling unchanged. Captures can reveal the map layout and gameplay. Keep them local.

## Capture and diagnose

Run these examples from the engine checkout with Python 3. Use trusted absolute paths for the standalone
GameClient (`CLIENT`), game directory (`PROJECT`, containing `game.json`) and writable build directory
(`BUILD_ROOT`). Use fresh output names. The examples below use shell variables with a leading `$`.
`--map 0` selects the first map. Substitute your own map and camera bounds.

```sh
TRACE="$BUILD_ROOT/walk-1.jsonl"
AIVERSE_SEED=1 AIVERSE_PULSE_CAPTURE="$TRACE" AIVERSE_PULSE_GPU=1 \
  AIVERSE_PULSE_THRESHOLD_MS=33.33 AIVERSE_PULSE_RECOVERY="$BUILD_ROOT/walk-1-recovery" \
  "$CLIENT" --project "$PROJECT" --map 0 --spectate --size 960x540

python3 -I -B tools/pulse/diagnose.py --capture "$TRACE" --project "$PROJECT" --engine . --fps 60
python3 -I -B tools/pulse/analyze.py "$TRACE" --limit 5
```

Exit normally before reading the main capture. [diagnose.py](../tools/pulse/diagnose.py) picks the
longest measured interval, breaking ties by earliest frame. It returns `frame`, `tick`, `location`,
`events`, `timings`, `waits`, resources and `captureSha256`. Start with `inBudgetPeers`.
A rise in `stageIncreases` or `sourceIncreases` is measured against the median for that label in faster
frames within budget, in the same camera bucket with matching document IDs. An absent label supplies
no reference. Without peers, use the absolute durations and capture another pass. A single association
cannot identify the cause.

[analyze.py](../tools/pulse/analyze.py) also reads renderbench FrameStalls and accepts `-` for standard
input. Select `FRAME_ID` from a group's `worstFrame` to investigate a particular area or event.
Use the same cell size and budget across analyzer views. The default cell size is 16 world units.
Diagnosis uses this default and accepts files of up to 16 MiB and 32,768 lines.
`--fps` for diagnosis accepts 1–1000 and defaults to 60.

```sh
python3 -I -B tools/pulse/analyze.py "$TRACE" --view hotspots --cell-size 8
python3 -I -B tools/pulse/analyze.py "$TRACE" --view situations
python3 -I -B tools/pulse/analyze.py "$TRACE" --frame "$FRAME_ID" --cell-size 8 --limit 20
python3 -I -B tools/pulse/diagnose.py --capture "$TRACE" --project "$PROJECT" --frame "$FRAME_ID" --engine . --cell-size 8
```

### Capture window and recovery

- Recording is off without `AIVERSE_PULSE_CAPTURE`. Use a new file under an existing directory.
  Hosted previews do not start a recording. The last callback has no following start and is omitted.
- With `AIVERSE_PULSE_THRESHOLD_MS=0` (default), the ring keeps up to 1,801 intervals.
  A positive threshold triggers on the first completed gameplay interval **strictly above** it.
  The window holds up to 1,800 prior intervals, that frame and 300 subsequent intervals.
  Normal shutdown exports even a partial window. Startup and menu samples are excluded from analysis.
  The recording threshold is independent of the analysis budget.
- Optional `AIVERSE_PULSE_RECOVERY` names a **new native directory** under an existing parent.
  A background writer publishes `recent.jsonl` with at most 120 completed frames. The client offers
  snapshots after the first interval, every 30 and when recording stops. Initialization waits for
  the worker to release its startup lock before the first offer. Frame submission never waits for
  disk I/O. A busy writer skips later offers. Normal shutdown drains a queued snapshot.
  After an abnormal exit run the same analyzer on the latest complete `recent.jsonl`, ignoring
  `writing.tmp`. A checkpoint may lag, contain only startup or be absent. It may lack the trigger
  or first camera view. Recovery is unavailable on WebAssembly and does not restore game state.
- `first_view` marks the first gameplay view. Other tags include `paused`, `playback`, `stream_pending`
  and `multi_tick`. Local game events come from the last advanced tick, scanning up to 64 events with
  eight distinct tags total per frame. Earlier catch-up ticks and network payloads are omitted.
  An empty list cannot rule out activity.

### Finish a browser capture while the game runs

In a trusted HTML5 test build set `AIVERSE_PULSE_CAPTURE` to a new file in MEMFS
and `AIVERSE_PULSE_WEB_FRAMES` to 1–1,800 before main. Use threshold zero and no replay route.
After that many completed gameplay intervals, the client finishes the recording once and
keeps playing. Menu and startup intervals do not advance the count but occupy ring slots.
A route owns its own stop condition. A positive threshold cannot be combined with a frame limit.

See [the test pre-js](../tests/pulse/web-pre.js) and [the Chromium reader](../tests/pulse/web.mjs).
The fixture uses 16 gameplay frames. Wait for `[pulse] web capture ready`, then read the file
from the same tab before navigating away. MEMFS is volatile. Closing the page loses its contents.
The reader is test-only. No trace goes to a server and no capture option is read from the URL.

## Find the place and situation

`lostMs` sums positive excess above the frame budget (default 1000/60 ms). Percentiles use nearest rank.
Hotspots rank by loss, then peak. Grouping uses region (such as `map.0`), floor of camera X, Y and Z
divided by cell size, and 45° yaw sectors. `worstEye` gives the camera position at the peak.
The camera is sampled after shake and before jitter. Expensive assets can be far from this point.
Situations group each individual tag and exact combinations. The same frame can occur in multiple groups.

The timeline has up to 120 consecutive buckets. Inspect `worstFrame` in a bucket. GPU and memory peaks
may come from other frames. To compare independent recordings use an original `TRACE` and a new
`SECOND_TRACE` from the same device, quality, map, workload and cache state.

```sh
python3 -I -B tools/pulse/analyze.py "$SECOND_TRACE" --baseline "$TRACE" --budget-ms 16.667
```

Deltas are candidate minus baseline. `sameObservedMix` compares counts of location and event groups.
`sameObservedRoute` checks ordered camera observations, region and available document IDs.
Missing camera data or asymmetric identity coverage can yield unknown. Neither comparison proves
equivalent gameplay. GPU p95 deltas require full coverage.

## Interpret host, platform and GPU measurements

| Observation | Interpretation |
| --- | --- |
| `ms`, `body`, `outsideBodyMs` | Start-to-start wall time, callback body and their difference when valid. Body time can include waits. |
| `platform.threadCpu`, `threadOffCpuMs` | Owner-thread CPU execution and the remaining wall time across the whole interval when supported. Off-CPU time includes sleep and preemption. It can overlap both body and gap. |
| `ctx.pacing` | `endFrameMs` runs from body completion to the first after-frame callback. `nextFrameMs` continues to the next body start. |
| `platform.begin`, `platform.end`, `platform.content`, `platform.plugins` | Available host phases. The next frame's begin belongs to the preceding interval. |
| `platform.frameSlot`, `platform.drawable`, `platform.present` | Instrumented backend waits or calls where available. Confirm the wait reason in a platform trace. |
| `sim`, `scene`, `ui`, `view`, `fx`, `render`, `hud`, `other` | Elapsed host stages. `sim` includes earlier setup and input. `render.scene`, `render.fx` and `render.post` are nested host calls. |

**Never add overlapping times.** GPU execution can overlap host work. `AIVERSE_PULSE_GPU=1` requests
asynchronous whole-frame samples on Metal and Vulkan. GameClient keeps at most eight requests outstanding
and does not force a wait. For a dedicated GL33 or GLES3 run, `AIVERSE_PULSE_GPU=isolated` opts into an
exclusive elapsed query. A zero elapsed result stays unmeasured. Other timer users can prevent sampling. The isolated trace uses
`ctx.serialDomain=callback`. On Linux and Windows, add `--isolated-gl` to both survey and reproduction
to request this mode and `--gfx gl`. Without it, the tool uses `1` and preserves backend selection.
On Linux this also enables `AIVERSE_GLES_GPU_TIMING=1`. Set it before a manual native GLES run.
The driver must support `GL_EXT_disjoint_timer_query`.
A missing `gpuMode` in older surveys means `1`. The mode records a request. Check actual `gpuSamples`.

Only a unique nonzero serial on each side joins a GPU result to a frame. Check `gpuMissing`,
`gpuAmbiguous` and `gpuOrphans` before drawing conclusions. A missing duration stays unknown.
Renderbench can supply pass labels where a whole-frame sample cannot.

### Locate a source candidate

Frame `diagnostics` retains separate probe results even when large host stages fill the shortlist.
On the owner thread, repeated calls accumulate inclusive time within each frame.

| Label | Coverage per frame |
| --- | --- |
| `ecs.NAME`, `ecs.id.HEX` | Four largest totals among 96 distinct system names, including optional access audit. The following world flush is separate. |
| `lua.VM.HEX.LN` | Three largest among 64 file-backed functions in `sim`, `view` or `ui`. N is the declaration line. Nested Lua work can be charged to the outer observed callback. Inline chunks, C functions and top-level loads are excluded. |
| `resource.type.N` | Two largest among 32 rule types. N is a zero-based type index in this build. |

The shared limit is 2,048 observations per frame. `source_limit` marks saturation if an event slot is free.
HEX is a 16-digit lowercase FNV-1a hash of a system name or Lua chunk name after `@`. Hashes can collide.

Diagnosis checks the exact `game.json` and manifest-selected map bytes under `maps/` against
`ctx.projectIdentity` and `ctx.mapIdentity` (FNV-1a 64). A single matching region and both fingerprints
are required for `sourceHints`. Check `identity.status` and `identity.hintsLimited`. Mixed, missing or mismatched
documents leave measurements available. The optional `--engine` selects the matching engine source.
Verify the actual build, rule overlays and revision separately.

For a manual lookup, replace the example labels with observed ones. [resolve.py](../tools/pulse/resolve.py)
searches explicitly selected roots without executing code. It accepts up to 32 labels and returns at most
eight candidates each. Check `limited`. Literal registrations may be inactive. Dynamic names may be absent.
Type hints require a direct `rules.json` types object. Includes, inheritance and alternate rules can prevent resolution.

```sh
python3 -I -B tools/pulse/resolve.py ecs.movement lua.sim.ce99e529bcd707f3.L26 resource.type.0 \
  --project "$PROJECT" --engine .
```

### Streaming and long sessions

Read `stream.background`, `stream.world` and `stream.wait` alongside `ctx.streaming` and up to four
`ctx.resources` records for prepare, load and wait work. `type.N` uses the same rule index.
`peakMs` can identify a measured host operation. The frame's associated loss can include other work.

Use threshold zero for a long session. `pulse.sample` measures sampling work. Memory is sampled at most
once per 500 ms of gameplay. Keep Apple footprint, Linux/Android RSS, Windows working set and WebAssembly
heap distinct from available system memory and tracked renderer textures and buffers. Check unknown counts.
`memory` and `endurance` summarize the retained window. On the last measured frame, optional `memoryHistory`
spans successful gameplay samples including evicted frames. `frameHistory` compares the first and last 120
intervals after at least 240 measured frames. Check workload drift before investigating a possible leak.

## Scan a map and reproduce a frame

[survey.py](../tools/pulse/survey.py) launches a standalone client per strip. Bounds are minimum X,
minimum Z, maximum X and maximum Z. The camera target travels along each strip, alternating direction.
Choose 1–32 rows and `--duration` of 60–1500 frames. Adjust `--distance`, `--pitch`, `--yaw`,
`--map`, `--size`, `--seed` and `--fps` for your game. Use a short anonymous `--device` profile
for the same device and graphics backend. The example uses skirmish on macOS with Metal.

```sh
python3 -I -B tools/pulse/survey.py --client "$CLIENT" --project "$PROJECT" \
  --device mac-metal --bounds 9 9 44 40 --rows 4 --out "$BUILD_ROOT/current"
```

`survey.json` contains measured intervals in microseconds (`intervalsUs`) starting at `firstFrame`.
Each sibling `lane-00.jsonl`, `lane-01.jsonl` and so on retains the stationary tail excluded from the survey.
Row numbers start at zero. Use the actual camera positions in each capture to locate the slow view.

[reproduce.py](../tools/pulse/reproduce.py) can discover the largest peak itself, or repeat a chosen
row and frame from a prior survey. Use that row's original frame ID. Keep the corresponding lane file
beside the report. `--survey` uses the stored map, seed, size and FPS. Supply the original trusted
client and profile explicitly. The optional `CANDIDATE` selects a second trusted executable.

```sh
python3 -I -B tools/pulse/reproduce.py --client "$CLIENT" --project "$PROJECT" \
  --device mac-metal --bounds 9 9 44 40 --rows 4 --out "$BUILD_ROOT/check"
python3 -I -B tools/pulse/reproduce.py --client "$CLIENT" --candidate "$CANDIDATE" \
  --project "$PROJECT" --device mac-metal --survey "$BUILD_ROOT/current/survey.json" \
  --row 2 --frame "$FRAME_ID" --out "$BUILD_ROOT/fix"
```

Four launches follow **A, B, B, A**. Omit `--candidate` to test repeatability on one build.
The client replays the measured camera sequence. The tool checks the original frame references,
observed poses, ticks, events, effective shadows and post effects, available document identities,
input hashes and requested timing mode. Failure or mismatch gives exit 2. Read `reproduction.json`
only after successful completion. Compare the selected frame across runs and also check route p95.

| `summary.status` | Meaning |
| --- | --- |
| `withinBudget` | The selected original interval was within budget. |
| `reproduced` | All four same-build repeats exceeded budget at the target. |
| `notReproduced` | No baseline repeat exceeded budget. |
| `improved`, `regressed` | Both A repeats exceeded budget. Both B−A pairs agree beyond 1 ms, 10% of the slower A and the maximum within-build repeat difference. |
| `unchanged`, `unstable` | Small differences within tolerance, or inconsistent repeats. Inspect both pairs and `maxControlDeltaMs`. |

A faster interval can still miss the budget. The verdict describes observations. Check images and gameplay
separately before accepting a fix.

### Match playback

`camera` mode restores only the view. For recorded game commands use `--replay` with a trusted local
`.rpl` or `.avreplay` in **both** discovery and reproduction. For example, record the project's
first map with `HEADLESS` set to the matching `aiverse_headless` executable.

```sh
"$HEADLESS" --project "$PROJECT" --seed 7 --record "$BUILD_ROOT/game.rpl"
python3 -I -B tools/pulse/reproduce.py --client "$CLIENT" --project "$PROJECT" \
  --replay "$BUILD_ROOT/game.rpl" --seed 7 --map 0 --device mac-metal \
  --bounds 9 9 44 40 --rows 1 --out "$BUILD_ROOT/match"
```

Use a regular file with a stem of 1–64 ASCII letters, digits, underscores or hyphens. The tools pass
its absolute path to `--pulse-replay` and pin the bytes with `AIVERSE_PULSE_REPLAY_SHA256`.
The recording supplies match setup and seed. The installed map, content and numeric mode must agree.
Float recordings require a compatible build ID. Use a sufficiently long recording. `matchAndCamera`
requires `playback` on every measured frame and rejects a reported `playback_mismatch`.
A short run may finish before the replay's final checksum is tested.

### One camera replay or one quality change

[experiment.py](../tools/pulse/experiment.py) tests one setting at a time. Compare `shadows` or `postfx` at two
different levels among `off`, `low`, `medium` and `high` (observed values 0–3). For `lod` and `textures` see the detail section below.
A scripted route specifies X, Z, distance, pitch and yaw in degrees at both ends, then a frame count.

```sh
python3 -I -B tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" \
  --out "$BUILD_ROOT/trial" --setting shadows --a high --b off \
  --route '9,9,24,45,0>44,40,15,28,270@310'
python3 -I -B tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" \
  --out "$BUILD_ROOT/quality" --setting postfx --a high --b off \
  --capture "$BUILD_ROOT/trial/1-A.jsonl"
```

Match the seed (default 1), map and size (default 960×540). With `--capture` keep `--frames` above
the final source frame number, up to 1,800. The default `--warmup 30` excludes the first 30 gameplay
samples and requires at least 30 more. Use `--warmup 0` for first-view work. A starting pose drawn
during map loading is validated and excluded. In `report.json` compare B−A p95 changes for runs 2 vs 1
and 3 vs 4 against variation for 4 vs 1 and 3 vs 2. Discard incomplete sets.

To replay once at the original render size without overriding quality, use a complete orbit recording.

```sh
unset AIVERSE_CAM_FLY
AIVERSE_SEED=1 AIVERSE_PULSE_ROUTE="$BUILD_ROOT/trial/1-A.jsonl" \
  AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/replay.jsonl" \
  "$CLIENT" --project "$PROJECT" --map 0 --spectate --size 960x540
```

Use one map, standard `ctx.pose` v1, a single initial `first_view` and up to 1,801 measured frames.
Limits are 16 KiB per row, 16 MiB and 32,768 lines per file. `ctx.routeFrame` refers to the source ID.
The client closes the final interval on the following callback and exits. Missing output indicates failure.

## Device regression and baseline approval

Run the candidate survey twice independently into `current` and `repeat`. Keep the same configuration.
For a direct comparison, `BASE` points to a reference directory.

```sh
python3 -I -B tools/pulse/regression.py "$BASE/survey.json" "$BUILD_ROOT/current/survey.json" \
  --repeat "$BUILD_ROOT/repeat/survey.json" --fail-spikes repeated
```

The [gate](../tools/pulse/regression.py) checks profile, project, route, timing mode and observed
workload. An increase must exceed both `--percent` (default 10) and the absolute threshold,
`--ms` (1 for frame, body and fully observed GPU p95) or `--mib` (32 for process memory peaks).
Check `unavailable` for missing metrics. The profile cannot certify physical hardware.

`spikes` identifies increases above the candidate p95 and frame budget at matching frame IDs.
Each affected row reports a count and one representative, prioritizing a confirmed repeat.
`isolated` means one, `multiple` means several, `repeated` means another independent candidate
capture also exceeded the thresholds at that frame. Older surveys support conservative peak comparison
with `matchedFrame=false`. `--fail-spikes repeated` is the default. `all` also fails on single-run
spikes and `none` keeps them informational. Exit 0 means pass, 1 regression and 2 incomparable.

### Approve a reference explicitly

Generate two independent surveys of one trusted build in `FIRST` and `SECOND`. Keep each survey's
original lane files. [baseline.py](../tools/pulse/baseline.py) validates both sets and checks
stability in both directions, including isolated spikes.

```sh
python3 -I -B tools/pulse/baseline.py "$FIRST/survey.json" "$SECOND/survey.json"
```

`review` prints two ordered SHA-256 digests without installing anything. Investigate `unstable`
(exit 1) or `incomparable` (exit 2). **Only after the operator approves both specific runs**,
supply those digests in order and a new directory. Existing references are never replaced.

```sh
python3 -I -B tools/pulse/baseline.py "$FIRST/survey.json" "$SECOND/survey.json" \
  --out "$BASE" --approve "$FIRST_SHA" "$SECOND_SHA"
python3 -I -B tools/pulse/baseline.py --verify "$BASE"
python3 -I -B tools/pulse/baseline.py --verify "$BASE" \
  --candidate "$BUILD_ROOT/current/survey.json" --repeat "$BUILD_ROOT/repeat/survey.json"
```

The first survey is the reference. The second is saved as `repeat.json`, with `approval.json`
written last. Verification checks the approved bytes. Keep the runner and receipt trusted.
The optional [performance workflow](../.github/workflows/perf-regress.yml) expects the exact
four-row skirmish example in `pulse-ci/baseline` under the runner's external build root.
On a trusted runner, both `AIVERSE_MAC_RUNNER` and `AIVERSE_PULSE_REGRESSION` must be `1`.
The PULSE job reads the reference on main or explicit dispatch of `codex/pulse-5-investigations`.
It runs two fresh surveys. The pose job's update option cannot approve PULSE data.
[Portable tests](../.github/workflows/pulse-portable.yml) cover Linux, Windows, the Android emulator and WebAssembly
subsets. Performance and timer availability still require device measurements.

### Check that GPU times belong to the right frames

For a focused check on macOS or Linux, enable `AIVERSE_BUILD_TESTS` and
`AIVERSE_PULSE_GPU_TESTS` in a dedicated CMake build. Build `aiverse_pulse_gl_device`
and, on Linux with Vulkan enabled, `aiverse_pulse_vulkan_device`. Run
`ctest --test-dir "$BUILD_ROOT" -V -R '^pulse_(gl|vulkan)_device$' --no-tests=error`.
Each check reads a rendered pixel and verifies the identifiers of timed frames.
GL queries may leave gaps. The Linux workflow requires software rendering, so its
timings cannot serve as a hardware performance reference.

On Apple Silicon with Xcode and a stopped iPhone simulator, run
`AIVERSE_PULSE_IOS_METAL=1 python3 -I -B tests/pulse/ios_metal.py`. It compares
Metal results with an independent subscriber, repeats with PULSE GPU timing off
and shuts down the simulator it started. This command never installs an app on a
physical device. The workload is an offscreen clear and copy, separate from gameplay.

### Measure callback overhead

On macOS, [overhead.py](../tools/pulse/overhead.py) runs 1–12 blocks of off/on/on/off on one
scripted route of at least 240 frames. Each run drops the first 120-frame window and takes the median
of later callback means. The route can include a stationary tail. Only B runs provide verified recordings.

```sh
python3 -I -B tools/pulse/overhead.py --client "$CLIENT" --project "$PROJECT" \
  --bounds 9 9 44 40 --duration 300 --series 3 --out "$BUILD_ROOT/overhead"
```

Inspect `overhead.json` for `medianPairedDeltaMs`, `pairedMadMs`, range and `medianAbsRepeatDeltaMs`.
Fewer than three blocks give `insufficient_repeats`. `consistent_direction` requires every paired
difference to have the same nonzero sign and the absolute median to exceed both spread measures
and 0.001 ms. Otherwise expect `noisy`. A failed series can leave `incomplete.json`.
This measures callback duration only, excluding later GPU completion and shutdown export.

## Native Studio and MCP

Set only the variables for the data you have before launching native Studio or `aiversemcp` (`MCP`).
Use absolute paths to completed files. A linked host needs the same environment. For offline MCP use
`--no-editor` with Python 3 and matching engine tools. `AIVERSE_PYTHON` can select the interpreter.

```sh
export AIVERSE_PULSE_CAPTURE="$TRACE"
export AIVERSE_PULSE_BASELINE="$BASELINE_TRACE"
export AIVERSE_PULSE_SURVEY="$BUILD_ROOT/current/survey.json"
export AIVERSE_PULSE_EXPERIMENT="$BUILD_ROOT/trial/report.json"
export AIVERSE_PULSE_REPRODUCTION="$BUILD_ROOT/fix/reproduction.json"
"$MCP" --no-editor
```

Open the project in Studio and choose **Window → Runtime & Diagnostics → PULSE**.
Under Capture, adjust target FPS and cell size. A saved, supported map with matching project,
map slot, file identities and document revision shows the project plan with X right and Z down.
The preview samples up to 96×96 terrain cells, 512 objects and 512 roads. Choose a colored cell,
height and heading, then inspect its worst frame. Dirty, unsupported or unmatched documents
keep the capture grid. Empty cells indicate no displayed samples. Use Situations, Timeline and
Resources to select other peaks. Frame filters separate ECS, Lua, resource and platform scopes.

Map survey, Experiment and Reproduction read completed reports. Frame links require a matching
full capture digest. Reload after changing a recording. The local project plan stays in Studio.

| Read-only MCP operation | Result |
| --- | --- |
| `pulse_summary` | Coverage, percentiles, worst frame, timeline, memory and top groups |
| `pulse_hotspots` | Spatial groups by lost time |
| `pulse_situations` | Events and combinations |
| `pulse_frame` | Detail and contrast for required integer `frame` |
| `pulse_compare` | Baseline deltas and observed mix |
| `pulse_experiment_report` | Quality ABBA pairs and repeat variation |
| `pulse_survey_report` | Selected survey rows |
| `pulse_reproduction_report` | Four runs and a verdict recomputed from their measurements |

The first five accept optional integers `fps` (1–1000, default 60), `cellSize` (1–100000, default 16)
and `limit` (1–20, default 5). Report operations take no arguments. Verify `captureSha256` or
`reportSha256` across queries. Each file is limited to 16 MiB and 32,768 lines, each response to
256 KiB. No operation accepts paths or launches a game.

## C++20 and JSONL

Link the header-only `AIVERSE::Pulse` target. One owner thread controls the
[recorder](../engine/pulse/Recorder.h). Storage is fixed after start with up to 8,192 slots.

```cpp
#include "engine/pulse/Recorder.h"

bool recordExample(std::ostream& out) {
    aiverse::pulse::Recorder recorder;
    if (!recorder.start({.preFrames=30, .postFrames=0, .thresholdMs=25})) return false;
    aiverse::pulse::Frame f;
    f.frame=1; f.ms=36; f.hasCamera=true; f.eye={10,2,6}; f.yaw=0;
    f.region="river";
    if (!f.addEvent("rain") || !f.addScope("sim", 28)) return false;
    return recorder.record(f) && recorder.ready() && recorder.writeJsonl(out);
}
```

Use increasing frame IDs, monotonic start seconds and increasing serials when known. `mark()`
triggers the next accepted frame. `stop()` freezes a partial window. Send completed durations
to `recordGpu(serial, ms)` and detach the old subscriber before rearming. A frame accepts 32
distinct scope IDs and eight event IDs of 1–63 ASCII letters, digits, dots, underscores or hyphens.
Repeated scope IDs accumulate. Check insertion results and export off the hot path.

Use one recording per JSONL file. Each frame has `f` and `ms`, optional `serial`, `t` in seconds,
`body`, `startup`, `s` (host durations), `ctx` (camera, tick, events and diagnostics) and `trigger`.
GPU rows use `gpu` (serial), `ms` and optional `p` (pass durations). GPU-TWIN: exempt — bounded
diagnostic control, clock sampling, trace I/O and offline analysis.

## Automatic quality selection for a local device

Run on an idle device with a trusted standalone client, game, and fresh directory.
Select one setting per search. For example, try shadows from high through low.

```sh
python3 -I -B tools/pulse/autotune.py --client "$CLIENT" --project "$PROJECT" \
  --out "$BUILD_ROOT/shadow-search" --setting shadows --a high --b low \
  --route '9,9,24,45,0>44,40,15,28,270@90' --frames 480 --warmup 30 \
  --fps 60 --memory-mib 1536
```

The same command accepts `--setting postfx` and a recorded `--capture` in place
of the flight. A is the highest allowed level. B sets the lowest allowed level.
The tool tries each lower level in descending order against A. Each four-run ABBA
comparison uses experiment.py, verifies actual quality and matches camera poses,
ticks and observed events. Keep project contents and the device fixed.

Both repeats must meet the p95 frame interval target and the optional sampled
process memory limit. With memory enabled each run must have at least three
post-warm-up observations of the same process counter. Increase the frame count
when sampling is sparse. This does not bound instantaneous peaks. A reduction
requires improvement in both orders beyond repeat variation and the PULSE
reproduction noise thresholds for each exceeded budget. For memory the absolute
threshold is one percentage point of the budget. A single failure or a conflicting
repeat gives no evidence for a downgrade.

Inspect `tuning.json`, the per-level reports and the retained traces. Exit 0
returns a proposed environment override, 1 means no supported recommendation
and 2 means invalid or incomplete measurements. Apply the suggested override
only after reviewing visuals on representative routes. The tool leaves settings,
references and assets untouched. No conclusions about other devices, startup,
visual fidelity or whole-session memory follow from this measurement.

GPU-TWIN: exempt — bounded offline selection over at most three local ABBA trials.

### Model LOD and texture detail

Run separately for each setting. Use the same game, build, size and route.

```sh
python3 -I -B tools/pulse/autotune.py --client "$CLIENT" --project "$PROJECT" \
  --out "$BUILD_ROOT/model-detail" --setting lod --a high --b low \
  --route '9,9,24,45,0>44,40,15,28,270@90' --frames 480 --warmup 30 \
  --fps 60 --memory-mib 1536 --max-changed-ratio 0.02
```

For texture detail change the output directory and use `--setting textures`.
The two searches support high, medium and low. The recommendation contains
the exact environment setting for a separate verification run.

| Setting | Override | Recorded value | Effect |
| --- | --- | --- | --- |
| lod | AIVERSE_MODEL_LOD | ctx.lod = 1, 0.75 or 0.5 | Absolute model screen-error scale including shadow LOD and multiplier on authored model switch distances. Smaller values can select coarser authored geometry. |
| textures | AIVERSE_MATERIALS | ctx.textures = 3, 2 or 1 | Existing renderer material tier, including normal and terrain texture sampling and shader quality. |

Without an override the project retains its own LOD scale. The texture trial
also affects material features such as reflections and LOD fades. It neither
resizes source images nor changes their import settings. A scene without
alternative geometry or relevant maps may show identical frames. The memory
limit is sampled process memory, distinct from GPU texture residency.

The client records both observed values at render submission. For detail
trials all four quality observations must be present. The three settings
held fixed must match in every sample. The final callback is captured as
PPM in each run, verified against the other runs and excluded from timing.
For replay use a complete capture with a stable startup offset and keep the
callback limit above its last frame. A missing or mismatched pose or image
invalidates the trial. A single endpoint cannot characterize the whole route.
Repeat with endpoints covering relevant transitions and close views.
If streamed startup varies between runs, discard that series. For a separate
experiment add `--eager-loading` to prepare assets up front. The report records
`eagerLoading`. This changes the workload and memory use, so keep those results
separate and confirm any recommendation with production loading.

Each trial saves two paired difference PNGs and four changed pixel fractions
in `report.json`. A pixel counts when any RGB channel changes by more than
16 out of 255. The optional `--max-changed-ratio` limits both A/B comparisons
and the A/A and B/B repeat differences before recommending a downgrade.
Select a trial with `AIVERSE_PULSE_EXPERIMENT` for Studio PULSE and
`pulse_experiment_report`. Only measured ratios cross this read-only bridge.
The diagnostics.pulse_model_tier exemption covers parsing the process setting during model preparation. The GPU twin exemption also covers offline process control, report validation and
image comparison through the existing visual comparison tool.
