# TerraWeave and fps_animation_actions tests keep their asserts in Release on every compiler

Base: main at 466bbd7bf0. Branch `fix/msvc-test-asserts`, code commits:
- 2200265e11 (`CMakeLists.txt`): eight TerraWeave test targets use `aiverse_keep_test_asserts()`.
- c1ec3c03ae (`engine/actor/CMakeLists.txt`): `aiverse_fps_animation_actions_tests` uses `aiverse_keep_test_asserts()`.

## Problem

`aiverse_terraweave_{sparse_authoring_lod,micro_nutrient,stage70_sustained,native_micro_compile,native_micro_physics_compile,erosion_zones,rocks,landscape}_test` used `target_compile_options(... $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-UNDEBUG>)`. CI builds the tests in Release (`ctest -C Release` on Windows MSVC), so MSVC keeps `/DNDEBUG` and every `assert` in these tests is empty: they pass on Windows without checking anything. `landscape` (3) and `micro_nutrient` (2) also have asserts with side effects, so some test actions were skipped too.

`aiverse_fps_animation_actions_tests` (`tests/fps/animation_actions.cpp` checks only with `assert`) never undefined `NDEBUG`, so in Release it checked nothing on any platform.

All other asserts with side effects found by cppcheck (`assertWithSideEffect`) are in translation units that already keep asserts.

## Change

The nine targets call the existing `aiverse_keep_test_asserts()` helper, which also covers MSVC (`/UNDEBUG`), instead of the gcc/clang-only flag.

## Tests

- Windows 11, MSVC (Visual Studio 2022), Release: a temporary probe `assert(argc < 0 && "PROBE: asserts are live")` in the `terraweave_rocks` test main. Before the change the exe exits 0 (assert compiled out); after it: `Assertion failed`, exit 127. The probe was removed and is not committed.
- Same build, live asserts: 7 of the 8 TerraWeave targets run and pass. This run had the `GL_MAX_TEXTURE_IMAGE_UNITS` fix (branch `fix/gl-max-texture-image-units`) applied locally, needed to build `native_micro_compile`; it is not part of this branch. `native_micro_physics_compile` was not built (physics off in that build tree).
- Same build: `fps_animation_actions` passes with live asserts (the generated project undefines `NDEBUG`).
- Fork CI, Linux gcc and Windows MinGW, `terraweave_*` and `fps_animation_actions`: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47944267218 (success).

## Not run

`native_micro_physics_compile` on MSVC, Windows MSVC in CI, clang, macOS.

## Next step

Review, then PR to upstream.
