# Galaxy A05s fps30 · stage 7 · 5.0

Branch `feature/a05s-30fps-dec05`. Main `6288c56e14` merged at
`223a78f657eced9069f6e6115b055c373ea2f7a0`, also the engine revision of
the measured APKs. Plan `728f9fc3db900e140a11bbc9648c590720125e51`.
Implementation `836020b6f1d1019c7a0b09e554228711cd07cb70`.

## Measurement

- `tools/perf/a05s_fps30.py` waits for the 300-frame STRATA row on slow
  runs, rejects stale, missing or fallback geometry on traces and records
  numeric counters and observed governor steps. Distinct test-only
  identities for unchanged and recooked content. The script does not
  install, replace or remove packages.
- `tests/perf/a05s_fps30_test.py` covers the slow path, mixed valid and
  stale content, package isolation and numerical replay. 23
  tests passed. See `docs/evidence/a05s-fps30-stage7.json` and the numeric
  device data in `docs/evidence/a05s-fps30-stage7-device.json`.
- `docs/a05s-fps30.md` records the release flags, both real hardware APIs,
  the full-scene and diagnostic comparisons and commands. The 5.0 entry
  in `docs/devlog/systems.json` and `docs/features/a05s-30fps.json`
  stay in progress. No renderer defaults, content selection or scoring
  thresholds changed.

## Findings

The same new engine on old sphere data ran at 2.86 GLES and 3.00 Vulkan.
With a target of 100000 triangles it rejected all four format 1 cooks,
rendered zero STRATA triangles and submitted 8990200 camera and 12982504
shadow triangles per frame. The cooker reported four signature mismatches.
A format 1 signature cannot identify which input changed. The host
`aiverse_strata_cooked_tests` passed. The rebuilt pack verified four
current format 3 cooks. Only four .stratack and four .strataidx files
changed. The other 67 entries were byte-identical. Native and DEX code
also matched. The device accepted all four cooked sources. The regular
GLES and Vulkan sphere minima were 10.6 and 9.7. With a diagnostic 100000
target the two paths submitted 85338 STRATA triangles each with shadows
and reached minima 29.7 and 28.3 at 1200×540. Each trace observed no
quality transitions. All four temporary test-only packages removed
after SHA checks. All 17 temporary debug slots verified clear.

On unmodified castle data GLES minimum 40.4 and Vulkan minimum 20.1,
then 33.7 on repeat. On skirmish GLES minimum 58.2. Vulkan missed one
window in both launches, at 12.0 and 12.5. The cause of the recurring
Vulkan drop remains open.

## Follow-up

`engine/render/GeometryScene.cpp` uses the authored triangle target or
an explicit environment override. `engine/render/QualityGovernor.cpp`
and `apps/client/GameClient.cpp` currently adjust material, shadow, light
and resolution levels without authoring a STRATA target. Evaluate a
shared, reversible budget under sustained misses with no changes to
explicit overrides. Test recovery, disabled/manual and absent STRATA
cases alongside governor tests in `tests/tests_view.cpp`, then repeat
the complete device matrix. Verify whether the empty-entity fixture
reaches Screen::Over before the first governor window. Its current
quality update is guarded by Screen::Playing. This hypothesis needs
runtime evidence. Do not waive cook validation or change the
fps30 gate. Full Mac, every platform, NEREID and bench reruns remain
unverified here. No push, main integration or publication.
