# PULSE integration, 2026-12-15

Owner agents, feature/aiv20261215_pulse, implementation 423a19853e1ee3fa87fca8704cef292c45e2fd38.
Substage sources and results are in pulse-recorder.md, pulse-client.md and pulse-analysis.md.
Integration changes CMakeLists.txt, apps/editor/core/{Workspace.cpp,PulseOps.h}, tools/pulse/{query,analyze}.py,
tools/mcp/audit_registry.py, tools/layers/engine_tiers.json, tests/pulse/{test_analysis,pipeline}.py,
tools/skills/catalog.py, skills/catalog.json, skills/verification/aiverse-pulse/SKILL.md, all nine README
translations including English, docs/pulse.md and docs/features/pulse.json. No save or network change.
The new contrast compares matching labels to in-budget peers sharing region, cell and yaw. It only reports
associations. Workspace passes bounded integers to a fixed isolated Python script. Operators explicitly
select their own local captures. No raw player payload, device identity or path is needed in reports.

Ran on Mac arm64 with the external build root, Python bytecode off. Focused Debug configuration with desktop
tests enabled, tools, client, Studio and template fetching off, targets aiverse_pulse_recorder_test and
aiverse_pulse_client_test. Ran bash ./run-tests.sh --no-build --build-dir "$BUILD_ROOT/focused" --filter '^pulse_'
on the integrated SHA. All four passed (pulse_recorder, pulse_client, pulse_analysis, pulse_pipeline).
Synthetic --emit through the CLI showed frame 3, river, rain and sim 37 vs 3 ms, unknown GPU.
The pipeline without an MCP executable skips the server case. The separate Release tree builds the server and client.
Pre-change registry smoke audit on an existing binary listed 699 operations in the baseline.
python3 tools/skills/catalog.py check, python3 tools/skills/audit.py --strict, python3 tests/skills/catalog_test.py,
python3 tools/layers/check_layers.py, python3 tools/readme/check.py, python3.12 tools/site/build.py check,
python3 tools/agents/check_feature.py docs/features/pulse.json and git diff --cached --check passed.
Next check the rebuilt aiversemcp with tools/list, mcp_registry and tools/call, run the game with Metal timings,
and update evidence. Platform matrix, merged-tree Mac quick gate and CI NOT RUN. No release or publication.

## Gameplay and agent verification · 2026-12-15

Owner agents, feature/aiv20261215_pulse, implementation and tested code
c5afe4f0f929516634085b1d3c680c921b2e4e39. Changed apps/client/ClientPulse.h, apps/client/GameClient.cpp,
tests/pulse/client.cpp, docs/pulse.md and docs/features/pulse.json. Optional first_view event and nested
render.scene, render.fx and render.post host durations. Existing frame format, simulation and saves unaffected.
GPU-TWIN: exempt — bounded diagnostic control, clock sampling and trace I/O only.

Build and checks on macOS arm64, AppleClang 17, Metal. All outputs and caches under the configured build volume.
Release tree configured with tests, tools and client ON, Studio HTML5 OFF. Build aiverse_client and aiversemcp,
then the two PULSE test targets. The first combined make call reconfigured the tree and linked aiversemcp
but did not recognize the newly generated recorder test target in the same invocation. The separate invocation
below passed. The earlier full build emitted a pre-existing deprecation warning in engine/video/apple/CameraApple.mm.

```sh
cmake --build "$BUILD_ROOT/mac" --target aiverse_pulse_recorder_test aiverse_pulse_client_test --parallel 16
python3 -B tools/mcp/audit_registry.py "$BUILD_ROOT/mac/aiversemcp" --engine . --feature-manifest docs/features/pulse.json
ctest --test-dir "$BUILD_ROOT/mac" --output-on-failure --no-tests=error -R '^pulse_'
bash ./run-tests.sh --no-build --build-dir "$BUILD_ROOT/focused" --filter '^pulse_'
```

Release 5/5, Debug 4/4 (tools off). The latter was run on the identical sources before the final code commit.
Audit found all five PULSE operations among 704 registered. Tests drove all five via tools/call, plus invalid
queries, bad IDs and file argument refusal. Repeated on clean committed sources using evidence.py, report
docs/evidence/pulse-metal-host.json. Ten Python analysis cases and the native client, recorder and CLI/MCP
pipelines passed. No Studio GUI test or actual server-side game capture.

