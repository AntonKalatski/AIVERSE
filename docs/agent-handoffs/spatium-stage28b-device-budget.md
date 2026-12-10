# SPATIUM Stage 28B — shared device background admission

Task #341. Branch feature/aiv341_spatium. Previous handoff 21fc396f.

## Delivered
- `engine/gfx/GpuBackgroundWorkBudget.h` (e6188ba4): generic owner-thread logical compute admission, no scene or genre dependencies. Fixed eight-frame minimum gap, 16 attempts per 128-frame window, 65,536 logical work and 512 KiB requested readback per attempt; last reserved fence must be completed before another reservation. Invalid/rollback/busy/cadence/exhaustion counters. Reservations persist through failure or scene destruction.
- `engine/gfx/Gfx.h` (a48bebfb): one ledger per Device, explicit accessor, no process-global registry. Different devices retain independent budgets.
- `StrataSpatialBatchCalibration.h` (f3418782): automatic trials propose local reservation, charge shared device using exact ABI sizes and bounded node/root work, then commit local reservation. Device refusal does not consume local attempt quota. Failed encode after acceptance retains both charges. Explicit manual calibration remains separate.
- `GeometryScene.h/.cpp` (1b472b8e, 68f15eb4): independent `strataSpatialAutoDeviceDenied` counter and `DeviceBudgetDenied` result. Existing default-off and production acceptance gates unchanged.
- `tests/libraries/spatium_device_background_budget.cpp` (0dce7cc4), CMake registration (faf26666): two clients sharing one ledger, second independent device, in-flight fence, rollback, oversize and cadence checks. Native strict calibration fixture (6f3776e6) now adds competing owner on same device, requires rejection before second trial and verifies exactly two global reservations. Authored, not executed.
- Manifest/policy, docs and skills updated (761f9780, 0eb4b809, d3a42700, 3ff480d2, 2f813e0b).

## Actual verification
- Copied two exact GitHub source blobs into /tmp/spatium28b; `git hash-object` matched GpuBackgroundWorkBudget.h 39eb4d0c4514b4baae8897605dd6593e3745a974 and spatium_device_background_budget.cpp 26fa0616b9dc7f12dcab42d817522cce250be865.
- GCC and Clang `-std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I.` builds and runs PASS. Clang `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I.` PASS; no sanitizer reports. 3/3 isolated CPU runs.
- Actual `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium` exited 128, DNS could not resolve github.com. No full checkout, native CMake/CTest, RHI compile, GPU acceptance, image parity or measured speedup. Catalog generate/check/list not run.

## Limits and next
Shared automatic admission bounds GPU submissions, not delayed callback storage, device allocations or actual GPU milliseconds. Manual explicit benchmark calls are not subject to this automatic budget. First eligible owner wins; no fair scheduling or cross-scene calibration memory limit. Production remains default off. Metal production ICB was not implemented in this stage. Next prioritize native compilation and acceptance, then inspect existing ICB owner contracts for guarded spatial integration and native image parity. No merge to main.
