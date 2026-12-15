# PULSE · frame investigations for 4.2.0

PULSE records a local window of game frames and ranks observed camera positions, viewing directions and events by
the time spent over budget. Start with the worst frame, inspect its scopes, and test a hypothesis by repeating the
same route. The recorder observes the presentation host. It does not choose simulation work, change the compute
policy or write game state.

## Capture and inspect

Use a standalone GameClient build with its normal game content. Set a new file under an existing writable directory.
The recorder is off unless a destination is specified. The client refuses to overwrite an existing capture.

```sh
export AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/walk-1.jsonl"
AIVERSE_PULSE_THRESHOLD_MS=33.33 AIVERSE_PULSE_GPU=1 "$CLIENT" --map 0 --spectate
python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --limit 5
python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --view hotspots --cell-size 8
python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --view situations
python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --frame "$FRAME_ID"
```

Set FRAME_ID from a group's worstFrame. Repeat the route on the same hardware, with the same configuration, camera,
cache state and gameplay workload, changing only one variable. Save these settings alongside each trace.

```sh
export AIVERSE_PULSE_BASELINE="$AIVERSE_PULSE_CAPTURE"
export AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/walk-2.jsonl"
AIVERSE_PULSE_THRESHOLD_MS=33.33 AIVERSE_PULSE_GPU=1 "$CLIENT" --map 0 --spectate
python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --baseline "$AIVERSE_PULSE_BASELINE"
```

The optional trigger uses a strict threshold on the completed frame interval. It skips startup and freezes up to
1,800 earlier intervals, the triggering frame and 300 subsequent intervals. With the default threshold of zero
the client keeps a rolling window of up to 1,801 intervals. Both modes write once on normal shutdown.
A crash before shutdown loses the capture. The last callback has no next start and is omitted. Startup and menu
frames are excluded from analysis. Hosted previews do not enable this capture.

The camera is the main shaken pose before projection jitter. The region is a map slot, e.g. map.0.
The first observed gameplay view after startup is tagged first_view and stays measurable.
The client can tag playback, pause, pending background loads and multi-tick frames. Local event names come from
the final advanced tick, scanning at most 64 events, with up to eight distinct tags total. Earlier ticks during
catch-up and network event payloads are not sampled. Empty event lists do not prove that no activity occurred.
Recordings can reveal scene layout and activity. Keep them local unless reviewed.

## How to read the report

- Intervals run from one host callback start to the next and can include display waits. Body time includes waits
  inside the callback. Stages are wall times, not worker CPU utilization. The sim stage includes setup and input.
  The render.scene, render.fx and render.post scopes time main renderer submission, effect rendering and post
  resolve calls inside render. They can include host waits and initialization. Never add them to render.
- outsideBodyMs is the measured interval minus body, if both are known and consistent. Compare
  contrast.outsideBody to the peer median. A large gap may include frame pacing, waits or work between
  callbacks. Check the platform timeline before naming a cause. GPU work can overlap this interval.
- GPU capture in GameClient requires AIVERSE_PULSE_GPU=1 on Metal. It subscribes to GpuTimingRouter without a
  forced wait, with eight outstanding requests at most. Command-buffer duration cannot identify a specific pass.
  Renderbench captures with pass labels contribute those details. Only a unique nonzero serial on each side joins.
  Missing or ambiguous results stay unknown. Check coverage before interpreting p95.
- The default budget is 1000/60 ms. Percentiles use nearest rank. lostMs sums positive interval excess over budget.
  Cells use floor(position / cellSize) on all three axes and the starting angle of a 45-degree yaw sector.
  Coverage counts observed groups only. A hotspot locates the camera, which can be far from the expensive asset.
- Situations include individual events and exact combinations. Groups can overlap. Do not sum their losses.
  For an over-budget frame, contrast ranks host scopes and GPU passes by increase over their in-budget median
  in the same observed region, cell and direction. Missing labels never become zero. Check sample counts and
  avoid adding overlapping CPU, GPU or nested scopes. Empty contrast can mean no suitable reference.
- Compare reports candidate minus baseline. GPU delta requires complete coverage. sameObservedMix compares counts
  of observed location/event buckets, with no check of device, build, sequence or hidden state. An association
  is a hypothesis. Confirm with controlled repeated runs and visual or simulation equivalence checks.

## Studio

Start Studio with the absolute path of a completed local recording in AIVERSE_PULSE_CAPTURE.
Open a project, then choose Window → Runtime & Diagnostics → PULSE. The recording is selected by
the operator independently of the open project. Verify that it belongs to your build and map.
Set the target FPS and cell size. Choose a populated cell and a height and heading group, then inspect
its worst frame. The XZ map covers returned groups. Empty cells mean no displayed samples.
Check Situations for events and Compare for a second recording in AIVERSE_PULSE_BASELINE.
Refreshing rereads the file. A capture from the running game becomes available on normal exit.

