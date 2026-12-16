# PULSE Studio · 2026-12-15

Owner agents, branch feature/aiv20261215_pulse_recorder. Plan 9327c49e500bf3be39835deff6c9940bbe2c00c6,
code 9bb3f847e96848acc21cf092d2b50324b3e51270. The integration branch owns the manifest, native allowlist,
MCP checks, native images and site. No changes to saves, game state, camera controls or project files.
Paths under apps/studio-web are package.json, src/locale.ts, src/nestedDock.ts, src/windowGroups.ts,
src/types.ts, src/panels/StudioPanelRenderer.tsx, src/panels/pulse.ts,
src/panels/generated/PulseProfilerPanel.tsx and .css, tests/nested-dock.mjs and tests/pulse.test.mjs.

Open Window → Runtime & Diagnostics → PULSE. The panel uses the read-only Workspace operations
pulse_summary (top 20 locations and situations), pulse_frame and pulse_compare with expectedProject.
Reports bind to captureSha256. A changed capture refuses drill-downs. Reload the overview to continue.
The map projects peak time onto XZ for all heights or a specific Y layer. Gaps on large spans are
compressed. The ranked list preserves XYZ, region and yaw sector. A peak in a cell need not indicate
a problem originating in that cell. Timings can overlap. A comparison cannot establish a cause.

Generator dry-run failed because STUDIO_PANEL_TITLES now wraps BUILTIN_TITLES in a Proxy. Applied
tools/studio/new_panel.py in memory with its title anchor pointing at BUILTIN_TITLES. No generator
change committed. First npm run test:web had two dock failures. Registered the panel in the on-demand
test set. Built the final working tree with npm run build -- --outDir "$BUILD_ROOT/dist" (chunk size
warning). On clean 9bb3f847e96848acc21cf092d2b50324b3e51270, npm run typecheck and npm run test:web
passed under Node 22.23.5 (514 passes). From the root, python3 -B -m unittest discover -s tools/studio
-p 'test_*.py' passed 76 and skipped one. git diff --cached --check passed.

Headless Chromium exercised the production bundle through a local transport fixture, with the actual
query.py results from two recorded client camera tours. 980×735 and 240×800 checked in English and
Russian, 1440×900 in English. Viewed map, selected layer 1 (six cells), changed selection to frame
243, inspected frame 325, opened situations and compare, forced a capture digest change and observed
the refusal. The narrow map and panel body had matching client and scroll widths. The older trace
had no pose for strict comparison and correctly showed an unknown route in the updated analyzer.
The isolated fixture refused unrelated shell calls. It and its screenshots stay outside the repository.
Native WKWebView and its allowlist, CI, Windows, Linux and merged-tree quick gate NOT RUN in this branch.
Next verify the native host and add an explicit outside-body interval where measured.

## Outside-body diagnostics · 2026-12-15

Owner agents, feature/aiv20261215_pulse_recorder, 1d204c6dc24a2d70eb585c77ca8f459e40d6970a.
Updated apps/studio-web/src/locale.ts, types.ts and panels/generated/PulseProfilerPanel.tsx.
The frame view shows the optional outsideBodyMs and, when available, the outsideBody
median and difference supplied by the analyzer. An absent value stays hidden. This is
unattributed time. No simulation, export format or project state changes.

Ran npm run build -- --outDir "$BUILD_ROOT/dist" (includes TypeScript, chunk size warning),
npm run test:web (514 passed) and python3 -B -m unittest discover -s tools/studio
-p 'test_*.py' (76 passed, one skipped) on the final sources before commit.
Headless Playwright Chromium with a transport fixture and actual query.py output at
4500adba233e86ed1553f5cd744a9d4e23e2b95a showed frame 325, 21.03 ms outside the
callback, 6.90 ms p50 over 77 peers and +14.14 ms. Inspected both English and Russian
980×850 captures, narrow frame view had no horizontal overflow at 240px.
Native Studio and CI NOT RUN here. Next verify native bridge and repeat on the integrated branch.

## Timeline and operator reports · 2026-12-15

Owner agents, feature/aiv20261215_pulse_recorder, 7ad98520f0ae249a66426421f6b2b7ff775582fd.
Changed apps/studio-web/src/locale.ts, src/types.ts, src/panels/pulse.ts,
src/panels/PulseDiagnostics.tsx, src/panels/generated/PulseProfilerPanel.tsx and .css,
and tests/pulse.test.mjs within that package.

