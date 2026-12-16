---
name: aiverse-pulse
description: Investigate slow game frames and stutter by camera cell, viewing direction and event combination. Inspect CPU scopes, tagged GPU observations and baseline deltas in a PULSE or renderbench capture.
---

# PULSE frame investigations

Use for a local standalone GameClient run or a renderbench frame trace. See [the capture guide](../../../docs/pulse.md).
The 5.0.0 branch adds source, recovery and replay observations. Use existing Studio profilers for
per-tick detail or compute twin selection. A 4.2 capture may lack these observations.

1. Choose a fresh local capture file on the build volume. Set AIVERSE_PULSE_CAPTURE to its absolute path for
   the game and MCP host. On Metal or Vulkan optionally set AIVERSE_PULSE_GPU=1.
   For an isolated Linux or Windows GL session use AIVERSE_PULSE_GPU=isolated or --isolated-gl
   on both survey and reproduction. Check gpuSamples. For crash investigation set AIVERSE_PULSE_RECOVERY
   to a fresh native directory and use recent.jsonl if shutdown could not save the capture. Follow the route, then
   exit normally. Record the device, map, build, quality, warm-up, route and intended FPS separately.
   For a trusted HTML5 build use the pre-js fixture in tests/pulse/web-pre.js. Select a fresh MEMFS
   file and AIVERSE_PULSE_WEB_FRAMES (1–1800) with zero threshold and no route. Wait for the web
   capture ready message and read the file in the same tab before closing it. No persistent recovery.
2. Start with pulse_summary (fps, cellSize, limit). Verify coverage and captureSha256 before each drill-down.
   With no MCP use `python3 tools/pulse/analyze.py "$AIVERSE_PULSE_CAPTURE" --limit 5`.
3. Rank lost time with pulse_hotspots and pulse_situations. Inspect worstFrame with pulse_frame (frame).
   Compare outsideBodyMs to contrast.outsideBody before blaming a host scope. An elevated gap warrants
   checking presentation and scheduling. It does not identify a specific wait or exclude concurrent GPU work.
   Check contrast.increases against peers in the same camera bucket. Report the sample counts.
   Never add nested scopes, event groups or parallel CPU/GPU durations. Missing measurements stay unknown.
4. Save the original capture. Repeat the same route with one controlled change, select the original with
   AIVERSE_PULSE_BASELINE and run pulse_compare on the second capture. Verify matched conditions and visual
   or simulation equivalence. A measured association alone cannot confirm a cause.
5. Open Window → Runtime & Diagnostics → PULSE in Studio for the operator-selected local recording.
   For a map overlay use the saved planar map matching both
   project and map identities. Check the build separately. A camera position is not the asset position. sameObservedRoute in pulse_compare checks ordered camera poses.
   Missing pose coverage means unknown. Keep first_view in the recording for a repeatable camera path.
6. For a trusted local project run the ABBA example in docs/pulse.md. Use --capture for a recorded route or
   --route for a scripted flight. Match --seed to the original AIVERSE_SEED (runner default 1). Change only shadows or postfx. Discard partial sets. Select report.json via
   AIVERSE_PULSE_EXPERIMENT and read pulse_experiment_report with no arguments. Check reportSha256,
   both B-minus-A pairs, repeat variation, GPU coverage and image quality before making a recommendation.
   A camera replay does not restore simulation state. Never start a game through a remote request.
7. Use the timeline to choose worstFrame. Inspect ctx.pacing, streaming and resources alongside
   the measured host durations. Resolve type.N against the same game's rule table. Retained memory
   and endurance differ from whole-session memoryHistory and frameHistory. Report missing metrics.
8. For trusted local runs use survey.py with map bounds and a fresh output directory. Set
   AIVERSE_PULSE_SURVEY to survey.json and read pulse_survey_report with no arguments. Inspect the
   corresponding lane-NN.jsonl and confirm captureSha256 before quoting the worst frame. Compare two
   matching device surveys with regression.py. Treat exit 2 as incomparable, never a pass.
9. Run `python3 -I -B tools/pulse/diagnose.py --capture "$AIVERSE_PULSE_CAPTURE" --project "$PROJECT" --engine .`
   for a trusted local project. Match --frame ID, --fps N and --cell-size N to Studio or the MCP query.
   Check identity.status, inBudgetPeers, sourceIncreases, sourceMs and sourceHints. Match the source revision
   separately. Report unresolved labels. Inspect waits.platformMs alongside threadOffCpuMs, which includes
   preemption and sleep. A missing clock is unknown. All nested timings can overlap.
10. To reproduce a survey incident run `python3 -I -B tools/pulse/reproduce.py --client "$CLIENT" --project "$PROJECT" --survey "$AIVERSE_PULSE_SURVEY" --device "$PROFILE" --out "$BUILD_ROOT/repeat-1"`.
    Use --replay with the same trusted match file as the survey to check gameplay. Confirm matching
    ticks, events and camera. For a proposed fix add --candidate with a second trusted executable
    and a fresh output directory. Set AIVERSE_PULSE_REPRODUCTION to reproduction.json and read
    pulse_reproduction_report with no arguments. Match captureSha256 to the chosen lane. Report both
    pairs, control spread, status and budget. Never claim a fix from a noisy or unmatched comparison.
11. For rare hitches inspect peak and per-frame deltas even when p95 is steady. Run baseline.py on two
    independent surveys on an idle device. Require operator approval of both hashes before installing
    a reference. Use --verify on the trusted runner. Never replace a reference from a candidate run.
12. For integration validation run the pulse_ CTests, including pulse_mcp against the built aiversemcp.
   The native recorder lives in engine/pulse/Recorder.h (C++20 AIVERSE::Pulse). See docs/pulse.md for limits.

This is a workflow recipe with no additional runtime library.

For an operator-requested quality search on a local device, use the automatic
selection example in docs/pulse.md. Supply an explicit quality floor and FPS
target. Inspect both repeats and the memory sample counts in tuning.json.
Keep the project unchanged pending visual review. Never launch a client remotely.

For a model LOD or material texture detail search use the local autotune.py
recipe in docs/pulse.md with --setting lod or --setting textures, high to low.
Check sampled process memory separately from texture allocation. Compare both
paired changed pixel ratios with both repeat ratios in pulse_experiment_report.
Review the original PPM frames and diff PNGs before applying an override.
A null recommendation means no supported decision. Do not silently lower
quality in this case.