Real smoke: skirmish template map 0, AIVERSE_BACKGROUND=1 AIVERSE_NO_FOCUS=1 AIVERSE_AUDIO=off
AIVERSE_SPLASH=off AIVERSE_FRAME_TRACE=1 AIVERSE_EXIT_AFTER_FRAMES=360, fresh AIVERSE_PULSE_CAPTURE,
AIVERSE_PULSE_GPU=1, "$CLIENT" --map 0 --spectate --size 960x540. The first run before the nested
scope change (423a19853e) recorded 331 measured frames with 331 GPU samples. Frame 31 took 899.14 ms
with 738.19 ms in host render and a 2.85 ms Metal command buffer. No cause established. On the final
version with a 33.33 ms threshold the stall did not recur. 30 startup frames excluded, 331/331 positioned
and GPU-matched, p95 8.961 ms, peak 9.563 ms. First view frame 31 took 7.848 ms. The first ad hoc
comparison mixed the summary's five-scope preview with a twelve-scope full response and failed. Repeating
with full frame queries and limit 12 on both sides gave exact CLI/MCP frame equality for frames 31 and
361, including all three nested scopes. pulse_compare ran on the two recordings. This stationary check
covers only one spatial bucket. No capture, device identity or private session files committed.

Repeated at 480 requested frames, same options. A = disabled, B = recorder with tagged GPU, threshold zero.
Order ABBA. The platform callback averages in ms for 120-frame windows after dropping the first window
of each run were A [1.657,1.593,1.950], B [1.585,1.798,1.578], B [1.727,1.640,1.697], A [1.670,1.556,1.597].
Median of six window averages per configuration 1.627 vs 1.6685 ms. Only two runs per mode, substantial
variation. These are host callback measurements, insufficient to establish a whole-game overhead budget.
The two B captures each had 451/451 frames matched to camera and GPU. A separate 1 ms trigger check
froze frame 31 plus exactly 300 subsequent frames with 301/301 GPU samples.

Next: validate a moving multi-cell route and repeat the first-view investigation under controlled startup
conditions. Measure overhead on target devices. Complete the planned Studio, replay, experiment and device
stages. CI, merged-tree Mac quick gate, hosted preview, non-Metal and non-Mac targets NOT RUN. No main merge.

### Repeatable multi-cell route

Follow-up on f460f7297e (same runtime and tools as c5afe4f0f929516634085b1d3c680c921b2e4e39).
Two standalone client runs on the same template, settings above, separate fresh trace files,
AIVERSE_EXIT_AFTER_FRAMES=390, AIVERSE_PULSE_THRESHOLD_MS=0, AIVERSE_PULSE_GPU=1 and
AIVERSE_CAM_FLY='9,9,24,45,0>44,40,15,28,270@310'. This uses the existing programmatic client camera tour.
Called tools.pulse.analyze.analyze with cell_size=8. Both runs had 361 measured intervals with 361 poses
and 361 matched Metal samples. Ten distinct cells, six heading sectors and 17 observed cell/direction
groups per run. p95 was 8.780375 and 9.073667 ms, peaks 24.639125 and 15.612083 ms.
With limit 20 and cellSize 8, pulse_hotspots, pulse_situations and pulse_compare via standalone aiversemcp
matched the offline arrays and comparison object. sameObservedMix was true. The slowest frame differed
between passes. No stable location-specific regression inferred. Next investigate cold start independently
and complete the pending workspace, overhead and device checks.

### 5.0.0 investigation and Studio scope · 2026-12-15

Sync 4bde72e6461989e748d4baa929a1dfee62aa77af on feature/aiv20261215_pulse incorporates 55040a191a with the combined docs/devlog/live/site.json feed regenerated by python3.12 tools/site/build.py feed. git diff --cached --check passed. Tests NOT RUN at sync.
Plan: client and engine/pulse for recorded orbit camera poses, tools/pulse for validated ABBA experiments,
apps/studio-web for the read-only profiler and apps/studio-native for the operation allowlist.
Verify two real routes, matched coverage and a deliberate mismatch, plus a native capture and site evidence.
No simulation replay, game save change or release tag. The original delivery remains in progress.

