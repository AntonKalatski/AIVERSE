# SPATIUM Stage 39 — exact integer metric, cheap upsert, portable GPU dispatch cap

Stage commit `62bf41a6a0` (branch `claude/friendly-planck-91we2s`, based on main `2a0214a9fc`).

Changes:
- `engine/spatial/ExactIntegerMetric.h` (new): portable 64x64->128 multiply, 192-bit squared distance accumulator, exact signed rationals with 128-bit cross-product comparison.
- `engine/spatial/Spatial.h`: `radius`, `nearest`, `segment` no longer use `long double`. On x86 GCC/Clang it is 80-bit, on MSVC and Apple arm64 64-bit, so results differed per platform (repro: point (2^30+1, 1), radius 2^30+1 → 0 hits on x86, 1 hit with 64-bit long double). Even 80-bit misordered `nearest` near the int64 extremes. `distanceSquared` now returns `ExactSquaredDistance`. `upsert` of an existing ID keeps bucket memberships when its cell range or oversized fallback is unchanged (previously full erase+reinsert); `updateExisting` delegates to it. Bench, 20k boxes x5 small moves: 227 ms → 11.6 ms (ordered grid). Query output is unchanged (sorted/unique).
- `engine/spatial/GpuQueryTypes.h`: `kMaxGpuQueryEntries` = 65535*64-1 (was 16 Mi). Vulkan/GLES guarantee only 65535 X workgroups (Intel ANV, Mali report exactly that); `VkCompute` refused larger 1-D dispatches, so flat/temporal/candidate-mask paths fell back on those devices. `GpuMortonBvhTypes.h` static_asserts the Morton cap fits.
- `engine/spatial/GpuQuantizedBvhTypes.h`: comment only — host cook (1 guard bin, double) and GPU Morton compress (2 guard bins, float32) are both conservative but not bit-identical.
- Regression `tests/libraries/spatium_exact_metric.cpp` (CTest `spatium_exact_metric`, label SPATIUM). It fails on the previous `Spatial.h` both with native x86 long double (nearest order) and with `-mlong-double-64` (radius boundary).

Evidence (Linux x64 container, gcc, `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`, merged tree of main + this stage):
- Full CTest excluding GPU/Metal labels: 759/760 passed. Only failure `aiverse_net_tests` on IPv6 `[::1]` UDP echo — the container has no IPv6; same failure on main before this change.
- `spatium_exact_metric` also passed with clang `-Wall -Wextra -Werror -pedantic`, gcc `-mlong-double-64`, and gcc ASan+UBSan.

Not run: Mac quick gate (no Mac attached to this session), Windows/MSVC build (relies on CI), native GPU acceptance.

Remaining review findings, not implemented: OrderedSpatialGrid query allocates std::set candidates; queries over >4096 cells fall back to a full scan (long `SpatialWorld::cast`); exhaustive `nearest`; BVH min-median split without SAH; GPU traversal one thread per root/block, per-hit global atomics, merge-sort Morton keys, 32-bit candidate mask words.
