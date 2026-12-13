# MACRO Stage 18A — strict focused acceptance

Branch: `feature/macro-microgeometry-20261130`; observed parent: `61feab9135f725110e7874aedcb4ebbd59450e6d`.
Stage 17A/B implementation retained; TerraWeave delegated.

## Delivered
- One-command focused acceptance runner: portable MACRO tests, runtime and
  appearance host compilation, MCP, skill/genre checks, requested backend
  and macOS Studio. External build directory, unique per-revision report
  folder, no pull/merge, clean source identity checked at start/end.
- Correct existing CTest name view_appearance_authoring in the runner.
- Fail closed on missing/duplicate/skipped/failed JUnit cases and incomplete
  native output; require 3 point batches, 7 resolve, 16 capture, 16 HDR
  composition and 4 feather comparisons plus device and final marker.
- Native fixture now requires RGBA16F storage; Vulkan unavailable is skip
  77, Metal unavailable is failure. Strict acceptance refuses either.
  CTEST_FULL_OUTPUT prevents truncation of successful native evidence.
- report.json explicitly retains release_ready=false.

## Changed paths
- `tests/render/macro_gpu_screen_native.cpp`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `tools/macro/acceptance.py`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/handoffs/macro-stage18a-strict-acceptance-2026-12-01.md`

## Actual local verification
Python evidence-reader fixtures: 5/5 PASS with Python 3.13.5. Local source
Git blob IDs: verifier c8c99b9eff1793d8d37870bb991ac60f3e8da78c,
test 14722b654e4a8d90cbc90430bbd10565fe9139db.
CTest 3.31.6 local synthetic suite confirmed skip return 77 emits
status=notrun/skipped and default passed-output limit is 1024 bytes.
A separate synthetic 30000-byte stdout case confirmed CTEST_FULL_OUTPUT
preserves the final marker in JUnit. These are tooling checks, NOT MACRO
rendering or native hardware evidence.

## Run on the Mac
```sh
python3 tools/macro/acceptance.py $BUILD_VOLUME/AIVERSE-builds/macro --backend metal --jobs 4
```
Default includes Studio on macOS; --no-studio for narrower runs.
Use --backend vulkan on a configured supported Vulkan desktop;
--backend cpu never claims native GPU acceptance.

## Remaining
No full repository checkout, C++ compile, MACRO CTest, real Metal/Vulkan,
Studio build, catalog check, or feature merge audit was run in this
continuation. Linux sandbox cannot resolve GitHub for a clone.
Runner source is authored; end-to-end runner still unverified.
The native fixture exercises uploaded attachments/compute, not actual
selected-command PBR scene raster replay. Stage 18B must add and execute
production scene/visual acceptance and measured GPU performance/stability.
Vulkan backend result alone does not establish physical GPU execution.
Local replay remains opt-in. No main merge or terrain changes.
