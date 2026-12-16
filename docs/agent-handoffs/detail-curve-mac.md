# 5.0 balance and device quality

Implementation 411d3a578f79b08e2f259fa1b3d71e083741c68b on feature/aiv20261216_tuning.
Planning cc7310a63c80fc474d32ace95884d21961c88674. See exact paths in the two
5.0 manifests, docs/handoff/studio-html5/difficulty-pulse-5.md for captures,
docs/application-packages.md and docs/pulse.md for repeatable usage.

## Verification

On a clean checkout, set AIVERSE_TEST_MCP and AIVERSE_TEST_RECORDER to the
built Mac targets. Run python3 -B tools/agents/evidence.py --id detail-curve-mac
-- python3 -B tests/detail_curve_checks.py. The log records seven fitter tests,
76 PULSE Python tests, native recorder, three pipeline tests including MCP,
the Workspace and registry tests and both focused Studio suites. The initial
recorder assertion placed the new keys before events. Corrected the expected
wire order. Reset the synthetic client's per-trial counter between negative
tests. Skill catalog check passed for 339 skills. The site check reported
293 entries and no errors.

Reused Release arm64 objects and libraries in read-only mode. Recompiled the
changed client, view, editor and StudioSession units and other client users of
ClientPulse, then linked isolated binaries. The first LOD experiment exposed
the renderer scale too late. GameView now publishes before object submission
and GameLook scales distance switches while preparing models. Rechecked
with the actual high, medium and low values. An early recorded-route experiment
lost the asynchronous final PPM during shutdown. The client now lets platform
readback complete. The four-frame replay experiment passed after the fix.

On Showcase, streamed loading sometimes changed the start by one callback.
PULSE rejected the mismatched trials. A separate --eager-loading experiment
used the route 20,30,30,36,45>15,28,20,45,0@90, 960x540, 480 callbacks, 30
warmup, seed 1, 165 fps, 1536 MiB and a 5% visual cap. The high-to-low
pair changed 0.0141% of pixels for LOD and 0.4886% for texture detail, twice
each, with zero repeat drift above 16/255. No downgrade met the frame goal.
These single-endpoint results are scene specific. The material tier changes
texture sampling and shader features, and does not rescale source files.

## Remaining integration

The repository-wide strict feature policy has unrelated existing errors.
Keep the roadmap in progress pending the merged-tree Mac quick suite and
squash into main. The designated volume had under 2 GiB free during tests.
Do not treat focused relinking or individual manifests as a release gate.
Next step is to run the integrated suite on a provisioned build volume,
verify the pending site entry and publish through the main workflow.

Confirmed on the corrected client with normal loading in Skirmish. Both
60 fps, 1536 MiB searches kept high over 419 measured samples per run.
The two high LOD p95 values were 8.723 and 9.125 ms. The two high texture
values were 8.825 and 9.718 ms. Replayed the first recorded flight for
texture high versus low. All four control frames reached disk.

The runtime flag check found the unregistered model LOD environment key.
Next stage registers it and refreshes the generated reference and tests.
