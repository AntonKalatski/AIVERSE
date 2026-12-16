# PULSE 5.0.0 investigations

The four 4.2.0 features remain delivered. The five 5.0.0 items in 4b74a8b015
are development work on a separate branch. No merge into the 4.2 release line.

Delivery scope
- Host and source attribution for ECS, Lua, assets, platform waits and shared GPU timing.
- Per-frame regression checks, repeated local scenarios and before/after verification.
- Identity-bound Studio heat map and investigation of individual frame scopes.
- Bounded recovery of recent observations after an abnormal exit.
- Device evidence, repeatable overhead checks and explicit local CI reference management.

Owners: client for source measurement, analysis for repeatability, Studio for the map,
integration for recording, platforms, reports and documentation. No game state changes.
Plan only, tests not run for these additions. See docs/features/pulse.json.

Plan commit 14694ffaa951c0cfa716850d966d3267b3953172 updates this handoff and
docs/features/pulse.json. No runtime tests for this planning change. Next implement
the bounded recorder, source probes, replay and map overlay on separate branches.

### Recording and identity

4526cf35cc7f4650c634df3e06c1ae4bd5ad7f83 adds engine/pulse/Identity.h.
bb8423d1ef8f17ff620b3254a544bcddf666d389 uses the shared hash implementation and updates engine/pulse/{PlatformTiming,Recorder}.h,
apps/client/{ClientPulse,ClientPulseRecovery}.h, apps/client/{GameClient,GameClientMatch}.cpp,
engine/platform desktop, mobile and web frame loops, Metal and Vulkan waits, tools/pulse/analyze.py,
tests/pulse/{recorder,recovery}.cpp and tests/pulse/test_analysis.py. GPU-TWIN: exempt — optional clock
reads and cold diagnostic I/O. Cross-thread writes publish an immutable snapshot. The owner never
waits for disk during capture. Ran the three standalone client, recorder and recovery tests on
Mac with C++20 and warnings as errors, 18 Python analysis tests and the layer check. Passed.
Native project plan imported from 105c8d978d. Next link all sources and exercise real capture.

### Reproduction snapshot and portable checks

a793c9dcadab8147d9627a4ccce01d550c38f445 updates apps/editor/core/PulseOps.h,
apps/studio-native/StudioTools.h, tools/mcp/audit_registry.py, tools/pulse/query.py,
tests/pulse/pipeline.py, CMakeLists.txt and .github/workflows/pulse-portable.yml.
The new read-only pulse_reproduction_report accepts no paths and recomputes the verdict
from four bounded measurements. Existing MCP seven-tool registry audit passed before
the change. Four reproduction harness tests passed. MinGW cross-compiler syntax checks
passed for recorder, client and recovery. No Windows runtime result from that check.
Next run the linked MCP pipeline, native Studio and hosted portable jobs on the branch.

### Owner-thread accounting and repeatability

9ac56300a5419fc5c6edf84f52b7e081ff560a5e adds engine/platform/ThreadCpuClock.h
and instruments apps/client/ClientPulse.h. tools/pulse/analyze.py and tests/pulse/test_analysis.py
distinguish off-CPU wall time from measured execution. It includes both sleeping and preemption.
CMakeLists.txt registers additional suites. StudioSessionTests.cpp tracks the eighth operation.
Passed the three standalone native checks and the MinGW recovery syntax check. The Python
analysis, regression, survey, experiment, reproduction, baseline, source lookup and overhead
suites passed 53 checks combined. Run 49553866757 passed hosted Linux, Windows and WASM
subset checks on 4cd2cc5713. See docs/agent-handoffs/pulse-mobile-checks.md for mobile limits.
Next validate the replay reader in the integrated client and execute cross-build comparisons.

### Linked agent workflow

