# PULSE timeline and history analysis · 2026-12-15

Owner agents, feature/aiv20261215_pulse_analysis. Base bbb862c3d3.
Implementation f7e893f7723dfc981ee6a3db9cad30573e29c7b0 modifies tools/pulse/analyze.py
and tests/pulse/test_analysis.py. The optional JSONL extensions are additive.
No save, gameplay, binary API or default client changes. GPU-TWIN: exempt — offline diagnostic
analysis and serialization.

The summary timeline uses up to 120 consecutive frame-count buckets.
The interval, GPU and single-source process memory peaks can occur on different frames.
The worstFrame points to the longest interval. Missing channels stay unknown. Keep process
metrics separate across platforms, and never sum them with renderer or available bytes.
Memory summaries and endurance describe the retained non-startup samples. The latter
compares the first and last min(120, floor(n/2)) samples for n >= 60 and reports changes
in the mix of observed location and event buckets when available. Session memoryHistory
and frameHistory come from the client on the last measured frame and may include evicted
data. Changing workload, warm-up, caches and allocator behavior can affect these deltas.
An upward change alone does not establish a leak or regression.

The top resources are capture-local rule type indices grouped by operation and index.
Each affected frame contributes once per group. Groups may overlap. lostMs is associated
frame excess, peakMs an observed per-resource host duration where present. Missing labels,
host durations and samples stay unknown. Do not infer the critical path. Streaming peaks
cover sampled gauges and the cumulative stall delta is unknown after a visible counter reset.
Frame details preserve the optional post-callback split under ctx.pacing.

Tests, builds, CI, startup captures, platform checks and the merged-tree Mac gate NOT RUN on
this stage. The user explicitly requested tests after main only. Manually inspected the source
changes. Six new analyzer cases cover independent peaks, sparse history, disjoint memory
sources, changed workload, resource attribution, streaming and malformed data.
Next: coordinator integrates the companion client and UI stages, then runs the PULSE tests
on main including python3 -B tests/pulse/test_analysis.py and checks a real capture in Studio.
