# SPATIUM — stage 10 adaptive performance router
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: ad7a07b86d992a9733677effb1a15d45cea82804.
Code and test tip: b8dfb7b0593b1422d8b286025abcd05322fbd36d.
Code, tests, skills and manifest tip before this handoff: 1652c0acf3fe81d5b7b578e132e8ca730a6f9321.

## Implemented
- engine/spatial/SpatialPerformanceRouter.h: backend-neutral CPU/GPU planning with integer AABB versus float AABB/frustum semantic separation, exact workload/profile keys, bounded 128-profile EWMA calibration, completed physical GPU versus CPU wall measurement admission, invalid/stale sample rejection, stale-gap reset. No interpolation across devices, distributions, query counts, changed counts, rebuild or input/output residency. Producer certifies nonoverlapping critical-path phase costs and conservative one-time transition cost.
- chooseSpatialRoute: supported/parity/transfer gates, caller-certified peak CPU/GPU memory and logical work budgets, explicit CPU fallback, authoritative integer CPU pinning, minimum comparative samples, dwell and improvement hysteresis, switching-cost amortization. Defaults GPU disabled, 3 samples, 15% minimum gain, 30 ticks dwell, 60 batches horizon, 600 ticks sample age. Stale or missing GPU evidence cannot retain a GPU route. Safe route unavailable returns refusal.
- Pure planner; caller owns measurements, resource admission, backend preparation and successful publication. No live telemetry producer, actual engine dispatch integration, GPU timing calibration or deterministic gameplay changes. Profile pointers borrowed until mutation; owner-thread access expected. Software GPU timings are rejected for automatic GPU routing.
- tests/libraries/spatium_performance_router.cpp: exact policy fixture; synthetic completed-physical-GPU-labeled test data only (not real hardware samples). Covers no calibration, stale evidence, epoch/workload separation, semantic mismatch, unsupported transfer, budgets, duplicate candidates, hysteresis/dwell, deterministic pinning, bounded storage.
- tests/libraries/spatium_performance_bench.cpp: opt-in real CPU timing fixture using existing SIMD flat float predicate and compact BVH8 CPU traversal. Two layouts (uniform and clustered), 1024/16384/65536 bounds, 32 AABB queries per batch, one warmup and five measured runs. Complete output vectors compared against scalar flat oracle after each batch. Records measured profiles and runs planner without finite memory/work budgets; unknown peak sizes represented by UINT64_MAX, not inferred from logical payload. CPU timing includes result generation; no recurring build/update in these static workloads. Reports medians (planner uses EWMA) and one-time compact build cost.
- tests/libraries/CMakeLists.txt: aiverse_spatium_router_tests / spatium_performance_router and opt-in aiverse_spatium_performance_bench target. Spatial skills, feature manifest and API policy updated. No existing engine consumers migrated.

## Actual verification
Full checkout unavailable (git ls-remote failed DNS). Reconstructed exact new sources and used existing isolated dependency copies. git hash-object verified:
- SpatialPerformanceRouter.h dc158ea7a49cd36538fc9721484a4278f4a18ef1
- spatium_performance_router.cpp 3fd1f9752d87ecbf24e25e2b5fc55ad968097cdd
- spatium_performance_bench.cpp 2b448d014301f5284cba4308f8b3ff473cc55cfd
- GpuQuantizedBvhTypes.h 48284487dece420e4e3712e9410a7aa337ca1bb8
- GpuWideBvhTypes.h 59052fe135ed603c8892246d6e7413bcdd27f198
- GpuGridTypes.h dbaf4dc5ebebf3eca79d2265529e9685d7bf9228
- GpuQueryTypes.h f9d9386c3a8efe6245c820eedc16ef59cc554808
- SpatialSimd.h 0e91dc527adf412b18fb75281bc11fd11da7726c

Ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. on each new fixture, then executed all four binaries. All returned 0. Clang -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer on policy test also PASS, no sanitizer report.

Actual isolated x86_64 AMD EPYC 9V74 CPU benchmark, median microseconds per 32-query batch and cold build:

|Count|Layout|GCC flat|GCC compact|GCC build|Clang flat|Clang compact|Clang build|
|---:|---|---:|---:|---:|---:|---:|---:|
|1024|uniform|115.631|30.435|245.444|107.209|28.783|230.622|
|1024|clustered|117.885|18.838|164.724|108.902|18.147|155.661|
|16384|uniform|1936.26|204.543|6006.4|1799.43|230.762|6088.14|
|16384|clustered|1950.52|36.043|1510.37|1953.87|38.056|1356.24|
|65536|uniform|7651.11|653.839|31448|7546.89|688.109|38767|
|65536|clustered|7671.8|72.768|5542.98|7565.64|89.593|5086.95|

Both compilers selected compact for all six static workloads with 60-batch horizon, no finite memory/work caps. Exact parity for all 1152 query comparisons per backend and compiler. Logical compact node/entry payload (65536 uniform): 2404480/3145728 bytes, not peak memory. Timing is single-threaded isolated CPU presentation only; scene distribution, query size and residency matter. Do not extrapolate to dynamic workloads, integer ECS, Apple M3 Ultra or GPU.

NOT RUN: full CTest, native AIVERSE RHI Metal/Vulkan/GLES, physical GPU timings, real transfer/sync telemetry, NEON, full catalog/layer/feature checks and Mac quick gate. No main merge.

## Next
1. Establish canonical engine-owned generic CPU spatial primitives before migration. Inventory exact first-party query call sites and semantic contracts, coordinate existing feature owners, add typed adapters and parity gates. Start with low-risk read-only consumers; migrate authoritative ECS only under deterministic replay gates. Do not create engine-to-library includes or duplicate owners.
2. Wire actual resource owners and completed CPU/GPU telemetry into measured route planner. Add dynamic and multi-camera benchmark matrix, transfer and synchronization measurements, explicit resource-lease publication and fallback on refusal. GPU remains opt-in until native acceptance and real calibration.
3. Consolidate common Morton/sort kernels with LUMA and other existing consumers; extend query kinds and backend optimizations as migration requires. Preserve hardware RT as an appropriate backend. Remove redundant implementations only after verified parity and full acceptance.