Plan 9327c49e500bf3be39835deff6c9940bbe2c00c6 updated docs/features/pulse.json, docs/devlog/systems.json and docs/devlog/live/site.json. Feed generation and diff checks passed, native checks pending. Next implement three workstreams.

### Measured time outside the host callback · 2026-12-15

Integrated client 57cff6c6a4 with handoff 19e03795d5 and analysis 3532b7402a with handoff 04ff5baa2b
in b4fadacb23. Implementation 4500adba233e86ed1553f5cd744a9d4e23e2b95a on feature/aiv20261215_pulse
changes tools/pulse/analyze.py and tests/pulse/test_analysis.py. It adds the missing stage entry
docs/devlog/entries/2026-12-15-agents-pulse.json, media/2026-12-15-agents-pulse/01.jpg and generated
docs/devlog/live/{entries/2026-12-15,site}.json. Captured a fresh 1280x720 AiverseGame frame on Metal
with PULSE GPU capture on, the same fly-through as above, AIVERSE_EXIT_AFTER_FRAMES=140 and
AIVERSE_SCREENSHOT set to a new PPM. Converted it to JPEG with sips, inspected the actual image.
Ran python3.12 -B tools/site/build.py feed and check (283 entries, 0 errors). No main publication.

Ran python3 -B tests/pulse/test_analysis.py, 11/11. Reanalyzed the first 361-frame flight from the
previous stage with frame=325 and cell_size=8. Interval 24.639125 ms, callback 3.605209 ms, outside
21.033916 ms vs 6.895208 ms median across 77 in-budget peers (+14.138708 ms). The gap can include
several kinds of work and waits, and may overlap GPU execution. No specific bottleneck established.
Missing or inconsistent body measurements remain unknown. Next integrate Studio and check the new
read-only ABBA tool. The first Studio session fixture failed to initialize with no unit types. A minimum
valid rules document is being checked. No platform matrix, CI or merged-tree gate.

### Studio and read-only reports · 2026-12-15

Integrated 9bb3f847e9 and 1d204c6dc2 through 12046e2b4f. See docs/agent-handoffs/pulse-studio.md.
Integration 275ac80514e9aa669de6bee9ad01ab6b7e5e2847 on feature/aiv20261215_pulse, base 55040a191a.
Paths CMakeLists.txt, apps/studio-native/{CMakeLists.txt,StudioTools.h,StudioSession.cpp,tests/StudioSessionTests.cpp},
apps/editor/core/PulseOps.h, tools/pulse/query.py, tools/mcp/audit_registry.py, tests/pulse/pipeline.py,
docs/features/pulse.json, docs/{,ru/}pulse.md, site/docs.json, skills/verification/aiverse-pulse/SKILL.md,
docs/devlog/{entries/2026-12-15-agents-pulse-studio.json,media/2026-12-15-agents-pulse-studio/{01,02}.png,
live/entries/2026-12-15.json,live/site.json}. No game save or input changes. Added read-only report
projection with recomputed deltas, no path arguments and no remote execution of a client.
Native session checks the active project, rejects path injection and verifies a real capture without edits.

Mac arm64 Release, tools/client/tests/Studio HTML5 ON, web build OFF, CMake aiverse_studio_session_tests,
aiversemcp and aiverse_pulse_{recorder,client,route}_test. Replaced the empty rules fixture after its first
failure. Rebuilt and ran aiverse_studio_session_tests --pulse "$SOURCE" with AIVERSE_PULSE_TEST_CAPTURE=1,
AIVERSE_PYTHON and absolute AIVERSE_PULSE_CAPTURE set to the earlier 361-frame flight. PASS. Same environment
for ctest --test-dir "$BUILD_ROOT/mac" --output-on-failure --no-tests=error -R '^pulse_', 8/8 on 275ac80514.
Debug bash ./run-tests.sh --no-build --build-dir "$BUILD_ROOT/focused" --filter '^pulse_' 6/6.
python3 -B tools/mcp/audit_registry.py "$BUILD_ROOT/mac/aiversemcp" --engine . --feature-manifest docs/features/pulse.json
found all six PULSE operations among 705. Pipeline with MCP passed 3 tests. Skills catalog check, strict skill
audit, tests/skills/catalog_test.py, layers, README, check_feature.py, audit_compliance.py --base 55040a191a
--allow-partial and staged diff checks passed. The Studio images use Chromium and recorded query responses,
not a native window capture. python3.12 -B tools/site/build.py feed and check passed (284 entries, 0 errors).
First local build refused the pinned xr-room data from stale origin/gh-pages at 9ff0bf729e. Fetched the
published revision 66d15c675e corresponding to 55040a191a. Next verify the rebuilt pages, final web assets
and real ABBA client trials. No main merge, CI, merged-tree Mac quick gate or release.