In PULSE → Capture → Timeline, choose a bar and inspect the slowest frame in the
interval. Frame time, GPU time and process memory can peak on separate frames.
The Resources tab shows associations, streaming gauges and sampled memory. Retained
frames have drill-downs. Full session windows may cover evicted frames. The Frame tab
shows available endFrame and next entry intervals, without attributing their causes.

Map survey and Experiment request pulse_survey_report and pulse_experiment_report
via studio.op with expectedProject and empty params. Each displays an independent
operator snapshot, including when a capture is unavailable. Use AIVERSE_PULSE_SURVEY
or AIVERSE_PULSE_EXPERIMENT before launching Studio. Only a lane whose captureSha256
matches the open capture can request a frame. Frame replies still require exact
capture and frame identity. ABBA shows two paired deltas and repeat drift. The
panel never launches the game, follows filenames or changes simulation, controls,
project, save or layout state. No new input bindings or shared UI components.

Tests written for interval and resource navigation, absent values, byte formatting,
survey identity and ABBA ordering. User requested testing after integration into
main. No builds, tests, native QA or screenshots run for this stage. Next, after
main integration, run npm run typecheck, npm run test:web and npm run build with
external output, check both panel widths, actual CLI reports, changed captures,
native Studio and the integrated quick gate. Earlier validation covers earlier
stages only.

## Project plan binding · 5.0.0 development

Branch codex/pulse-map-420, stage 105c8d978de16efdffa7484a18e94ddc67522312 based
on 4526cf35cc7f4650c634df3e06c1ae4bd5ad7f83. The branch predates the 5.0.0
target clarification. Keep this work off the 4.2 release line.

apps/editor/core/MapDoc.h and .cpp expose a read-only comparison with the saved
main document SHA-256. apps/studio-native/StudioSession.cpp and StudioPulseMap.h
add projectMap to a local Studio pulse_summary only. Match game.json, map file,
manifest index, current clean document, epoch and revision. Use the existing
PreviewMapReadScope reader. No file names in the response. The raster uses the
existing editor terrain color projection on a positive X and Z grid and samples
at most 96×96 cells plus up to 512 entity points and 512 connecting roads.
GPU-TWIN exemption covers occasional bounded extraction of existing editor data
for display only. There are no simulation, gameplay, input or save changes.

Added apps/studio-native/tests/StudioSessionTests.cpp fixture coverage and an
opt-in --pulse-map diagnostic for trusted local projects. git diff --cached --check
passed before commit. No native build or fixture result yet. Integration owns the
shared build tree. Next run pulse_studio and verify the actual returned map
in Studio with a fresh recording, plus mismatch and missing-identity fallback.

## Scene heat map and scope filters · 5.0.0 development

Branch codex/pulse-map-420, a38b3e14b01994d18fdd41a5d8a4587c97cecf86.
Within apps/studio-web the stage updates src/locale.ts, src/types.ts,
src/panels/pulseMap.ts, src/panels/PulseProjectPlan.tsx, src/panels/generated/PulseProfilerPanel.tsx
and .css, and tests/pulse.test.mjs. The verified plan keeps true world distances, with X to
the right and Z down. Select a colored cell to inspect the camera position at the peak of
the displayed group. Invalid and off-map positions are counted separately. Select Capture
grid for the compressed chart. Dirty, unsupported or unverified maps keep the grid. Host
groups retain individual ECS, Lua, resource and platform diagnostics beyond the ranked list.
The UI uses ordinary Studio widgets and introduces no raw device actions, simulation or save changes.

The first typecheck exposed a name collision between the project and report snapshots. Renamed
the local project argument. Reran npm run typecheck and npm run build -- --outDir "$BUILD_ROOT/dist-5"
successfully (Vite chunk size warning). The focused pulse.test.mjs passed all eight tests.
npm run test:web passed 520. Python tools/studio discovery passed 76 with one skip.
git diff --cached --check passed. Chromium with a local transport fixture using actual
results from the older repeat recording showed the unverified capture grid in English and
Russian, five displayed cells and frame 228. The selected engine and map fingerprints
are only present on fresh captures. Next run the native Studio test and verify the
matching map and scope tabs with those captures. No main integration or release in this stage.

## Project manifest reader correction · 5.0.0 development