2940744f79ce7b2ce141907127aef4b5b2632298 updates CMakeLists.txt, tools/pulse/{query,overhead}.py,
tests/pulse/{pipeline,test_overhead}.py, .github/workflows/pulse-portable.yml,
docs/features/pulse.json and skills/verification/aiverse-pulse/SKILL.md. The report retains
the requested GPU mode. The macOS callback tool now refuses isolated GL before launch.
The Debug targets passed 15/15 before registering diagnose. Reran overhead, diagnose and
baseline separately, 4 + 5 + 7 passed. Catalog check validated 339 skills. The earlier native
Studio check failed on the map binding, corrected by e3a01398e4 with evidence in
docs/agent-handoffs/pulse-studio.md. Next exercise the rebuilt Studio test, Metal client,
MCP and the 5.0.0 branch workflow. No device approval or promotion to main.

### Windows source lookup

bcc922e7e3ab87a8f895e4bc05f2cd57c2a49643 changes tools/pulse/resolve.py, tests/pulse/test_resolve.py and
.github/workflows/pulse-portable.yml. Windows job 152582629474 on 6e2b62561f failed
the sourceHints check for ecs.economy. A Windows directory entry may report zero
links, so defer this check to the existing lstat before opening each file.
Local resolve and diagnose passed five checks each, including the hard-link refusal.
Next repeat the extended hosted matrix.

### Template lookup and native capture

1c0a4643aef638cb7246586d4e6b1f94d094e72f updates tools/pulse/resolve.py and tests/pulse/test_diagnose.py.
Hosted matrix 49556393801 passed all three jobs at 4360a0e640. The first combined build
linked the client but stopped on a stale target list for aiverse_pulse_match_test.
Reconfigured CMake for the expanded target set. Capture used the linked Release client
and the shipped skirmish template with the current source probes, replay reader and recovery.
Four 300-frame flights at 120 FPS budget with 1,200 joined Metal timings. A 90-frame
match-and-camera test at a deliberate 240 FPS threshold repeated frame 58, tick 9,
above budget in all four runs. Camera-only frame 192 on row 3 had an unstable outcome
at 120 FPS. These were integration exercises under concurrent compilation.
Forced interruption of the dedicated recovery client after a checkpoint past frame 180
left 120 readable recent frames with 120 GPU samples and no final capture.
Initially diagnose failed to verify the commented project manifest. Reused the template
comment reader for parsing only. The original bytes determine identity and line numbers.
The corrected diagnosis matched game and map documents, found 74 in-budget peers and
four registrations in engine/game/GameCore.cpp for frame 192. Resolve and diagnose
passed 5 + 6 tests. Layer check passed. Next complete Studio, MCP and control runs.

### Same-area comparison

4fc9803feea8b3b02af7daa8d1351af3ac8d89c7 updates tools/pulse/diagnose.py, tests/pulse/test_diagnose.py,
docs/pulse.md, docs/ru/pulse.md and skills/verification/aiverse-pulse/SKILL.md.
Frame 192 had 74 peers with the CLI default (16), while the panel showed 34 for a cell
size of 8. The new --cell-size 8 option reproduces the latter group at 120 FPS.
Six diagnosis tests passed, including a nondefault cell, negative Z and refusal of zero.
Hosted matrix 49557140838 passed on 0ca7a6a022. Release CTest passed 18/18 before
this CLI refinement. All eight MCP operations registered. Real survey and frame hashes
matched across four lanes. The MCP replay report returned the recorded match mode.
Next repeat the checks and review rendered media before recording the final evidence.

### 5.0.0 devlog preview

763f4f588912b9b386105e27b685f94f0a3601e0 adds docs/devlog/entries/2026-12-15-agents-pulse-replay.json,
docs/devlog/media/2026-12-15-agents-pulse-replay/01.png through 04.png and the generated
docs/devlog/live files. The reviewed screenshots show a real Studio map, frame 192,
Lua frame 63 and the four repeats. See docs/agent-handoffs/pulse-studio.md for
native and Chromium test boundaries. Site feed and check passed. The public 5.0.0
plan remains in progress. This preview is part of the development branch only.
Next verify the branch records, callback pairs and portable jobs.

### Integrated 5.0.0 branch verification