### Desktop integration follow-up

275ac80514e9aa669de6bee9ad01ab6b7e5e2847, aiverse_studio build stopped at
apps/studio-native/StudioGameSurface.cpp in playerCounts (GameState.players removed on main).
Plan a narrow read-only fix in this consumer using the ECS owner. No simulation or persistence changes.
Full site rebuild with refreshed gh-pages passed, 9 languages, 1386 pages, 284 entries, 569 media.
Verified both language versions of the roadmap, agents devblog and docs-pulse plus devlog shell.
First real client ABBA correctly refused the mismatched start (initial fly pose was in startup).
Accounting for the recorded pose exposed divergent train_started events at frame 84 from independent
clock seeds. Use the existing client seed override in every run and retain strict matching.

### Controlled flights · 2026-12-15

Plan 1bafd80d28559c179fe6644d269d4cd0d461f3f8 on feature/aiv20261215_pulse updated
docs/devlog/{systems.json,live/site.json}, docs/features/pulse.json and this handoff. Desktop fix
06d138827d with f9f548e0ae, see pulse-studio-economy.md. Before that fix, the full Studio build failed
at playerCounts. Client and server linked. Implementation 3303d716e83ad0392e80ac099bbca07179d0bf9b
changes tools/pulse/{analyze,experiment}.py, tests/pulse/test_experiment.py, docs/{,ru/}pulse.md
and skills/verification/aiverse-pulse/SKILL.md. The seed option is additive. No simulation or save changes.
The first attempted ABBA refused frame 31 because frame 30 (startup) already displayed the initial camera.
The second refused the changed game events at frame 84. Now validate the actual startup pose without
timing it and set the built-in AIVERSE_SEED override, default 1. Event checks stay strict.
Eight synthetic experiment tests passed. Ran the two commands in docs/pulse.md on Mac arm64 Metal,
skirmish map 0 at 960x540, both high vs off, seed 1. No forced cache reset. Concurrent native build,
two repeats per setting, no inference about production performance.

- Scripted camera, shadows. Each run 329 measured frames after warm-up, all GPU matched. P95 B minus A
  in ms -0.318667 and -0.121292, controls A +0.166375, B +0.363750. GPU -0.667125 and -0.499958.
- Replayed first A capture, postfx. Each run 331 measured frames after warm-up, all GPU matched. P95
  -0.010708 and -0.049041, controls A +0.163125, B +0.124792. GPU -0.143 and -0.046.
- 800x450 replay of the 960x540 capture was rejected, no output. Two separate screenshot runs of the
  scripted path with AIVERSE_EXIT_AFTER_FRAMES=119, AIVERSE_SEED=1, AIVERSE_SHADOWS high and off.
  At frame 119 the recorded poses matched and tick was 29. Visually inspected both shots, tree and
  roof shadow appearance differs. No claim of equivalent quality.

Added docs/devlog/entries/2026-12-15-agents-pulse-route.json, matching media 01.jpg and 02.jpg,
docs/devlog/live/{entries/2026-12-15,site}.json and docs/features/pulse.json. Site check 285 entries,
zero errors. Next verify native Studio staging, generated pages, real reports over MCP and clean evidence.
CI, merged-tree Mac quick gate and other platforms NOT RUN. No main merge or release.

### Final focused checks · 2026-12-15

