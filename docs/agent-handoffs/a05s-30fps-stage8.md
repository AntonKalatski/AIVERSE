# A05s fps30 · 5.0 · Stage 8

Branch `feature/a05s-30fps-dec05`. Main `87dc304cd1`, including
`7e311614fe`, merged at `f806aee407392f2e847cdc183bc1fc49238e68be`.
Plan `4f0dbeb6c876aa6515fb31e31b84866b5e8d0e33`.
Implementation `cd4709838038eed4d004065777c87ca9bd1a4d93`.

`apps/client/GameClient.cpp` feeds the existing QualityGovernor while
the rendered world remains visible on results. The match tick, camera
actions and gameplay stay under the Playing guard. Paused/menu frames,
presentation-only captures, manual lock and fixed geometry benchmarks keep
their previous policies. Existing quality transitions now log the screen.
No new quality controller or GPU algorithm. No scene or device override.

`tools/perf/a05s_fps30.py` accepts `--require-results-step` on a heavy
recooked result fixture. The separate `results_step` check leaves the
regular fps30 scoring active. `tests/perf/a05s_fps30_test.py` passed
26/26, including numerical replay and rejection of missing, playing-only
or unverified transitions. Report `docs/evidence/a05s-fps30-stage8.json`.
Focused Mac harness compiled the six existing governor tests from
`tests/tests_view.cpp` with `engine/render/QualityGovernor.cpp`, 231
checks and no failures. This was an isolated harness, not full CTest.

ARM64 release rebuilt after the merge (the two-job Ninja invocation
was interrupted to resume with three jobs). A temporary diagnostic
GameClient sampled the post-match screen and the governor on Galaxy
A05s. Playing on frame one, results on frame two. At frame 400 the
simulation still showed tick 2, resolution levels 2, no manual lock
and a 0 ms quality window. GLES minimum 10.6. With the correction and
unchanged RPAK and DEX, a 92.8 ms window on results triggered scale
0.667. Ordinary minima at 800×360 were 17.3 GLES, 14.3 Vulkan.
Explicit 100000 trace drew 85338 triangles at 1200×540 and reached a
29.5 minimum on GLES. Both test-only APKs removed after hash checks,
all 17 temporary arguments clear at exit.

`docs/a05s-fps30.md` and `docs/evidence/a05s-fps30-stage8-device.json`
hold the commands and five measurements. `docs/devlog/systems.json`,
the regenerated feed and `docs/features/a05s-30fps.json` remain in
progress. Next evaluate reversible STRATA work limits under a sustained
frame-time miss. Preserve manual choices, authoring, disabled adaptation
and the existing quality threshold. Full Mac, other device scenes,
CI, push, publication and main integration not performed in this stage.
