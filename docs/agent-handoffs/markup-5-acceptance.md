# MARKUP 5.0 acceptance

Branch `feature/aiv202612161_markup_trace`. Started from
`09e7d95227f1aa4d60d589cae55d2bc1231b114e`. Merged
`67f600ec70bdb2fa0ddcb474bcec596bf4272d1b` in
`a5fc577608289c95fe1a64d444501a0aab1a2964`. Preserved both the SIMD
policy and the MARKUP prerequisite in `docs/agents/feature-policy.json`,
regenerated the site feed and checked 299 entries with no errors.
The ECS owner covers ecs-only-migration and compute-profiler. The hosted
Studio simulation profiler belongs to Studio. No shared certificate edits.

The base record has 14 open checks. Follow `docs/markup-interactive-acceptance.md`
on disposable content. Verify input, clip isolation, real captures, release
exclusion, feedback, Studio, graph and Inspector scope, performance and
dependencies. Local site materials only. No physical devices, external
agent launches or user content. Use existing owner APIs and keep the
interactive checks distinct from unit tests. Test orchestration adds no
computational kernel. No full Mac or CI run.

Plan `4f3fe431de3eba24143bcb7b28541254a56e62c2` updated
`docs/devlog/systems.json`, `docs/devlog/live/site.json` and
`docs/features/aiverse-markup.json`. Site check passed 299 entries.
Feature record passed structure only. Next run the isolated application
through the existing host event and capture paths.

## Packaged regression and checkpoint repair

Implementation `5a7b7263f053bfe4c60259a096edce83e8c225d3`.
`engine/markup/MarkupClip.h` and `apps/client/MarkupDebugHost.h` associate
a pending image with the actual submission. Expired serials lose the tick.
`tests/markup/markup_clip.cpp` passed with Clang C++20 and warnings as
errors, including delayed and expired tags. The filter is unchanged.

`tests/markup/trace_host.inc` and `tests/markup/host_acceptance.py`
run through the packaged host. The short probe passed default and
rebound drawing, historical export, redaction and resume. Cold startup
exceeded 75 seconds once. The longer scenario first tried closing before
Metal scheduled readback. Waiting for the actual pending callback exposed
a separate refusal at unchanged tick on an already paused map.
Diagnostic build only, outside source control, confirmed the save pool
count check failed with an unexpected empty VideoFullscreen pool.
`apps/client/GameClient.cpp` now passes a match to the cutscene query
only when it can have playback and fullscreen components. No registry,
save validation or REEL code edits. Procedure in `docs/markup.md`.
Next rerun the full scenario against the rebuilt CMake target.

Studio web production build passed, focused panel tests 50/50 with
zero skips. Both forbidden Release flag combinations were rejected.
`docs/evidence/markup5-bridge-mac-py312.txt` records 28 installed host
packages checked against the pinned SDK dependency graph, with installed
license file hashes. This is local acceptance inventory only. Distribution
review and other platforms remain separate.

## Paused refresh verified and local site updated

Site stage `94ea5b8e6cba50db9675306478e1c3febea0d0ab`.
Rebuilt the changed GameClient and host against cached Debug libraries.
The disposable Skirmish package passed both default and rebound runs.
Each stored all 13 requested clip frames without timeouts. Closing
an outstanding capture, reopening it, verifying a newer same-tick
presentation and restoring the previous pause all passed. This is a
short regression run, before the CMake rebuild and timed workload.

`docs/devlog/entries/2026-12-16-markup-causal-chains.json` now includes
`docs/devlog/media/2026-12-16-markup-causal-chains/overlay.png` captured on
Metal at 1280 × 760, tick 48. Inspected the actual pixels and PNG chunks,
losslessly compressed to 812038 bytes. Regenerated
`docs/devlog/live/site.json` and `docs/devlog/live/entries/2026-12-16.json`.
Local site validation passed 299 entries with zero errors. No publication.
Next collect fresh formal results on the packed Debug and Release clients.

