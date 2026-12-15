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