Tested ef7aec57f5e1f396902b6cb6c2b3c372758c5550 on feature/aiv20261215_pulse, includes source
3303d716e83ad0392e80ac099bbca07179d0bf9b and desktop fix 06d138827d. Reconfigured the external
Release tree with AIVERSE_BUILD_STUDIO_HTML5=ON, AIVERSE_STUDIO_WEB_BUILD=OFF and
AIVERSE_STUDIO_WEB_DIST pointing to the agent's final production bundle. Rebuilt aiverse_studio,
including the corrected game surface. Link, binary presence, staged index comparison and
pulse_profiler asset check passed. The full window on macOS and live resource history were not
visually tested. The browser screenshots and native session checks are independent.

Reran Release 8/8 and Debug 6/6 as above. Ran tools/agents/evidence.py --id pulse-5-investigation
on the clean revision above in the same Studio session environment. See docs/evidence/pulse-5-investigation.json
and .log.txt for commands. 11 analysis, 8 experiment and 3 pipeline tests passed along with recorder,
client, route and native Studio session. Two invalid threshold diagnostics are expected rejection tests.
Used aiversemcp --no-editor --port 0 with each real report selected, first A baseline and first B candidate.
Verified four capture digests for each series, pulse_experiment_report digest, pair and control equality,
pulse_compare.sameObservedRoute true, pulse_frame 119 callback remainder equal to CLI and replay link 119.
No raw trace files or experiment directories included.

python3.12 -B tools/site/build.py build --out "$BUILD_ROOT/site" passed with the refreshed published
demo assets (9 languages, 1386 pages, 285 entries, 571 media). Inspected generated English and Russian
devblog-agents, roadmap and docs-pulse plus devlog shells. The latter read entries from the feed.
Updated docs/features/pulse.json, the two evidence files and this handoff. No new runtime changes.
Next exercise native window and history, bound recorder cost and allocations, test further target platforms
and complete the main readiness and merged-tree gates. CI, public deployment of PULSE and Mac quick gate
NOT RUN. No release tag.

Verification of 65b07023f9 (docs/features/pulse.json, docs/evidence/pulse-5-investigation.json and
.log.txt, this handoff). Structural feature check, audit_compliance.py --base origin/main --allow-partial,
skills catalog check, git diff --check and site check passed. Strict check_feature.py --ready refused
performance, platforms and publishing as expected. Strict audit_compliance.py --base origin/main
reported 205 findings including PULSE pending checks, unrelated pending roadmap items and duplicate
inputflow/xr-ar and render/rt-shading-complete mappings. Do not integrate into main until resolved.
Keep this branch and the staged history. No change to public site until main.

### 5.0.0 release card · 2026-12-15

Branch feature/aiv20261215_pulse, source 64a841eb936ac45ef4f4c4c3c64e6c50b89e7f0e.
The previous check covered the general roadmap and missed the release card filter.
Set target 5.0.0 on the four agents/PULSE items in docs/devlog/systems.json, clarified
their Russian and English titles and regenerated docs/devlog/live/site.json. Three in progress,
device and endurance tests planned. No application, save or API change.

python3.12 -B tools/site/build.py feed, check (285 entries, 0 errors), and build --out "$BUILD_ROOT/site"
passed. Verified the four entries, target and statuses in the generated feed and the next-5.0.0
section of releases.html for all nine languages, including exact Russian and English titles.
First file-count assertion also counted the en/ redirect. Checked that redirect separately, then
verified the nine actual language pages.
Reran tools/agents/evidence.py --id pulse-release-plan-500 on the clean source revision with
the same external build and real Studio fixture as above. 11 analysis, 8 experiment and 3 pipeline
tests passed along with recorder, client, route and native Studio session. See
docs/evidence/pulse-release-plan-500.json, its .log.txt and docs/features/pulse.json.
No public deployment, main update or merged-tree gate. The source branch is for review.
Next synchronize with the latest main for integration and complete outstanding readiness checks.

### 5.0.0 remaining scope · 2026-12-15

Start from b8140140e2 plus origin/main f909af0798. Complete the on-demand timeline, automatic
map survey, memory and load observations, resource associations, drift and regression checks.
The user explicitly requested one squash into main first, with tests on main afterwards.
Retain existing stage records, run no pre-merge tests and do not infer readiness from old evidence.
No change to the default gameplay or save format.