## Current local checks

`6c0bb9d01332fa97e69f34d8ce34cd778e16356b` records tests at
`489cbd2c7fcfcf04cd4bd140697b2f210a0e6634` in
`docs/evidence/markup5-local.json` and its matching log.
The cached float and deterministic cases passed for causes, repro and
simulation profiles. Both Pulse generations compiled in syntax checks.
The 50 Bridge unit tests and five-tool SDK stdio audit passed, including
session isolation. Revalidated 28 host dependency pins and installed
license hashes. Passed 50 targeted web tests without skips, package
exclusion checks, clip, ECS, twin catalog, layers, skills and site.
Both `docs/features/aiverse-markup.json` and
`docs/features/markup-entity-trace.json` passed structure. Replacing
the pre-sync report in stages. Next record the rebuilt clients, including
full pause and clip measurements, before reevaluating readiness.

## Paired Debug clip workload

`f380cc39d5e72ebd421e376a17719736fe70dc65` records tests at
`b0ef2a2f66e1065fc868d1a8305e4feadf4ae6b2` in
`docs/evidence/markup5-workload.json` and its matching log.
Metal on Apple M3 Ultra, macOS 15.6, arm64 float Debug, packed scripted
Skirmish, map 0 default starting view, 1280 × 760 stock settings.
Rebuilt client entry point and GameClient with cached Debug libraries.
All three pairs of 30 seconds passed the functional checks. Frame wall
time in ms went from 15.253 to 29.208, 14.710 to 44.924 and 13.967 to
49.067. The log separates sampled render CPU sections and backend GPU
time from the readback wall counter. 438/438 requests stored without
timeout. Peak retained RGBA was 15617952 bytes within 48 MiB. Highest
sampled process RSS was 206656 KiB. One readback took 4233.673 ms.
Concurrent builds and memory pressure make a controlled retest necessary.
No throughput PASS. Both manifests passed structure. Next complete
production baseline and check current native test coverage.

## Packaged causal roundtrip and new upstream ABI

`5dd788fe510a1cd5c1c120d8e169efafc9dd384f` adds
`docs/evidence/markup5-probe.json` and matching log, tested
`0fdc253f4fa442d915d46b58820a92759bb6ad03`. Repaired packed Skirmish
client on the 67f600ec70 base selected the same projected candidate over
two pauses, seven script writes to Unit.hp at tick 29. Local repro stayed
private. Agent Bridge stdio accepted the task and both images with exact
frame metadata and an idempotent retry. Late Metal drawable passed.
The Controls package loaded for 90 frames. Projection grants no Inspector
authority. The isolated trace validator passed. The strict gate still
blocked on 11 base dimensions. Partial audit 4/0, strict 4/34 including
inherited ECS and Studio findings. Both diff privacy checks passed.

During the rebuild main advanced through E4.3a and navigation SIMD
to `482ab96959bd21b7e2f6d0530452719a6f6ff656`. MapGrid layout changed.
Stopped both incomplete CMake jobs on the previous tree under severe Mac
memory pressure. Neither job counts as passed. Next integrate the new ABI
and Lua flush step, use serial focused verification.

## Upstream E4.3a and navigation SIMD

Merge `d3f03ee2553fa1d3c9f84367cebd88a6fcc8fafa` integrated
`482ab96959bd21b7e2f6d0530452719a6f6ff656` including
`112732ecdb` E4.3a. The Lua delivery callbacks and upstream per-tick
flush coexist in `engine/game/ScriptEngine.cpp` and
`engine/game/GameCore.cpp`. CMake retains both the packed MARKUP fixtures
and the navigation SIMD test. Site validation passed 299 entries.
No old object files can be treated as evidence for the changed MapGrid ABI.
Next extend the existing `tests/markup/markup_causes_game.cpp` to check
both Lua stores before any checksum and replay the marked command.
Use the same in-progress roadmap and scoped manifests.
