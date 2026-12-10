#pragma once
#include "GpuQueryTypes.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
#include <emmintrin.h>
#endif

namespace aiverse::spatial {
enum class SpatialSimdBackend { Scalar, Sse2, Neon };
inline constexpr SpatialSimdBackend spatialSimdBackend() noexcept {
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
    return SpatialSimdBackend::Neon;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
    return SpatialSimdBackend::Sse2;
#else
    return SpatialSimdBackend::Scalar;
#endif
}
// Inputs must be validated XYZ bounds. Ignore padding lane (including NaN).
// This SIMD helper accelerates a float presentation AABB test, not integer
// lockstep simulation and not yet a multi-node SoA traversal.
inline bool spatialAabbOverlap(const GpuBounds& a,const GpuBounds& b) noexcept {
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
    const auto outside=vorrq_u32(vcltq_f32(vld1q_f32(a.hi.data()),vld1q_f32(b.lo.data())),
                                vcltq_f32(vld1q_f32(b.hi.data()),vld1q_f32(a.lo.data())));
    return (vgetq_lane_u32(outside,0)|vgetq_lane_u32(outside,1)|vgetq_lane_u32(outside,2))==0;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
    const auto outside=_mm_or_ps(_mm_cmplt_ps(_mm_loadu_ps(a.hi.data()),_mm_loadu_ps(b.lo.data())),
                                 _mm_cmplt_ps(_mm_loadu_ps(b.hi.data()),_mm_loadu_ps(a.lo.data())));
    return (_mm_movemask_ps(outside)&7)==0;
#else
    for(size_t i=0;i<3;++i)
        if(a.hi[i]<b.lo[i]||b.hi[i]<a.lo[i])return false;
    return true;
#endif
}
inline bool spatialVisibleSimd(const GpuBounds& b,const GpuQueryParams& p) {
    if(!validGpuBounds(b))return true;
    if(p.info[1]==uint32_t(QueryMode::Aabb))return spatialAabbOverlap(b,p.box);
    return gpuQueryVisible(b,p);
}
} // namespace aiverse::spatial