65321face02e6437e2d3c820b4ef20543f3df483 records docs/features/pulse.json and
docs/evidence/pulse-5-{integrated.json,integrated.log.txt,metal.json}. The tested revision
49138af65d0f863c4850d94812e9948e7ac882f3 includes all code, guides and site sources.
The Release client, headless, aiversemcp, native Studio with the updated web bundle and
PULSE test executables built on macOS. CTest -R '^pulse_' passed 18/18 Release and
16/16 Debug. GitHub run 49557945762 passed Ubuntu, Windows and WebAssembly subsets.
Source diagnosis resolved an observed Lua function to engine/game/lua/victory.lua line 37.
Registration and layer checks passed. Direct real report requests through aiversemcp
checked four survey lanes, each frame and match reproduction. The release readiness
check reports two pending areas, platforms and publishing. No merged-tree Mac quick gate
or release integration on this development branch.

At 60 FPS four independent 1,200-frame surveys covered the same four lanes.
All 4,800 intervals had Metal timing. Three exceeded budget. At frame 109 on row 1
the interval reached 27.509 ms. The host waited 19.275 ms for a frame slot inside
engine/gfx/metal/GfxMetal.mm while starting the next frame, against 0.000333 ms
median for 67 in-budget peers. These nested times overlap. No conclusion about
an individual GPU pass or a location-specific cause. Used reproduce.py --survey
with explicit --row and --frame for the additional incident on row 3. All three
incidents stayed within budget on each of four camera repeats. The first pair
of surveys differed on body p95, the second on GPU, memory and isolated spikes.
Both baseline reviews returned unstable. No reference installed, no runner opt-in.
Three ABBA blocks gave a median callback delta of -0.0115 ms and paired MAD
0.1115 ms, classified noisy. This does not establish a speedup or a zero cost.

Site preview built 1,386 pages across nine languages. Site check passed 287 entries,
zero errors. An initial count used the legacy English redirect. Rechecked the canonical
English and Russian pages in preview and on the public site, filtering only roadmap
rows. Both show four PULSE items in 4.2.0 and five in 5.0.0. The branch preview
includes the updated guides, devlog and four frames. No runtime promotion to 4.2.0.

Next validate physical mobile devices, Vulkan and isolated GL hardware and browser
gameplay, repeat idle-device measurements on the trusted runner and require explicit
approval of a stable pair before CI activation. Complete the merged-tree Mac quick
gate and publish the devlog at integration into the 5.0.0 release line.

### Android emulator coverage

bf8b9f48cde74c6f1fb672960f39147eafd5d178 adds tests/pulse/android.sh, updates .github/workflows/pulse-portable.yml
and docs/features/pulse.json. Using the hosted workflow's disposable x86_64 emulator,
run the existing recorder, route, adapter and checkpoint executables. Feed the emitted
fixture back through tests/pulse/pipeline.py. No phone installation or hardware GPU claims.
Local shell syntax, workflow YAML and diff checks passed. Next inspect the hosted job.

### Platform follow-up scope

Keep the existing pulse-recovery item in progress. A web page can disappear without
GameClient::shutdown, so add an explicit, bounded capture in the Emscripten filesystem
for trusted test builds. Count accepted gameplay intervals only and let the match run on.
Reuse the native recorder and exclusive publisher. No URL switch, user input, upload or
persistent project change. Verify the emitted file in a real browser and exercise the
native recorder limits. The physical-device matrix remains separate from emulator checks.

### Browser completion

Plan 338735316bbbb501f3e47392306e80c82733d2a5 updates the recovery item, feed and manifest.
50ced52f2767c00dc2f73ccd32abedb109637d08 adds the explicit gameplay limit to apps/client/ClientPulse.h and the Emscripten
after-frame publisher in apps/client/GameClient.cpp. tests/pulse/client.cpp checks startup,
interleaved menu intervals, exclusive publication and invalid settings. The standalone
C++20 client test passed locally with -Wall -Wextra -Werror. Android and all three existing
portable jobs passed in 49560615119 before the new assertion. Next run the game in Chromium.