Branch codex/pulse-map-420, 032d65c9dfcec2ae50054559aa4250a520b4034c.
The first aiverse_studio_session_tests --pulse run failed at the ready-plan fixture.
PreviewMapReadScope intentionally limits reads to the maps directory.
apps/studio-native/StudioPulseMap.h now reads only the fixed game.json manifest
through the regular file project reader with a size, saved bytes and fingerprint
comparison. Map reads retain their separate bounded scope. git diff --cached --check
passed. Retest the native target after the integration build includes this correction.

## Reproduction report · 5.0.0 development

Branch codex/pulse-map-420, 3bf233e97b4c1d0618c26a47d91afcc00448d42b.
Within apps/studio-web the stage updates src/locale.ts, src/types.ts, src/panels/pulse.ts,
src/panels/PulseDiagnostics.tsx, src/panels/generated/PulseProfilerPanel.tsx and
tests/pulse.test.mjs. Reproduction requests pulse_reproduction_report with empty params,
displays the verdict from query.py, camera or match mode, exact frame and run order,
paired differences, repeat variation and capture prefixes. Inspect buttons require
the current full SHA-256. No command, path input, new binding or project mutation.

TypeScript, npm run build -- --outDir "$BUILD_ROOT/dist-5" (chunk size warning),
9 focused PULSE tests and all 521 npm run test:web tests passed. Python tools/studio
passed 76 and skipped one. git diff --cached --check passed. Playwright Chromium with
an isolated local transport and actual query.py output from 5045a329cb showed the
4fd74b69 report in English and Russian. Four rows, two pairs, no links to the unrelated
open capture. Width 240 had matching 238px body and content widths. The older client
d149913f used the same build and an intentionally strict 240 FPS threshold in this
sample. This does not establish a performance defect at 60 FPS. Next verify native
map projection and scope navigation with a fresh identity-bearing capture.

## Survey recording and camera repeats · 5.0.0 development

Branch codex/pulse-map-420. Retested the native map binding in
105c8d978de16efdffa7484a18e94ddc67522312 and its manifest fix in
032d65c9dfcec2ae50054559aa4250a520b4034c. Studio web map and report stages
were a38b3e14b01994d18fdd41a5d8a4587c97cecf86 and
3bf233e97b4c1d0618c26a47d91afcc00448d42b. Query sources in tools/pulse
came from 4360a0e6402ce48c2ae6221063d333e2fc76db5e.

Both checks passed with the rebuilt integration binary and a separate copy of
the skirmish project. The previously failing saved-plan fixture now passes.

```sh
export AIVERSE_PULSE_CAPTURE="$SURVEY_ROOT/lane-03.jsonl"
export AIVERSE_PULSE_SURVEY="$SURVEY_ROOT/survey.json"
export AIVERSE_PULSE_REPRODUCTION="$REPLAY_ROOT/reproduction.json"
aiverse_studio_session_tests --pulse "$ENGINE"
aiverse_studio_session_tests --pulse-map "$ENGINE" "$PROJECT_COPY"
```

Playwright Chromium ran the apps/studio-web production bundle in English and Russian
through an isolated local transport. The 60 FPS native response supplied the project
plan for the 120 FPS tools/pulse/query.py summary only after checking capture SHA-256,
map and project identities, map region and cell size. No native WebView run in this
check. Capture 330d08a2 displayed a 64 by 48 sampled plan with 512 object markers.
The five camera positions linked to frames 428, 192, 250, 106 and 50. Clicking the
point at X 25.10 and Z 43.47 opened frame 192. Switching to the grid and back worked.
A simulated identity mismatch returned to the grid with an explanation. At 240 px
both the map and frame reported equal content and client widths of 238 px.

The full lane capture exceeded 8.33 ms on 219 of 451 frames. Survey 1a68e4e7
measured 147 of 300 over budget on lane 3 and 584 of 1200 over the four lanes.
Only the matching lane linked to the open capture. Frame 192 at tick 54 took
9.33 ms, including 1.52 ms in the host body and 7.81 ms outside. GPU time was
1.49 ms. Four ECS and seven platform scopes were present. They can overlap.
The empty Lua and resource groups were disabled. Frame 63 showed one Lua
scope. Resource timing display remains covered by the focused tests only.

Report 6d733ab7 returned to frame 192. Same-build ABBA camera repeats took
8.57, 7.84, 8.62 and 8.54 ms there. Studio showed an unstable result with
two paired comparisons. These measurements do not establish a cause.
The bilingual pulse-next map, platform, ECS, Lua, reproduction and survey PNGs
were checked for private metadata and handed to the integrator outside Git.
Next verify the packaged Studio host on the integration branch.
