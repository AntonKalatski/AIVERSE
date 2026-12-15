# PULSE ABBA camera experiments · 2026-12-15

Owner agents, feature/aiv20261215_pulse_analysis. Base 35d0366880,
implementation 3532b7402a5ec4f7ae2833bc1254779ce1e858ed.
Changes tools/pulse/analyze.py, tools/pulse/experiment.py and tests/pulse/test_experiment.py.
Target 5.0.0. No simulation or save-format change. Older JSONL still works.
sameObservedRoute checks the ordered orbit poses, eye, region and yaw when known.
It returns null for equal-length captures with missing data. Compare frame IDs,
events and ticks separately. The ABBA runner checks these in addition to observed
quality tiers, map index and played route. Only local trusted clients and projects.
GPU-TWIN: exempt — offline diagnostic process orchestration and report I/O.

Use a new private output directory on the build volume, no shell command as input.

```sh
python3 -B -I tools/pulse/experiment.py --client "$CLIENT" --project "$PROJECT" \
  --out "$BUILD_ROOT/trial" --setting shadows --a high --b off --map 0 \
  --size 960x540 --frames 390 --warmup 30 --route '9,9,24,45,0>44,40,15,28,270@310'
```

Alternatively use --capture "$CAPTURE" instead of --route and omit --frames
(default replay ceiling 1800 callbacks). Require an orbit capture beginning at
first_view with contiguous frames. The original camera sequence must match
every replay routeFrame. For a fly-through, omit the final readback callback
and any following frames. Exclude the first --warmup gameplay frames and require
at least 30 remaining samples. Original JSONL files retain all measurements.
Each pair reports B minus A. Controls compare same-setting runs. No positive
causal claim, image equivalence check, replay of authoritative simulation,
asset fingerprint beyond game.json, explicit cache reset or statistical test.
No live or remotely triggered experiment. Client environment overrides are
cleared before setting the controlled variables. The executable and project
must be trusted by the local operator.

On the clean implementation revision, python3 -B tests/pulse/test_analysis.py
passed 10 tests. With working directory set to an isolated build-volume
directory, python3 -B "$SOURCE/tests/pulse/test_experiment.py" passed 7 tests.
The latter mocks client execution and writes synthetic traces to exercise
ABBA, missing GPU samples, quality and route mismatch, malformed inputs,
failed launch and file protection. Staged diff checks and path scan passed.
The native runs, Studio, platform-specific smoke tests, CI and merged-tree
Mac gate were NOT RUN here. Next: coordinator should register CTest, run
the standalone client through the two routes, retain real evidence and
update the feature manifest. No publication or release action.
