# Windows build: no LivePatch hot-reload test module on Windows

Base: main at 27dae8195f. Code commit b75d79e8f8 (`CMakeLists.txt`).

## Problem

Since the LivePatch squash of 2026-12-05 (e45e767645) the Windows MSVC job of the CI stops at:

```
pulse.dll : fatal error LNK1120: 6 unresolved externals [aiverse_livepatch_pulse_v2.vcxproj]
```

`tests/livepatch/generated/v2/PulseModule.cpp` calls engine code (`Json::operator[]`, `Json::fx`, `Json::numberText`, `Json::noteIterated`, `Json::accessLog_`, `Rules::findType`). `aiverse_native_hot_library` builds it as a MODULE that does not link the engine: on macOS with `-undefined dynamic_lookup`, on Linux undefined symbols are allowed in a shared library, and both resolve them from the host executable (`ENABLE_EXPORTS ON`) at load time. A Windows DLL must resolve every symbol at link time, so the link fails with MSVC, and in the same way with MinGW. `docs/livepatch.md` already lists Windows as not covered.

## Change

`CMakeLists.txt`: the Stage 35 test block (`aiverse_livepatch_pulse_v2`, `aiverse_livepatch_hot_tests`, test `livepatch_hot`) also requires `NOT WIN32`, with a comment that says why. Linux and macOS are unchanged.

Not changed: `aiverse_native_module` builds a hot library in the same way when `AIVERSE_NATIVE_HOT_RELOAD=ON` (default OFF). On Windows that option would fail the same way.

## Tests

Windows 11, MSVC (Visual Studio 2022), Release, warm build tree at this commit:
- ✅ main 27dae8195f: `aiverse_livepatch_pulse_v2` fails with LNK1120 (6 unresolved externals), as in CI.
- ✅ This branch: the whole solution builds, 0 errors.
- CTest, all tests except the GPU labels (as ci.yml): 686 of 688 pass. Two fail, not from this change: `macro_appearance_shaders` (0xc0000409, fixed by #322) and `strata_editor` (0xc0000409, aborts without output; passes on Linux; not looked into yet).

Fork CI, Windows MinGW, this branch + the -Werror fix (#326) (run 47645905851): `pulse.dll` is no longer built; the build stops later at a different, existing error: `apps/studio-native/StudioAssetCatalog.cpp` gets the host `/usr/include/errno.h` (`bits/wordsize.h: No such file or directory`).

## Not run

Linux and macOS (the block is unchanged there); MinGW tests (blocked by the host include error).

## Next step

Owner decision on Windows hot reload (link the module against the host's import library, or pass engine functions through the C ABI). Mac quick gate on the merged tree.
