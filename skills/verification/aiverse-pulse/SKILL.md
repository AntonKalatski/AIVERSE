---
name: aiverse-pulse
description: Investigate slow game frames and stutter by camera cell, viewing direction and event combination. Inspect CPU scopes, tagged GPU observations and baseline deltas in a PULSE or renderbench capture.
---

# PULSE frame investigations

Use for a local standalone GameClient run or a renderbench frame trace. See [the capture guide](../../../docs/pulse.md).
For per-system simulation tick profiling or compute twin selection use the existing Studio profilers.

1. Choose a fresh local capture file on the build volume. Set AIVERSE_PULSE_CAPTURE to its absolute path for
   the game and MCP host. On Metal optionally set AIVERSE_PULSE_GPU=1 for the game. Follow the route, then
   exit normally. Record the device, map, build, quality, warm-up, route and intended FPS separately.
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
   Verify the map and build separately. sameObservedRoute in pulse_compare checks ordered camera poses.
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
9. For integration validation run the pulse_ CTests, including pulse_mcp against the built aiversemcp.
   The native recorder lives in engine/pulse/Recorder.h (C++20 AIVERSE::Pulse). See docs/pulse.md for limits.

This is a workflow recipe with no additional runtime library.
