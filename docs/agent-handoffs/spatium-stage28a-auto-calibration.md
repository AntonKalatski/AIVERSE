# SPATIUM Stage 28A — bounded automatic whole-group calibration

Task #341. Branch feature/aiv341_spatium. Previous handoff 81d68d3d.

## Delivered
- `engine/spatial/MortonBatchTrialBudget.h` (ca2d1699): pure monotonic attempt admission. Default minimum gap 8 frames, at most 16 attempts per fixed 128-frame window, 2–16 instances, 65,536 logical node-work units and 512 KiB requested readback bytes per group. Multiplication overflow avoided by division checks. Failed encodes still consume reservations. This is not a hard timing or device-wide memory bound.
- `engine/render/StrataSpatialBatchCalibration.h` (cd9fe12f, a2c255c2): `automaticTick` gives pending polling priority, refuses same-frame repetitions, waits for a mismatching pending trial's fence before dropping evidence, and reserves work before scheduling. Includes root verification in the node-work estimate. No new drawable packet and no synchronous wait. One tracked pending trial; partial failures retain existing selector/fence lifetime contracts.
- `GeometryScene.h/.cpp` (dac3de85, 6efece27): default-off `setStrataSpatialBatchAutoCalibration` and cumulative scheduled/budget-denied/waiting/polled/refused counters. First eligible scene batch can schedule isolated compute/readback before ordinary draw selection. Requires measured routing, physical-class Vulkan and independent existing selection/raster gates. Can collect cost samples before host cost approval; production publication still requires host cost gate and measured route. Other paths retain ordinary fallback. Existing dynamic class option remains separate.
- `tests/libraries/spatium_morton_batch_trial_budget.cpp` (a38fb7cd), CMake registration (aa9772b6): invalid limits, oversized group/work/readback, same-frame retry, gap, fixed-window exhaustion, rollback and defaults.
- `tests/render/strata_vulkan_kernel.cpp` (96c692b8): strict physical calibration fixture adds 48-frame automatic scheduler case, two accepted trials, completion polling, exhausted budget, duplicate-frame refusal and one Legacy/Rebuild sample each. Authored, not executed.
- Feature manifest/policy (aaca6ab4, dbca433b), STRATA docs and core/STRATA skills (9731cf99, 9918ffdf, da1d6d13).

## Actual verification
- `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium` exited 128 in Linux container: Could not resolve host github.com.
- Reconstructed two exact files in /tmp/spatium28. `git hash-object` matched remote blobs: MortonBatchTrialBudget.h 9efbb0185ad533e09ea8a565f47a64bc143e6a00, spatium_morton_batch_trial_budget.cpp 006fc52c6e5628cb491da166abeb8216fd1f60ad.
- Both GCC and Clang `-std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I.` builds and test runs PASS; Clang `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I.` PASS, no sanitizer reports. 3/3 isolated CPU runs, not full native compilation.
- Native CMake/CTest, physical Vulkan GPU, Metal, end-to-end rendering and actual performance measurement not executed. Catalog generate/check/list not run.

## Limits and next
Budget is per scene, not global device-wide, and measures logical node work/readback size rather than wall time. Scheduling occurs only when an eligible scene batch is encountered; absent groups may leave a pending observation until later eligible tick or shutdown. Whole-frame impact and calibration overhead need physical measurement. Production remains default off. Metal production ICB still pending: use existing ICB owner contracts and native image parity, not a second draw owner. Prioritize native build and strict acceptance, then device-wide budget and measured calibration cadence, followed by Metal ICB. No merge to main.