5a4ef35bec9bb8d74cb10b35693e8d6b136fdcf0 registers tests/pulse/web.mjs and tests/pulse/web-pre.js in
.github/workflows/pulse-portable.yml and docs/features/pulse.json. Both Node syntax
checks and workflow YAML parsing passed. Browser execution pending the linked build.

### Isolated desktop GL resolution

3341e5372b037c372f8eeeb77b1799d8cbde9d82 updates apps/client/ClientPulse.h and
tests/pulse/recovery.cpp. On CGL the previous client emitted 31 timing rows in
each drawing run but only 12, 11 and 12 were positive. Zero elapsed GL queries
cannot establish the duration. They now leave gaps in isolated capture only.
The C++20 standalone recovery and client tests passed under -Wall -Wextra -Werror.
The focused recovery check places a zero between two positive timings and verifies
the matching serial is missing. Next compare against hardware and Mesa backends.

67ef8c313475a4acb9f62f65e72045e17dcb9b88 updates docs/pulse.md, docs/ru/pulse.md and
skills/verification/aiverse-pulse/SKILL.md. Catalog check passed (339 skills) and site
check passed (287 entries). Next verify native ES timing opt-in and web gameplay.

### Native ES query initialization

8e96020f2d497364018d416328c59b51ac8ca937 updates tools/pulse/survey.py, tests/pulse/test_survey.py,
tests/pulse/test_reproduce.py, docs/pulse.md and docs/ru/pulse.md. The subprocess environment
removes inherited engine overrides. The explicit Linux --isolated-gl path must therefore
set AIVERSE_GLES_GPU_TIMING=1 itself before the backend initializes. Tests verify both
discovery and replay launches, including absence outside opt-in. The survey, reproduction,
regression and baseline suites passed 4 + 5 + 6 + 7. Next run Linux Mesa backend checks.

### Device regressions and repeat visits

Integrated device fixtures 3a322216a5 (tests/pulse/device_timing.h, gl_device.cpp,
vulkan_device.cpp), 07044a5216 (tests/pulse/ios_metal.mm, ios_metal.py,
tests/extra-test-suites.txt) and browser checks 2a9062926b (tests/pulse/web.mjs).
The accompanying device and web handoffs include the source revisions. Native
Metal delivered all 24 tags on physical iPhone and simulator, with zero when off.
The physical diagnostic app was removed and its absence confirmed. The CGL
hardware checks retained 10, 15 and 11 positive rows across three 32-interval runs.
On the small web host, a second visit transferred zero WASM and packaged data bytes.

f381383e05f7ec92679d4f74b60514e89099e26e registers opt-in offscreen tests in
CMakeLists.txt, .github/workflows/pulse-portable.yml and docs/features/pulse.json.
Workflow YAML and Node script syntax passed. Run both Mesa fixtures, an opt-in
Mac CTest and the complete HTML5 game before counting these as platform results.

### Portable timing evidence

8fabf74ef9a60018afe0fdbbe02c0eef4a1ef66b adds opt-in instructions to docs/pulse.md
and docs/ru/pulse.md. Skills check passed (339), site check passed (287 entries).
Workflow 49563156215 on c48d6973d80101544f5b83a2331b295f3773efde passed the
Android API 34 emulator, Linux, Windows and WASM subsets. Job 152608116072
confirmed software execution for both production Linux backends. Of 32 intervals
each, GLES returned 29 positive rows and Vulkan 32. Both validated readback
and serials. The Vulkan observer matched the second subscriber. No physical
Vulkan or Android hardware measurement. Next check full browser gameplay
and compare idle Mac surveys on the 5.0.0 development line.

### HTML5 gameplay and device report