## Replay a camera path and test one change

Use a trusted executable and local project, absolute paths and fresh output directories. Each command
launches the standalone game four times. First try a short scripted flight on map 0. Then use a
recorded route. The fly-through contains two sets of X, Z, distance, pitch and yaw in degrees,
followed by the flight duration in frames.

```sh
python3 -I -B tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" --out "$BUILD_ROOT/trial" --setting shadows --a high --b off --route '9,9,24,45,0>44,40,15,28,270@310'
python3 -I -B tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" --out "$BUILD_ROOT/repeat" --setting postfx --a high --b off --capture "$BUILD_ROOT/trial/1-A.jsonl"
```

The runner fixes AIVERSE_SEED to 1 by default. When recording manually, set AIVERSE_SEED explicitly
and pass that positive integer as --seed on replay. A different seed can change the event sequence.
A scripted starting pose drawn during map loading is validated and excluded from timing.
Use --map and --size to match the capture. The default viewport is 960x540. Levels for shadows or postfx
are off, low, medium and high. The tool excludes the first 30 gameplay samples by default and requires
30 more. Use --warmup 0 to investigate the first view. On a scripted flight the final readback is excluded.
For a recorded route keep --frames above the final source frame number (maximum 1800).
Expect four JSONL files and report.json in a successful run. Discard partial sets.
A mismatch in camera sequence, observed ticks, events or effective quality rejects the comparison.

Each pair compares B minus A for p95 frame time. Check both pairs (2 vs 1 and 3 vs 4)
against repeat variation (4 vs 1 and 3 vs 2). A negative value means B took less time.
The experiment is descriptive. Check image quality, cache effects and gameplay separately.
The client and game.json hashes cannot detect all content changes.

To replay once with no quality override use the same project and render size.

```sh
unset AIVERSE_CAM_FLY
AIVERSE_SEED=1 AIVERSE_PULSE_ROUTE="$BUILD_ROOT/trial/1-A.jsonl" AIVERSE_PULSE_CAPTURE="$BUILD_ROOT/replay.jsonl" "$CLIENT" --project "$PROJECT" --map 0 --spectate --size 960x540
```

Only standard orbit cameras with complete version 1 ctx.pose can be replayed. Keep the first_view
event and up to 1801 measured frames on one map. Each row is limited to 16 KiB, the file to 16 MiB
and 32768 lines. The client closes the capture after the last interval. A missing output means failure.
Each ctx.routeFrame refers to the source frame number. This restores the local view after shake and
before jitter. Simulation, UI, streaming and render history advance independently.
sameObservedRoute compares ordered camera observations, including the region. It can be unknown for older traces.
Quality fields ctx.shadows and ctx.postfx are levels 0 through 3, independent of actual pass timings.

## Timeline, loads and long sessions

The timeline splits the retained capture into up to 120 consecutive groups. Select a group
to inspect its longest interval. Its peak GPU time and memory use may come from different frames.
On hosts with an after-frame callback, ctx.pacing splits the gap after the measured body into
endFrameMs through that callback and nextFrameMs until the next measured body begins. Neither
segment isolates a driver wait. Inspect the platform trace to explain it.

Read resources alongside the streaming counters. A type.N label identifies a zero-based rule type
in this project's loaded rule table. Match it to that build. Associated lostMs can include unrelated work.
A reported peakMs is the measured host operation where available. Loading and rendering can overlap.
Missing or capped labels cannot rule out other work.

For a long session leave the trigger at zero and exit normally. The rolling detail window stays bounded.
The last measured frame can carry memoryHistory over all sampled gameplay, and frameHistory compares the
first and last 120 intervals after at least 240 frames. The summary's memory and endurance fields cover
only retained frames. Check the sample counts and workload mix. A rise alone cannot establish a leak.
Apple footprint, Linux RSS, Windows working set and WebAssembly heap measure different things.
Keep process, available system and renderer metrics separate. GPU timing in the game still requires Metal.

## Scan a map and compare builds

Use a fresh output directory for each survey. Bounds are minimum X, minimum Z, maximum X and maximum Z.
The local tool launches one standalone client per strip (1–32) with alternating traversal direction.
The strip centre describes the camera target. Actual camera cells are in the individual recordings.
Adjust --duration (60–1500 frames), --pitch, --yaw, --distance, --map and --size for the scene.
Use an anonymous --device profile to group measurements taken on the same device and graphics backend.

