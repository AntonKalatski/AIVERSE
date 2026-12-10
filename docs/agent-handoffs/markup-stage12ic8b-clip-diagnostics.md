# MARKUP Stage 12I-C8B — Clip diagnostics and retained payload

Base 499166414430b799909340630ff26579967ab67e; branch feature/markup-completion; PR #342.

Added allocation-free local counters for requests, admitted/discarded frames and timeouts, observed request-to-poll latency, CPU downscale last/peak time and peak RGBA input/ring payload. Displayed in standalone Debug UI only. No added readback/profiler or shipping telemetry. Readback time includes scheduling/polling; payload is not RSS, allocator capacity, GPU resources or total transient memory. Clip ring pre-evicts before storing to maintain retained payload budget and avoid unsigned addition overflow. Added portable counter/aggregation and byte budget fixtures.

Changed: engine/markup/MarkupPerf.h, apps/client/MarkupDebugHost.h, engine/markup/MarkupClip.h, tests/markup/markup_clip.cpp, CMakeLists.txt, tests/markup/markup_perf.cpp, runner and manifest. Verification: source review only; new code/tests NOT RUN. Real scene capture, clip-on/off baseline, GPU and RSS measurement pending. No new skill or catalog change.
