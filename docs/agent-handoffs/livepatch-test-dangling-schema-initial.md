# The livepatch_object test no longer reads freed memory

Base: main at 466bbd7bf0. Branch `fix/livepatch-test-dangling`, code commit f2fd09378a (`tests/livepatch/object_patch.cpp`).

## Problem

`tests/livepatch/object_patch.cpp:295`: `for (const auto& f : livepatch::objectPatchSchema(*a)["fields"].items())`. The schema `Json` is a temporary destroyed before the loop body runs (its lifetime is not extended through `operator[]` in C++20), so the check reads freed memory.

The same pattern was searched in `engine`, `apps`, `tools` and `libraries` (MapGen, PerksData, CameraPresets, Subsurface, RoadTypes, WalkSwitches, aiversebuild pick, EncounterData): all of those return `const Json&` to a static or to an argument and are safe.

## Change

The schema is kept in a local `Json` before the loop. Test code only.

## Tests

- Red, ThreadSanitizer on Linux clang, full suite on main: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47930278009 (failure: `livepatch_object` fails with heap-use-after-free at `object_patch.cpp:295`; all 8 heap-use-after-free reports of that run are this line).
- Green, AddressSanitizer with this branch: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47947149967 — success on Linux x64 clang, ASan clean. Note that red was TSan and this run is ASan.

## Not run

TSan on this branch, Windows, macOS.

## Next step

Review, then PR to upstream.