```sh
python3 -I -B tools/pulse/survey.py --client "$CLIENT" --project "$PROJECT" --out "$BUILD_ROOT/current" --device mac-metal --bounds 9 9 44 40 --rows 4
export AIVERSE_PULSE_SURVEY="$BUILD_ROOT/current/survey.json"
python3 -I -B tools/pulse/regression.py "$BUILD_ROOT/baseline/survey.json" "$AIVERSE_PULSE_SURVEY"
```

Use a previous approved survey for the baseline. For a flagged row, select its lane-00.jsonl
(zero-based, two digits) in AIVERSE_PULSE_CAPTURE and inspect worstFrame. The report excludes the
stationary tail. The full recording keeps those frames. Exit 0 means no observed regression, 1 flags
a change and 2 means incomparable or invalid data. The defaults flag an increase above both 10 percent
and 1 ms for frame, body and fully observed GPU p95, or 32 MiB for sampled process peaks.
Use --percent, --ms and --mib to set project tolerances. Missing metrics are listed separately.
The gate compares the profile, game.json, seed, camera sequence, observed ticks, events and quality.
It cannot verify physical hardware or every dependent asset. Repeat suspicious runs on an idle device.

The optional PULSE job in Pose performance regression needs an approved four-row skirmish baseline
made with the example above in the runner's pulse-ci/baseline directory under the external build root.
It reads the file without replacing it. Enable AIVERSE_MAC_RUNNER and AIVERSE_PULSE_REGRESSION
(repository variables set to 1) only on a trusted, configured main runner.

On macOS this separate ABBA command records callback overhead with PULSE off, on, on and off.
It drops the first 120-frame window and compares medians of the remaining platform callback means.
Use the paired differences and repeat spread. This does not measure total game cost.

```sh
python3 -I -B tools/pulse/overhead.py --client "$CLIENT" --project "$PROJECT" --bounds 9 9 44 40 --out "$BUILD_ROOT/overhead"
```

## MCP

Launch aiversemcp with the absolute capture path in AIVERSE_PULSE_CAPTURE and, for comparison, the original
in AIVERSE_PULSE_BASELINE. Use a standalone server with --no-editor for offline work. A linked host needs the same
environment. The server requires Python 3 and the matching engine tools. AIVERSE_PYTHON can select an interpreter.
Only the operator selects files. No tool accepts a path or modifies the project.

| Operation | Result |
| --- | --- |
| pulse_summary | Coverage, percentiles, worst frame, contrast, top locations and situations |
| pulse_hotspots | Ranked spatial groups |
| pulse_situations | Ranked events and combinations |
| pulse_frame | Frame detail and contrast for the required integer frame id |
| pulse_compare | Baseline, candidate, deltas and observed mix check |
| pulse_experiment_report | Paired p95 differences and repeat variation from a completed ABBA report |
| pulse_survey_report | Measured rows from the local survey selected by AIVERSE_PULSE_SURVEY |

For pulse_experiment_report set AIVERSE_PULSE_EXPERIMENT to the absolute path of report.json.
Both report operations accept no arguments, return reportSha256 and never start the game.
For the five capture queries optional integers are fps (1–1000, default 60), cellSize (1–100000, default 16) and limit (1–20, default 5).
The read-only query runs the shared analyzer over local snapshots, up to 16 MiB and 32,768 lines per file.
Verify captureSha256 on subsequent calls. Use the CLI for larger captures. No live control or remote upload.

## C++20

Link the header-only AIVERSE::Pulse target. Record on a single host thread. After start the storage is fixed,
with a hard maximum of 8,192 slots. Startup, manual stop and rearming are covered by tests/pulse/recorder.cpp.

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

Supply increasing frame numbers and monotonic start seconds. Supply serial only when known and increasing.
mark() triggers the next accepted frame. stop() freezes a partial capture. Deliver only valid completed GPU
durations to recordGpu(serial, ms). Detach the prior session's subscriber before rearming. Each frame accepts
16 distinct scope labels and 8 event IDs with 1–63 ASCII letters, digits, dots, underscores or hyphens.
Repeated scope IDs accumulate. Check insertion return values. Export on a cold path.

The JSONL vocabulary extends renderbench FrameStalls. Each frame has f and ms, optional serial, t in seconds,
body, startup, s (named host durations in ms), ctx (eye XYZ, yaw in radians, region, tick and events), trigger.
GPU rows use gpu (serial), ms and optional p (pass durations). Use one capture per file.
GPU-TWIN: exempt — bounded owner-thread diagnostic control, clock sampling, trace I/O and offline analysis.
