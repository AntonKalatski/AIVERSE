#pragma once
// AIVERSE shared SIMD layer (docs/simd.md, owner rule "SIMD path for every computational CPU loop").
//
// One place that knows which vector instruction sets a build and the running CPU have. Kernels keep a scalar
// reference next to every vector path, take a SimdBackend argument (Auto by default) and must return results
// bit for bit equal to the scalar reference on every backend:
//   - integer and fixed-point kernels: any lane order, the same wrap/truncation rules as the scalar code;
//   - float kernels: the same IEEE operations in the same order per lane, no reassociation, no FMA
//     (AIVERSE_SIMD_STRICT_FP in the body of both the scalar and the vector path), no approximate
//     reciprocal / rsqrt instructions. Float SIMD never enters the deterministic (lockstep) simulation unless it
//     is bit-identical by construction like this; integer SIMD is always allowed there.
//
// Backends:
//   Sse2    x86 baseline (every x86-64 CPU), compiled everywhere on x86;
//   Avx2    x86, compiled with a per-function target attribute and chosen at run time (CPU + OS support);
//   Neon    AArch64 baseline (Apple silicon, Android arm64-v8a);
//   Wasm128 WebAssembly SIMD128, compiled when the web build passes -msimd128 (AIVERSE_WEB_SIMD, on by default);
//   Scalar  the reference; always available.
// AIVERSE_SIMD_DISABLE (build-wide, same in every translation unit) compiles only the scalar paths.
// AIVERSE_SIMD=scalar|sse2|avx2|neon|wasm128 in the environment caps the Auto choice for the whole process (A/B
// measurements, bisecting); simdSetOverride does the same from code (benches, tests).
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#if !defined(AIVERSE_SIMD_DISABLE)
# if defined(__x86_64__) || defined(_M_X64) || ((defined(__i386__) || defined(_M_IX86)) && \
     (defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)))
#  include <emmintrin.h>
#  define AIVERSE_SIMD_SSE2 1
#  if defined(__GNUC__) || defined(__clang__) || defined(_MSC_VER)
#   include <immintrin.h>
#   define AIVERSE_SIMD_AVX2 1
#   if defined(_MSC_VER) && !defined(__clang__)
#    include <intrin.h>
#    define AIVERSE_SIMD_TARGET_AVX2
#   else
#    define AIVERSE_SIMD_TARGET_AVX2 __attribute__((target("avx2")))
#   endif
#  endif
# elif (defined(__aarch64__) && defined(__ARM_NEON)) || defined(_M_ARM64)
#  include <arm_neon.h>
#  define AIVERSE_SIMD_NEON 1
# elif defined(__wasm_simd128__)
#  include <wasm_simd128.h>
#  define AIVERSE_SIMD_WASM128 1
# endif
#endif
#if !defined(AIVERSE_SIMD_TARGET_AVX2)
# define AIVERSE_SIMD_TARGET_AVX2
#endif

#include "StrictFp.h"

namespace aiverse::simd {

enum class SimdBackend : uint8_t { Auto, Scalar, Sse2, Avx2, Neon, Wasm128 };

inline const char* simdBackendName(SimdBackend b) noexcept {
    switch (b) {
        case SimdBackend::Auto: return "auto";
        case SimdBackend::Scalar: return "scalar";
        case SimdBackend::Sse2: return "sse2";
        case SimdBackend::Avx2: return "avx2";
        case SimdBackend::Neon: return "neon";
        case SimdBackend::Wasm128: return "wasm128";
    }
    return "invalid";
}
inline bool simdParseBackend(const char* s, SimdBackend& out) noexcept {
    if (!s) return false;
    for (auto b : {SimdBackend::Auto, SimdBackend::Scalar, SimdBackend::Sse2, SimdBackend::Avx2, SimdBackend::Neon,
                   SimdBackend::Wasm128})
        if (std::strcmp(s, simdBackendName(b)) == 0) { out = b; return true; }
    return false;
}

namespace detail {
inline bool cpuHasAvx2() noexcept {
#if defined(AIVERSE_SIMD_AVX2)
# if defined(_MSC_VER) && !defined(__clang__)
    int r[4]{};
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0;
    if (!osxsave || !avx || (_xgetbv(0) & 6) != 6) return false;   // OS saves XMM and YMM state
    __cpuidex(r, 7, 0);
    return (r[1] & (1 << 5)) != 0;
# else
    return __builtin_cpu_supports("avx2");   // checks CPU and OS vector-state support
# endif
#else
    return false;
#endif
}
inline std::atomic<int>& overrideSlot() noexcept {   // -1: not read yet, else SimdBackend value
    static std::atomic<int> slot{-1};
    return slot;
}
} // namespace detail

// Compiled into this build and supported by this CPU.
inline bool simdBackendAvailable(SimdBackend b) noexcept {
    switch (b) {
        case SimdBackend::Auto: case SimdBackend::Scalar: return true;
        case SimdBackend::Sse2:
#if defined(AIVERSE_SIMD_SSE2)
            return true;
#else
            return false;
#endif
        case SimdBackend::Avx2: {
            static const bool has = detail::cpuHasAvx2();
            return has;
        }
        case SimdBackend::Neon:
#if defined(AIVERSE_SIMD_NEON)
            return true;
#else
            return false;
#endif
        case SimdBackend::Wasm128:
#if defined(AIVERSE_SIMD_WASM128)
            return true;
#else
            return false;
#endif
    }
    return false;
}

// Widest backend of this build and CPU, without the process cap.
inline SimdBackend simdWidestBackend() noexcept {
    for (auto b : {SimdBackend::Avx2, SimdBackend::Neon, SimdBackend::Wasm128, SimdBackend::Sse2})
        if (simdBackendAvailable(b)) return b;
    return SimdBackend::Scalar;
}

// Process cap for Auto: AIVERSE_SIMD from the environment (read once) or simdSetOverride. Auto = no cap.
inline SimdBackend simdOverride() noexcept {
    auto& slot = detail::overrideSlot();
    int v = slot.load(std::memory_order_relaxed);
    if (v < 0) {
        SimdBackend parsed = SimdBackend::Auto;
        if (!simdParseBackend(std::getenv("AIVERSE_SIMD"), parsed)) parsed = SimdBackend::Auto;
        int expected = -1;
        slot.compare_exchange_strong(expected, int(parsed), std::memory_order_relaxed);
        v = slot.load(std::memory_order_relaxed);
    }
    return SimdBackend(v);
}
inline void simdSetOverride(SimdBackend b) noexcept { detail::overrideSlot().store(int(b), std::memory_order_relaxed); }

// What a kernel runs: an explicit available backend as asked; an unavailable one falls back to Scalar; Auto picks
// the widest, lowered to the process cap (avx2 capped to sse2 stays on x86; a cap from another ISA means Scalar).
inline SimdBackend simdResolve(SimdBackend requested) noexcept {
    if (requested != SimdBackend::Auto)
        return simdBackendAvailable(requested) ? requested : SimdBackend::Scalar;
    const SimdBackend widest = simdWidestBackend();
    const SimdBackend cap = simdOverride();
    if (cap == SimdBackend::Auto) return widest;
    if (cap == SimdBackend::Scalar) return SimdBackend::Scalar;
    if (cap == SimdBackend::Sse2 && widest == SimdBackend::Avx2) return SimdBackend::Sse2;
    return simdBackendAvailable(cap) ? cap : SimdBackend::Scalar;
}

} // namespace aiverse::simd
