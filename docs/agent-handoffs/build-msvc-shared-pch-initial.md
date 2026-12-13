# MSVC build: shared precompiled standard headers

Base: main at 466bbd7bf0. Branch `perf/msvc-pch`, commits:
- 336d9e739c (`CMakeLists.txt`): option `AIVERSE_PCH` and the shared PCH.
- c5ad40f4b4 (`docs/`): feature manifest, feature policy, roadmap entry and this handoff.

## Problem

A clean MSVC build spends most of its compile time parsing standard headers, about half of it in
single-file test executables, where a per-target PCH cannot help.

## Change

`AIVERSE_PCH` (default ON) acts only with MSVC and the Visual Studio or Ninja generator. Target
`aiverse_pch` precompiles 48 standard headers once. Every in-repository C++ target whose meaning-relevant
flags match (compile options other than warnings, C++ standard, extensions, PIC, MSVC runtime, directory
defines) reuses it with `REUSE_FROM`. Third-party, C and Objective-C sources and sources with their own
compile options skip it. Configure prints `Precompiled standard headers: reused by N targets`.

Why MSVC only: Clang rejects a reused PCH when targets differ in language options such as `-pthread`
from `Threads::Threads` (seen on Android); GCC/Clang CI builds use ccache, which does not cache PCH
compiles; Xcode builds a PCH per target. `-DAIVERSE_PCH=OFF` turns it off.

## Measurements

Windows, MSVC 14.44 Debug, Ninja `-j12`, base = main + the GL fix needed for MSVC (see below).

| Case | Without PCH | With PCH | Change |
|---|---|---|---|
| Compile only, all 1913 objects | 600-626 s | 504-512 s | about -17% |
| Touch `Renderer3D.h`, rebuild | 243-250 s | 216-221 s | about -12% |
| Full build with linking (one pair) | 962 s | 917 s | -5% |
| Touch `GameCore.cpp`, rebuild (one PCH sample) | 9.0-9.5 s | 15.7 s | slower, see below |

The full-build pair is one sample; link time varied a lot between runs. Link steps took about 12% longer
with PCH (each target links the PCH object and gets a copy of the PCH PDB). The single `.cpp` rebuild
was slower in the one PCH sample; the observed cause was an extra static library relink, the compile
step alone was not timed. Build tree size +1.5%.

## Tests

All local checks ran on this branch merged locally with the GL fix (#352), because main does not build
with MSVC without it. The merge was not pushed.

- MSVC 19.44 Release, Ninja, all targets, PCH ON: configure reports `reused by 698 targets`, 1286 of 2029
  compile commands use the PCH; build complete, no PCH mismatch warnings (C4651, C4652, C4653, C4605,
  C1853) in the log.
- `aiverse_tests fixed_` 32 checks, `json_` 31 checks, `ecs_` 28 checks: 0 failed.
- `ctest -R "physical_units|coordinate_frames|time_series"`: 4 of 4 passed.
- `-DAIVERSE_PCH=OFF`: configure prints no PCH line; `compile_commands.json` is identical to a configure
  of the same tree without this change (2029 of 2029 entries, 0 different).
- Visual Studio 17 2022 generator (preset `windows-msvc`): configure reports `reused by 698 targets`;
  `aiverse_engine` Release built with the PCH, 0 errors.
- Fork CI at 336d9e739c merged with #352 (no PCH in any of these logs, as intended):
  - Linux x64 gcc: build and 697 of 697 tests passed.
  - MinGW (cross, Wine): build, `aiverse_tests` 275846 checks, 0 failed.
  - Web (Emscripten) + Chromium: passed.
  - Android: NDK library and APK built; the emulator smoke step failed after `adb: device offline`.
    The same emulator failure appears on other branches without this change; Clang gets no PCH.

## Not run

macOS (Xcode and Ninja get no PCH; the Mac quick gate is asked of the integrator).

## Next step

Review, then PR to upstream. Upstream Windows MSVC CI builds only after the GL_MAX_TEXTURE_IMAGE_UNITS
fix (#352).