435e25e11b6f615b8f9934b98bf60608dc922f16 updates docs/evidence/pulse-5-devices.json,
docs/features/pulse.json, docs/devlog/entries/2026-12-15-agents-pulse-replay.json
and the generated docs/devlog/live feed. Site check passed 287 entries,
feature structure passed. Run 49561474447 passed both real browser visits.
All six jobs passed on c48d6973d80101544f5b83a2331b295f3773efde in 49563156215.
In job 152608116052 the full HTML5 client used WebGL2 and produced 16 playable
intervals per visit. From navigation to the first map frame on localhost took
6623 and 3365 ms. Ticks advanced from 5 to 30 and 5 to 28. No repeat transfer
of WASM or game data. These are two observations on one CI host.
On Mac the Release build passed 18 PULSE tests and then 19 with
AIVERSE_PULSE_GPU_TESTS enabled. GL retained seven positive rows in that run.
Next sync the 5.0.0 development base, check the regenerated site and record
quick suite and idle performance results. No release publication in this stage.

### 5.0.0 development base

c8f6ef2272444c87585bec982d7e64935b69cdf4 brings the updated release metadata
and upstream changes from 5d29655ded9aa1a75eaf228b0662e85fbe1fb5b3 into this
branch. Regenerated docs/devlog/live/site.json and the daily entry from sources.
Verified the release target, both systems' entries, all five PULSE items and
288 site entries with zero errors. No feature changes on main.

The pre-sync quick build stopped at 90 percent to protect remaining space on
the build volume. CTest did not start. Removed only two generated PULSE site
previews. Retrying the quick suite and Release consumers with the same caches
and the 4.2 default AIVERSE_VIDEO_MOCAP enabled. Next record the results and
run idle Mac Metal checks after the build load clears.

### Post-sync verification

32855840439933a4ec0d6d83749c946c8ef442ad records docs/features/pulse.json and
docs/evidence/pulse-5-platform.{json,log.txt}. The tested tree is
f8a39d7db8fea0d2078417b4767f69e16c1f94a5. Release targets aiverse_client,
aiversemcp, aiverse_headless, aiverse_studio and the focused tests built with
the 4.2 defaults including AIVERSE_VIDEO_MOCAP. The evidence command checks
the skill catalog, layers, MCP registrations and ctest -R '^pulse_'.
All 19 passed. The strict gate now reports only platforms and publishing.

The first post-sync quick attempt and Release rebuild hit low disk space
during compilation. Removed only locally generated Debug executable products
of this branch. Retained the object files. Two Debug targets relinked with
-Wl,-dead_strip,-x shrank from 100 and 69 MiB to 6 and 37 MiB.
Release retry succeeded using its normal linker settings. Next check the
compact Debug suite and the independent Release surveys.

### Compute catalog and first full Debug run

After a space-related stop at 97 percent, the compact Debug build completed.
The guard interrupted CTest at 217 tests. Running the same build with
--quick --no-build --ctest-jobs 4 completed in 1386.42 s with 2 failed of 986.
compute_twin_catalog identified missing PULSE host-only registrations.
collab_studio_tests failed at tests/collab/collab_studio_map_tests.cpp:229
checking a same-size file rewrite with the original timestamp.
No change to the collaboration subsystem. All 17 PULSE CTests passed.

79146b2df7e6c60dd124b3d75c0f750888f4a3c1 adds the four existing diagnostic
exemptions to engine/compute/ComputeTwinCatalog.h and updates docs/features/pulse.json.
The catalog checker passed 203 algorithms. Both previously failing tests passed
three consecutive isolated runs each (--repeat until-fail:3). Next rerun the full
quick gate and refresh the evidence against this corrected tree.

### Post-catalog build and verification

96b850e4e6657923d44789b8230b97d6dfc9567c updates docs/features/pulse.json and
docs/evidence/pulse-5-verified.{json,log.txt} for tested revision
6059577f54f7656363680098d623b202198c86db. Rebuilt affected Release and Debug
targets. Both builds finished after space-related interruptions. Two 2 GiB
temporary test fixtures were removed after an interrupted run. Retained
linked Debug executables for the --quick --no-build runs.

