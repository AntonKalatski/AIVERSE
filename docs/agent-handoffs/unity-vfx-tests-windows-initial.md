# Unity VFX importer tests run on Windows

Base: main at 466bbd7bf0. Branch `fix/unity-vfx-tests-windows`, code commit c9d0ecdd3d (`tests/UnitTestsFiles.h`, `tests/tests_view.cpp`).

## Problem

`fx_unity_importer_output_is_valid` and `fx_unity_importer_all_modules_play` (`tests/tests_view.cpp:2153` and `:2470`) probe for python3 >= 3.8 with a redirect to `> /dev/null`. Under cmd.exe that path does not exist ("The system cannot find the path specified."), the probe fails, and both tests print "skipped: python3 not found" on Windows although python3 is installed.

Found by clang-tidy `bugprone-command-processor`.

## Change

`havePython38()` in `tests/UnitTestsFiles.h`, next to `havePython()`: redirects to `NUL` on Windows and `/dev/null` elsewhere. Both tests call it. Test code only.

## Tests

- Windows 11, MSVC (Visual Studio 2022), Release, `aiverse_tests fx_unity_importer`: main 466bbd7bf0 gives 0 checks (both tests skipped); this branch gives 33 checks, 0 failed.
- Linux CI (behavior should be unchanged there): https://github.com/VirtualMaestro/AIVERSE/actions/runs/47947448122 — success on Linux x64 gcc.

## Not run

macOS, MinGW.

## Next step

Review, then PR to upstream.
