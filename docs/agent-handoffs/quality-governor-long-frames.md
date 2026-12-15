# QualityGovernor: seconds-per-frame devices — handoff

Owner: lighting (render quality governor)
Branch/SHA: claude/taiga-engine-hooks; code a6f0c9d18f401c00c1aca9a619573f7e96b5fbae.
Why: the consumer project chromealex/AIVERSE-Demo-Bear runs at ~7-9 s per frame on the CI's software GL (SwiftShader,
4 cores). The governor counted each clamped frame as 250 ms after a 30-frame warmup, so its first step down took ~46
frames, several minutes; the web smoke's screenshot timed out first. Locally (~4 fps) the same build stepped down in seconds.
Change: `engine/render/QualityGovernor.cpp` — a run of 3+ long frames (>= 250 ms) ends the warmup, and each such frame
counts as `kLongFrameSeconds` (1 s) of window and cooldown time. Isolated long frames are still ignored.
Tests: `$BUILD_ROOT/aiverse_tests quality` on Linux: 128 checks, 0 failed (new crawl case in lighting_quality_governor).
The full `aiverse_tests` run in this tree fails only template-content tests (skirmish template not fetched here), unrelated.
Mac quick gate: NOT RUN.
Next: confirm in the consumer CI that the smoke passes steadily.
