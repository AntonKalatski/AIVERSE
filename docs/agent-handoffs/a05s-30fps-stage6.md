# Galaxy A05s fps30 · stage 6 · 5.0

## Plan · 2026-12-16

Branch feature/a05s-30fps-dec05. Merged main 6288c56e14 at
223a78f657eced9069f6e6115b055c373ea2f7a0 after the stage 5 handoff.
Compare the same static AIVERSE test content on a current arm64 engine
and the installed applications. Use dedicated, separately signed test
package IDs with no sensitive permissions. Try the existing STRATA
triangle budget, preserve unbudgeted results and measure both APIs.
Do not alter renderer defaults or replace installed apps. Structural
validation, device tests and new binary verification are pending.

## Stage 6 · installed APK diagnosis

Plan 039ab1a033feea9f4a91de9e22aa94b79f39c3f1.
Implementation 1ff5f1b6ca41f50b08e0673ffb963171bd4f3190.
`tools/perf/a05s_fps30.py` now separates candidate identities, controlled
triangle budgets, diagnostic modes and bounded numeric STRATA counters.
`tests/perf/a05s_fps30_test.py` passed 18/18 with score replay, package
identity and cleanup, report `docs/evidence/a05s-fps30-stage6.json`.
Raw device logs and package files stay out of version control.

`docs/a05s-fps30.md` and `docs/evidence/a05s-fps30-stage6-device.json`
record nine comparison runs on the November 22 installed 0.1.0 spheres
APK. Five STRATA traces confirmed 20 instances and four cooked sources.
The default GLES trace measured 747828 triangles and 9.9 fps. A 250000
target gave 249548 and 15.8 fps. Geometry alone reached 38.0 fps and
disabling shadows reached 22.3 fps. A 100000 target with shadows retained
gave 85434 triangles and 19.8 fps at 1200×540. At 800×360 it reached
minimum 34.2 GLES and 33.2 Vulkan. Explicit overrides are comparisons only.
All 17 debug slots verified clear and no test app process left running.

Next complete the isolated arm64 Release build using STRATA and Vulkan,
then compare the three static test packs in separate test-only packages.
The automatic 30 fps target remains open. No renderer defaults changed.
No main merge, publication, CI or full Mac suite.
