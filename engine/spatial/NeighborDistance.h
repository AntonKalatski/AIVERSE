#pragma once
#include "engine/core/simd/Simd.h"
#include <array>
#include <vector>

namespace aiverse::spatial::neighbor_detail {
using Point = std::array<int32_t,4>;
using Axes = std::array<std::vector<int32_t>,3>;
using simd::SimdBackend;

// A cheap cube rejection before the sphere test. Unsigned subtraction handles
// even the two extreme coordinates (-2^30 and +2^30). r <= 32767.
inline bool inside(const Point& a, const Point& b, uint32_t r) {
    for (int k = 0; k < 3; ++k)
        if (uint32_t(b[k]) - uint32_t(a[k]) + r > 2*r) return false;
    return true;
}

#if defined(AIVERSE_SIMD_AVX2)
AIVERSE_SIMD_TARGET_AVX2 inline unsigned cube8(const Point& q, const Axes& axes, uint32_t i, uint32_t r) {
    const auto limit = _mm256_set1_epi32(int(2*r));
    auto excess = _mm256_setzero_si256();
    for (int k = 0; k < 3; ++k) {
        const auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(axes[k].data()+i));
        const auto d = _mm256_sub_epi32(a, _mm256_set1_epi32(q[k]-int(r)));
        excess = _mm256_max_epu32(excess,d);
    }
    const auto ok = _mm256_cmpeq_epi32(limit,_mm256_max_epu32(limit,excess));
    return unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(ok)));
}
#endif

#if defined(AIVERSE_SIMD_SSE2) || defined(AIVERSE_SIMD_NEON) || defined(AIVERSE_SIMD_WASM128)
inline unsigned cube4(const Point& q, const Axes& axes, uint32_t i, uint32_t r) {
#if defined(AIVERSE_SIMD_NEON)
    auto extent = vdupq_n_u32(0);
    for (int k = 0; k < 3; ++k) {
        const auto d = vabdq_s32(vld1q_s32(axes[k].data()+i), vdupq_n_s32(q[k]));
        extent = vmaxq_u32(extent,vreinterpretq_u32_s32(d));
    }
    const uint32x4_t bits = {1,2,4,8};
    return vaddvq_u32(vandq_u32(bits,vcleq_u32(extent,vdupq_n_u32(r))));
#elif defined(AIVERSE_SIMD_SSE2)
    auto outside = _mm_setzero_si128();
    for (int k = 0; k < 3; ++k) {
        const auto a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(axes[k].data()+i));
        const auto d = _mm_sub_epi32(a, _mm_set1_epi32(q[k]-int(r)));
        // Negative d is also outside. movemask only needs the sign bits.
        outside = _mm_or_si128(outside,_mm_or_si128(d,_mm_cmpgt_epi32(d,_mm_set1_epi32(int(2*r)))));
    }
    return 15u ^ unsigned(_mm_movemask_ps(_mm_castsi128_ps(outside)));
#elif defined(AIVERSE_SIMD_WASM128)
    auto extent = wasm_i32x4_splat(0);
    for (int k = 0; k < 3; ++k) {
        const auto d = wasm_i32x4_sub(wasm_v128_load(axes[k].data()+i),wasm_i32x4_splat(q[k]));
        extent = wasm_u32x4_max(extent,wasm_i32x4_abs(d));
    }
    return wasm_i32x4_bitmask(wasm_u32x4_le(extent,wasm_i32x4_splat(int(r))));
#endif
}
#endif
} // namespace aiverse::spatial::neighbor_detail
