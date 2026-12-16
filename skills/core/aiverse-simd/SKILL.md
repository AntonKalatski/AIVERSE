---
name: aiverse-simd
description: Write or review a computational CPU loop with a SIMD path (SSE2, AVX2 at run time, NEON, WASM SIMD128) and a scalar reference that every backend matches bit for bit, with a parity test and before/after timings.
---
# SIMD path for a computational CPU loop

Owner rule: docs/agents/contracts/architecture-common.md, section "SIMD path for every computational CPU loop".
Background, kernel table and measurements: docs/simd.md.

1. **Find the loop.** Profile first (`perf record` on the headless runner or the area bench; PULSE for frames).
   Vectorize loops with independent per-element work or row/column-separable passes. Skip control flow, I/O, parsing
   and rare code. A hot loop that cannot be vectorized gets `SIMD: exempt — <reason>` plus the reason in the area doc.
2. **Keep the scalar reference.** The existing loop stays and defines the result. Add a `SimdBackend backend =
   SimdBackend::Auto` parameter (from `engine/core/simd/Simd.h`) and `simdResolve(backend)` at the entry.
3. **Write the vector paths** next to it, one function per backend under the layer's macros:
   `AIVERSE_SIMD_SSE2`, `AIVERSE_SIMD_AVX2` (mark every function and helper `AIVERSE_SIMD_TARGET_AVX2`; lambdas do not
   inherit the target attribute; finish the row with the SSE2 step so few elements stay scalar), `AIVERSE_SIMD_NEON`,
   `AIVERSE_SIMD_WASM128`. Tails, borders and the Scalar backend call the scalar reference.
4. **Same bits.**
   - Integers / fixed point: keep wrap, truncation toward zero (sign-magnitude shifts), saturation exactly as scalar.
   - Floats: same operations in the same order per lane; `AIVERSE_SIMD_NO_CONTRACT` before and
     `AIVERSE_SIMD_STRICT_FP` first in the body of the scalar reference and of each vector path; no fast-math, no
     `rcp`/`rsqrt` approximations, no reordered reductions; ordered compares so NaN behaves as in scalar.
   - Deterministic (lockstep) simulation: integer SIMD always, float SIMD only if bit-identical as above.
5. **Parity test** in `tests/simd/` (CTest label `SIMD`): every available backend vs `SimdBackend::Scalar` on random
   and edge input (NaN, ±inf, -0, limits, sizes 0..3×lanes+1). Run NEON with
   `aarch64-linux-gnu-g++ -static ... && qemu-aarch64 ./t` on Linux or on a Mac, WASM with
   `em++ -msimd128 ... && node t.js`. Report each backend as PASS / NOT RUN. `tools/simd/run_parity.sh` builds and runs all `tests/simd` parity tests on
   every backend this machine can reach (x86 GCC/Clang, NEON via qemu, WASM via node); add your test to its list.
6. **Measure** with `aiverse_simd_bench` (add a row for your kernel) or the area bench: scalar vs each backend, median,
   machine named. Put the numbers in the docs/simd.md kernel table and in the handoff.
7. `AIVERSE_SIMD=scalar` in the environment forces the reference path for a whole process (A/B, bisecting a desync).

Do not add another CPU-feature detection header, raise the x86 baseline (`-mavx`, `-march=native`) or write assembly.
Existing kernels: engine/spatial/SpatialSimd.h (query batch), libraries/include/aiverselib/algorithms/GridSimd.h
(grid propagate/morphology), libraries/include/aiverselib/algorithms/NoiseSimd.h (noise interpolation).
