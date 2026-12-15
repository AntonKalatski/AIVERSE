# PULSE offline analysis · 2026-12-15

Owner agents, feature/aiv20261215_pulse_analysis. Plan inherited from 9c3164d1b8.
Implementation b6b1c893cef9342ba49344f4c6d3c255e3ef6c5f changes
tools/pulse/analyze.py and tests/pulse/test_analysis.py. Target 5.0.0.
No simulation, game save, native ABI, renderer or runtime behavior changes.

The CLI and Python analyze() function consume FrameStalls and PULSE JSONL.
One input is one capture. Join only unique nonzero device serials. Exclude startup.
gpuMissing includes ambiguous matches. Zero matches leave GPU timing null.
Keep frame intervals, host body wall time, nested scopes and GPU passes separate.
Use nearest-rank percentiles. lostMs sums positive interval excess over budget.
Rank regions with 3D floor cell indices and 45-degree yaw sectors, single events
and exact event sets. Event groups overlap. Missing camera coordinates stay unknown.
Frame and summary details limit the longest scopes and GPU labels separately.
The baseline delta is descriptive, candidate minus baseline. Check the observed
bucket mix plus hardware, cache, workload and visual equivalence before inferring
a change. GPU-TWIN: exempt — offline diagnostic tool for existing JSONL captures.

Ran on the clean implementation revision: python3 -B tests/pulse/test_analysis.py
passed 9 tests. git diff --cached --check passed before committing. A synthetic
in-memory Python smoke test timed analyze(sample) with time.perf_counter(), three
runs at 76.7 / 64.8 / 102.0 ms for 3,600 frames, two scopes per frame, 184 camera
buckets, three event groups and 3,600 GPU rows in reverse order. All GPU rows
matched. 212 of the synthetic frame intervals exceeded the 60 FPS budget.
This excludes file I/O, native collection and interpreter startup.

Limits: trace memory scales with input. Use bounded captures and stable labels.
Invalid data raises ValueError. Startup-only captures have no measured frames.
Only frame-scoped associations, no cause or critical-path inference.
Native capture round trip, MCP, real devices, CI and merged-tree Mac quick gate
NOT RUN here. Next: coordinator registers the Python suite in CTest, checks
the native recorder's --emit stream through the analyzer and updates the manifest.