Scope f3b252a3fad2529e209152c957b2d56cf966832a on feature/aiv20261215_pulse updated docs/features/pulse.json, docs/devlog/{systems.json,live/site.json} and this log. Regenerated feed. Tests deferred until main as requested. Next integrate the recorder, analysis, survey CLI and Studio.

### Survey and regression tooling · 2026-12-15

Implementation d00f70f411c406e9f5d408310655dc341554432c on feature/aiv20261215_pulse, includes analysis f7e893f772
(see pulse-history-analysis.md). CMakeLists.txt, tools/pulse/{experiment,query,survey,regression,overhead}.py,
tests/pulse/{pipeline,test_survey,test_regression}.py, apps/editor/core/PulseOps.h,
apps/studio-native/{StudioTools.h,tests/StudioSessionTests.cpp}, tools/mcp/audit_registry.py,
.github/workflows/perf-regress.yml, docs/{,ru/}pulse.md and skills/verification/aiverse-pulse/SKILL.md.
Local survey uses 1–32 alternating camera strips and exports the measured segment only in survey.json.
pulse_survey_report only reads the selected report. Exact profile and camera/event checks precede
CI comparison. The opt-in Mac job requires a maintained baseline. The overhead tool measures Mac host
callback windows. GPU-TWIN: exempt — bounded offline CLI, trace I/O and summary comparisons.
No simulation or save changes. Tests and builds deferred until main per user instruction.
Next integrate client and Studio, then capture post-merge results and follow site publication.

### Delivery for main · 2026-12-15

Integrated 8f2a44fa3a5db00be7834c6467cff0746d82abfc on feature/aiv20261215_pulse, incorporating bba57e9487.
Recorder 032797f948 (pulse-memory.md), analysis f7e893f772 (pulse-history-analysis.md),
Studio 7ad98520f0 (pulse-studio.md), automation d00f70f411. See docs/features/pulse.json for
the complete path list. Preserved both feature registrations in docs/agents/feature-policy.json
and regenerated docs/devlog/live from the merged systems and entries. Four items targeting 5.0.0
record implementation delivery. No engine version bump, save changes or release publication.
New tests and current builds NOT RUN before integration at the user's request. Previous devlog
evidence covers the earlier captures only. Next run focused native, Python, survey and Studio
checks on main and confirm the Site workflow. Real devices beyond the local Mac need separate evidence.

### Post-integration measurements · 2026-12-15

Tested main 0ee2c24be5003ba17ea2dcb32eafd90d72688f5e (feature 3da9af3f171d981e83031809af22b2fd88b4bb30).
The delivery above remains the pre-integration record. The following measurements were taken after the squash.
No engine version or release tag changed.

- macOS arm64, Metal. Debug and Release PULSE targets, client, MCP and native Studio.
  `ctest --test-dir "$BUILD_ROOT/mac" --output-on-failure --no-tests=error -R '^pulse_'`
  and `bash ./run-tests.sh --no-build --build-dir "$BUILD_ROOT/focused" --filter '^pulse_'` passed 10/10 and 8/8 respectively. A premature standalone session launch while the linker was active
  exited 137. The completed binary passed the same invocation with lane 02 and the CTest suite.
  The focused replay including Python and the Studio session is in docs/evidence/pulse-main-500.json.
- Studio production web build, 517 web tests passed, 76 tool checks passed and one skipped.
  Chromium in English and Russian used actual query output through an isolated test transport.
  Verified timeline selection, changed-capture rejection, the four-run experiment and the map survey.
  The timeline and experiment media reuse the earlier Metal recordings. The map survey is from the new client.
- Followed docs/pulse.md with skirmish, device mac-metal, bounds 9 9 44 40, four lanes and defaults.
  Two independent surveys produced 1,200 flight frames each, all with GPU samples. The regression command
  matched camera, ticks, events and settings across the two runs with no unavailable metrics or threshold violations.
  A concurrent build makes these unsuitable as a device baseline. On lane 02, tick 66, frame 228 took
  8.441 ms then 28.349 ms. The second sample spent 1.494 ms inside the client, 0.024 ms ending the frame
  and 26.831 ms until the next callback. Metal measured 1.568 ms in parallel. No streaming stall was recorded.
  At cell size 16 the 253 peers had a median 7.076 ms outside the client.
  The Studio screenshot uses cell size 8 (67 peers, median 7.057 ms). A platform trace would be needed
  to attribute the pause. The comparison uses p95 and does not flag an isolated peak as a sustained regression.
