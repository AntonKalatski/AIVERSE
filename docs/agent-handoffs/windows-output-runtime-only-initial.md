# Windows build: only runtime files in the game folder

Base: main at 65e91ac3bb. Code: `tools/aiversebuild/main.cpp`, `tests/tests_services_build.inc` (branch `fix/windows-output-runtime-only`).

## Problem

With the Visual Studio generator, `buildWindows` copied the whole `build/windows/<Config>` folder into `Builds/windows/<game>/`. That folder also holds every static engine library (47 `aiverse_*.lib`, about 264 MB for the order-upgrade demo) and the exes of earlier game names built in the same tree (after a rename both `Old_name.exe` and `New_name.exe` were shipped). The game folder was 331 MB.

## Change

The Visual Studio path now copies what the MinGW and Linux paths already copy: the game exe, `copyPluginRuntime(o, "windows", ...)`, `THIRD_PARTY_NOTICES.txt` and `placeContent(...)` into `content/`. No new helper.

## Tests

- Run: `aiverse_tests aiversebuild_windows` (Windows, MSVC Release, Ninja) on a local tree with #379 and #380 combined: `aiversebuild_windows_output_is_runtime_only` passed, 10 checks, 0 failed.
- New source test `aiversebuild_windows_output_is_runtime_only`: `buildWindows` has no `copyDir(dir, out / g.exe)` and calls `copyPluginRuntime` and `placeContent` in both Windows paths.
- Run: its checks replicated outside the test binary — they hold on this code and fail on the previous code. The test itself was not run (it lives in the editor test binary, which was not built).
- Run: MSVC Release build of aiversebuild from this branch; incremental Release build of the order-upgrade demo with it (Windows 11, Visual Studio 2022): exit 0, game folder 331 MB -> 35 MB (exe 33.9 MB, `content/content.rpak`, `THIRD_PARTY_NOTICES.txt`), the game starts from that folder and shows its window.
- Not run: a cold build, a game with native plugins that ship runtime files on Windows, a non-pack (`--no-pack`) content layout, the Mac quick gate.

## Next step

Build and run the editor tests (the new test), then the Mac quick gate on the merged tree.
