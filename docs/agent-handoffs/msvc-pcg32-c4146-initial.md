# MSVC: C4146 in Pcg32 breaks targets built with warnings as errors

Base: main at e564f53ccb. Code: `libraries/include/aiverselib/algorithms/Random.h` (branch `fix/msvc-pcg32-c4146`).

## Problem

`Pcg32::next()` rotates with `(x<<((-r)&31))`, where `r` is `uint32_t`. MSVC reports C4146 (unary minus on an unsigned type). Since 2a0214a9fc the targets `aiverse_library_process_optimizer_tests`, `aiverse_library_process_simulation_tests` and `aiverse_library_process_validation_tests` include this header and build with warnings as errors, so the CI job "Windows MSVC" fails on main (seen on 4f4790e0c5 and on PR branches based on 65e91ac3bb) with `Random.h(13): error C2220`.

## Change

`(-r)&31` becomes `(0u-r)&31`: the same value for every `r` in unsigned arithmetic, and no C4146.

## Tests

- Run (Windows, Visual Studio 2022, cl `/std:c++20 /W4 /WX`): a small program that includes the old header fails with C4146; with the new header it compiles.
- Run: the same program hashes 1000 `Pcg32::next()` outputs for each of 64 seed/stream pairs; the hash is identical for the old and the new header.
- Not run: the CI "Windows MSVC" job on this branch (it runs on the PR), the Mac quick gate.

## Next step

Confirm the Windows MSVC CI job on the PR gets past the three process library test targets.