Release PULSE 19/19, layer check, skill catalog, compute twin catalog (203)
and MCP registration passed. The full Debug run with two workers finished
in 2296.14 seconds. All 17 PULSE tests and both previous failures passed.
Seven skipped. Two timeouts (editor_shell_command, sun_vsm_renderer_casters_metal)
passed individually in 1.24 s and 139.92 s without timeout changes. This mixed
result alone cannot certify the full gate. The first idle measurement window
saw 26 to 33 compilers and was not used as a baseline. Next record the final
full-suite result and the measurement conditions.

### Interrupted final check

On 4c560e0f49e74abf91d82dbea3524cf770871336 a further full --quick --no-build
run exited nonzero. The build volume went offline during the run, so its
final report could not be read. The last observation was 18 of 986 completed.
No clean full gate is claimed. The previous complete Debug run had 977 passes,
seven skips and two timeouts, both passing in isolation. Release and portable
reports are committed. The trusted idle survey pair and overhead refresh did
not run. No reference was installed and the CI regression switch was untouched.

Once the configured external build volume is available, check the last report,
repeat the quick gate in a quiet window and rerun the documented skirmish
surveys and overhead series. The linked Debug test programs were retained,
but some intermediate objects have to be rebuilt for a new build.
Run the mandatory combined-tree gate again before any main integration.
Remaining device checks include physical Android and hardware Vulkan.
For 5.0.0 release notes mention map-linked diagnostics, source attribution,
verified replay, optional recovery and bounded HTML5 trace export. No new
save format. The 5.0.0 devlog stays on the branch until integration.

### Main integration candidate

db42ac5cce79a59386b4c11c788cf07b3252e549 combines the PULSE source branch
aee60945ea83403fcc768f414ce37984064519a8 with main d9ffc3519f. Resolved the
generated feed by regeneration. Included the runtime reference correction
from 9234f08c2f (12 PULSE names and eight previously undocumented client
flags). No layers migration in this candidate. Site check passed 290 entries,
runtime flag check passed 383 names. Marked the five implemented 5.0.0 items
done in the candidate feed, tracked physical Android and hardware Vulkan
measurements separately. Local Studio is the visible diagnostic interface,
illustrated by four real Studio captures. No hosted trace upload or demo.

Before the quick build finished, main advanced with ECS changes in f60abfa90b.
Stopped both obsolete builds and incorporated those changes. The two
overlapping sources merged cleanly. Next verify the exact combined tree.

e6fcf58ac7bd21fc56bc15aef1dd6f6ab7ccafb5 integrated ECS f60abfa90b. Site preview
confirmed both languages, both guides, the agents pages, 5.0.0 roadmap and
four matching captures. Compute catalog, layers, skills and partial compliance
passed. Before the builds finished, main 0d03acf662 added the format 5
migration library and project_migrate. Stopped the old runs and synchronized
again to build against the current MCP and project reader.

996efd4e4b7665e45dd2c5424911a25d7a79cae7 synchronized with the format 5
reader. d6105d62df1aac6998a25ac8a051030a4f33af97 incorporated the site theme
from ff137d8b2f while rebuilding. Release 19/19, static checks and site (291)
passed in docs/evidence/pulse-5-main.json. Both guides, releases, roadmap
and system pages and the four screenshots verified against the preview.
The Mac quick run finished in 1142.98 seconds with only export_configure
failing out of 987. Its game-only tree cannot include tools/migrate.
The newly updated upstream 05b3d99f36 reproduces the error with both
tools/migrate/ProjectMigrate.cpp and tools/speech/say.cpp in the upstream
CMake configuration. Next guard those targets without changing editor
or CLI behavior and rerun the full suite.

### Accepted PULSE investigation scope for main

59a3b363aa5a61710e5cf13ea86d72c1aba96587 incorporates upstream 05b3d99f36
and resolves the upstream export_configure failure in CMakeLists.txt.
Only create aiverse_project_migrate for tests, tools or editor core. Check
for tools/speech/say.cpp in the desktop-only provider condition. With
upstream CMake and test inputs the nine-path export previously failed for
both missing files. It now configures. The existing Release cache initially
had no speech target. Regeneration succeeded and both tools, Studio, client,
MCP and the focused targets built.