- Requested 2,250 frames with threshold zero, GPU timing enabled and the camera moving over the same map.
  Session history covered 2,221 measured frames after startup, with 37 footprint samples beginning at frame 31.
  The ring retained 1,801 detailed frames with matching GPU samples, displayed in 120 intervals.
  This checks eviction and aggregate retention. It does not establish long-duration memory stability.
- Ran the documented macOS overhead command after the build. Median callback window times for
  off/on/on/off were 1.246, 1.366, 1.643 and 1.992 ms. Paired changes (+0.120 and -0.349 ms)
  disagree in sign. Repeat changes (+0.746 and +0.277 ms) prevent a reliable cost estimate.
  The command measures the callback only. No fixed overhead guarantee follows from this sample.
- After the build repeated the same two four-lane surveys. All route fingerprints matched.
  Frame 228 in lane 02 took 8.606 and 8.464 ms. None of the 2,400 measured frames exceeded
  16.67 ms (peaks 9.169 and 10.451 ms). The CLI reported no regressions or missing metrics.
  This does not isolate a cause for the original spike.
- Verified the seven PULSE tools in the MCP registry. On all four lanes of the second survey,
  pulse_survey_report, pulse_summary and pulse_frame matched capture digests and worst-frame observations.
- Site workflow 49543692649 published main. After Pages propagation, four 5.0.0 PULSE rows were visible
  on the Russian and English release pages. Also verified the Russian guide, roadmap and agents page.
  The Studio panel relies on a local host and is illustrated with real captures instead of a browser game demo.
- CI 49543692613 was cancelled as main advanced. PULSE comparison was skipped on run 49543988284.
  There is no approved local device baseline. Do not treat the trial runs as CI approval.
  Remaining coverage includes the full Mac quick suite and physical devices beyond this Mac.
  Next, provision an approved baseline on a trusted runner and repeat the documented surveys per device.

### Studio media and verification follow-up

Stage a24370cd356fc300817ed447f3e337d36b8e986b updated docs/devlog/entries/2026-12-15-agents-pulse-studio.json,
docs/devlog/media/2026-12-15-agents-pulse-studio/03.png through 06.png, docs/devlog/live/site.json and
docs/devlog/live/entries/2026-12-15.json. The site check reported 286 entries and zero errors.
The evidence replay at this stage used the binaries built from 0ee2c24be5 above, the same PULSE sources
and test scripts, and both saved pairs of local surveys. It did not rebuild the intervening unrelated changes.
See docs/features/pulse.json, docs/evidence/pulse-main-500.json and docs/evidence/pulse-main-500.log.txt.
Next verify the refreshed screenshots after Pages publication.

### Release target correction · 2026-12-15

Stage 5a91169a32096c10557cb18c062fe14418108188 supersedes the earlier 5.0.0 plan.
Release notes for 4.2.0 should include PULSE local capture, camera surveys, slow-frame
diagnostics in Studio and MCP, and regression comparisons. No save format, API or tag changes.
Only the four agents roadmap targets changed in docs/devlog/systems.json and docs/devlog/live/site.json.
Both guides (docs/pulse.md and docs/ru/pulse.md) match the next release in docs/devlog/releases.json.
Site feed and check passed (286 entries, no errors). Replayed the focused tests and both saved
survey comparisons with the existing binaries from 0ee2c24be5. See docs/features/pulse.json and
docs/evidence/pulse-target-420.json with its log. Platform coverage remains open.
Next verify the public release card and both guide headings after deployment.

### 5.0.0 roadmap · 2026-12-15

3944db289702dccf17b7fd937442975811d9974f adds five in-progress PULSE items to
docs/devlog/systems.json and regenerates docs/devlog/live/site.json. The four delivered
items continue to target 4.2.0. Site feed and check passed (286 entries, zero errors).
This is a plan only. No engine changes or platform claims. Implementation and test
records belong to the separate 5.0.0 development branch until the release line moves.
