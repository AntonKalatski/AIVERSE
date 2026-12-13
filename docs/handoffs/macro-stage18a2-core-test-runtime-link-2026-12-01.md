# MACRO Stage 18A2 — screen fixture compile and runtime link

Branch: `feature/macro-microgeometry-20261130`; observed parent: `aad7321f65623ed88daa9f4684d03c1061360c20`.

## User-provided Mac failures
- macro_screen.cpp: local timing callback named sample conflicts with the
  existing VisibleSurfaceSample sample in the same main() scope. The
  previously resolved pixel and previous focus tile ID also shared the
  name previous. These errors cascade into member access/type errors.
- Incrementing timingFrame inside a call that also reads it produces a
  sequencing warning and obscures the intended test values.
- AiverseGame client link: Renderer3D's TileScratchPool references
  GpuScreenEvaluator methods and destructor from aiverse_macro_gpu.
  The runtime object library compiled, but the final executable did not
  link the evaluator library. The direct recording-RHI aiverse_tests
  target also compiles Renderer3D independently.

## Fix
- Rename only the timing callback and saved focus tile ID. Separate
  increment from observe(). Keep assertions and expected values intact.
- Link aiverse_macro_gpu PUBLIC on aiverse_runtime; its existing client
  archive forwards INTERFACE_LINK_LIBRARIES. Add PRIVATE dependency
  on aiverse_tests, which does not inherit the runtime target.
  Reuse one evaluator library on every host; do not duplicate code.
- Acceptance runner now explicitly builds/links aiverse_client after
  runtime_build, even with --no-studio. Failure/blocked link is not PASS.

## Incremental rerun (after the current run exits)
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
python3 tools/macro/acceptance.py $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --backend metal --jobs 8
```

## Verification limitations
Source fixes authored against the reported errors. Full macro_screen
compilation/execution, actual AiverseGame and Studio links, Metal
acceptance, and all final gates require the Mac rerun. No architecture
switch, build-cache deletion, terrain modification, or main merge.