Mac ./run-tests.sh --quick --debug-info none --jobs 10 --ctest-jobs 4 using
the branch Debug tree passed 980 of 987 in 1254.52 s, seven skipped, no
failures. Skips: museum_range_assets, prisma_compositor_metal,
material_technique_frame, model_triplanar_frame, video_clip_ops,
quake3_bsp_frame and lens_metal_frame. All 17 PULSE tests, project_migrate,
export_configure, editor_shell_command and sun_vsm_renderer_casters_metal passed.
Release PULSE 19/19 and site check 292 entries, see
docs/evidence/pulse-5-main-export.json. The five 5.0.0 diagnostics roadmap
items cover the implemented tools. Device evidence in pulse-5-devices.json
distinguishes OS and backend coverage. Physical Android and hardware Vulkan
remain open under pulse-device-validation. No idle reference installed.

The next upstream change f369ac6cef only modifies VideoEncoderAndroid.cpp.
It is outside the Mac targets. Preserve this change in the squash parent.
Verify Site publication and bilingual pages after the push.

### Final 5.0.0 integration result

2d4ecc0572 records the successful build, manifest and repository evidence.
0e42ea0b4ff68d9e8ffb3001d5151f995c4a000c preserves f369ac6cef from main.
The only additional engine file was the Android encoder, excluded on Mac.
On the final tree, ./run-tests.sh --quick --no-build --ctest-jobs 4 using
the same binaries passed 980, skipped the same seven and failed zero of 987
in 912.28 s. All 17 PULSE tests and export_configure passed again.
The feature's strict validation including Git evidence passed. Repository
--ready still reported 204 pre-existing roadmap consistency errors compared
with 205 on the base, no new errors. The removed issue was PULSE.
No release tag or device benchmark reference change. Site workflow to check
after the 5.0.0 main squash.

## Linux recovery checkpoint regression

CI run 49663552458, Linux x64 GCC job 152968418917 on
d22de2c3a6e00e4f4e1d817e99d4fdf1d6eabc13 failed pulse_recovery at
tests/pulse/recovery.cpp:55 (1.13 s, one failure in 998). The first
checkpoint may be dropped when the worker takes its lock on startup.
No later interval is submitted while this check waits. Reproduce the
schedule and synchronize initialization in apps/client/ClientPulseRecovery.h.
Keep the client nonblocking during frame offers, preserve the original
assertion and timeout and test draining an immediate shutdown.

## PULSE worker initialization 52abae29fa45142808d469ac75623190d5c9a6fb

On codex/verify-5-next-1216 synced with main 7e311614fe, the initial
writer lock could defeat the first nonblocking offer before the worker
had begun waiting. In a throwaway test copy, pausing the writer for 80 ms
immediately after its initial lock and submitting after 15 ms reproduced
the exact Linux assertion on d22de2c3a6. No retry can succeed if there
is no subsequent frame. The same schedule passed after startup fencing.

- apps/client/ClientPulseRecovery.h uses the existing condition variable
  to acknowledge writer startup while holding the mutex. The constructor
  reacquires it after the writer enters its wait. Frame submission still
  uses try_lock. Publication, snapshot bounds and shutdown remain unchanged.
- tests/pulse/recovery.cpp additionally offers just one frame, immediately
  closes the writer and requires exactly one recovered row. Original live
  assertion and timeout unchanged. See docs/pulse.md.
- docs/evidence/pulse-first-checkpoint.json and log record Mac release
  recovery 50/50, client validation, NDK arm64 API 26 and MinGW x64 strict
  syntax, site, skill and flags checks. Invalid-threshold diagnostics are
  intentional negative client cases. Native Linux rerun still required.

Other changes from main include 6288c56e14 and 3736e2aa3c (GENESIS scope,
Windows clock macros and exported tools), and 7e311614fe (ECS E3.10).
Regenerated docs/runtime-flags.md from the merged catalog, 382 flags with
zero problems. The focused MinGW check used small, near and far as locals
after including ThreadCpuClock.h. No force update or release.
