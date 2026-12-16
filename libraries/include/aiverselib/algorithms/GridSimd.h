#pragma once
// SIMD row kernels for the exact integer grid algorithms (docs/simd.md). Every function here has a scalar
// reference in Grid.h / GridFields.h and returns the same bits on every backend: integer lanes, no rounding.
// Callers pass interior rows only (1 <= y <= h-2) and an interior column range; borders stay on the scalar path.
#include "engine/core/simd/Simd.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aiverse::lib::grid_simd {
using aiverse::simd::SimdBackend;

// ---------------------------------------------------------------------------------------------------------------
// gridPropagate interior row: b[x] = passable[x] ? max(a[x], satsub(max over neighbours, loss)) : a[x]
// for x in [x0, x1). `a` points at the row start, w is the row pitch. Returns the first x not processed.
// max(satsub(n_i)) == satsub(max(n_i)) because satsub is monotone, so this equals the per-neighbour scalar loop.
// ---------------------------------------------------------------------------------------------------------------
#if defined(AIVERSE_SIMD_SSE2)
inline __m128i maxU32Sse2(__m128i a, __m128i b) {
    const __m128i bias = _mm_set1_epi32(int32_t(0x80000000u));
    const __m128i gt = _mm_cmpgt_epi32(_mm_xor_si128(a, bias), _mm_xor_si128(b, bias));
    return _mm_or_si128(_mm_and_si128(gt, a), _mm_andnot_si128(gt, b));
}
inline __m128i passMaskSse2(const uint8_t* p) {   // 4 bytes -> 4 x (0 or ~0)
    int32_t raw;
    std::memcpy(&raw, p, 4);
    const __m128i z = _mm_setzero_si128();
    const __m128i w = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(raw), z), z);
    return _mm_xor_si128(_mm_cmpeq_epi32(w, z), _mm_set1_epi32(-1));
}
inline size_t propagateRowSse2(const uint32_t* a, uint32_t* b, const uint8_t* pass, size_t w, size_t x0, size_t x1,
                               uint32_t loss, bool eight) {
    const __m128i vloss = _mm_set1_epi32(int32_t(loss));
    auto ld = [](const uint32_t* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
    size_t x = x0;
    for (; x + 4 <= x1; x += 4) {
        const uint32_t* c = a + x;
        __m128i m = maxU32Sse2(maxU32Sse2(ld(c - 1), ld(c + 1)), maxU32Sse2(ld(c - w), ld(c + w)));
        if (eight) m = maxU32Sse2(m, maxU32Sse2(maxU32Sse2(ld(c - w - 1), ld(c - w + 1)), maxU32Sse2(ld(c + w - 1), ld(c + w + 1))));
        const __m128i self = ld(c);
        const __m128i r = maxU32Sse2(self, _mm_sub_epi32(maxU32Sse2(m, vloss), vloss));
        const __m128i keep = passMaskSse2(pass + x);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(b + x), _mm_or_si128(_mm_and_si128(keep, r), _mm_andnot_si128(keep, self)));
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_AVX2)
AIVERSE_SIMD_TARGET_AVX2 inline __m256i ldAvx(const uint32_t* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)); }
AIVERSE_SIMD_TARGET_AVX2 inline size_t propagateRowAvx2(const uint32_t* a, uint32_t* b, const uint8_t* pass, size_t w,
                                                        size_t x0, size_t x1, uint32_t loss, bool eight) {
    const __m256i vloss = _mm256_set1_epi32(int32_t(loss));
    size_t x = x0;
    for (; x + 8 <= x1; x += 8) {
        const uint32_t* c = a + x;
        __m256i m = _mm256_max_epu32(_mm256_max_epu32(ldAvx(c - 1), ldAvx(c + 1)), _mm256_max_epu32(ldAvx(c - w), ldAvx(c + w)));
        if (eight)
            m = _mm256_max_epu32(m, _mm256_max_epu32(_mm256_max_epu32(ldAvx(c - w - 1), ldAvx(c - w + 1)),
                                                     _mm256_max_epu32(ldAvx(c + w - 1), ldAvx(c + w + 1))));
        const __m256i self = ldAvx(c);
        const __m256i r = _mm256_max_epu32(self, _mm256_sub_epi32(_mm256_max_epu32(m, vloss), vloss));
        const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(pass + x));
        const __m256i keep = _mm256_xor_si256(_mm256_cmpeq_epi32(_mm256_cvtepu8_epi32(raw), _mm256_setzero_si256()),
                                              _mm256_set1_epi32(-1));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(b + x), _mm256_blendv_epi8(self, r, keep));
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_NEON)
inline size_t propagateRowNeon(const uint32_t* a, uint32_t* b, const uint8_t* pass, size_t w, size_t x0, size_t x1,
                               uint32_t loss, bool eight) {
    size_t x = x0;
    for (; x + 4 <= x1; x += 4) {
        const uint32_t* c = a + x;
        uint32x4_t m = vmaxq_u32(vmaxq_u32(vld1q_u32(c - 1), vld1q_u32(c + 1)), vmaxq_u32(vld1q_u32(c - w), vld1q_u32(c + w)));
        if (eight)
            m = vmaxq_u32(m, vmaxq_u32(vmaxq_u32(vld1q_u32(c - w - 1), vld1q_u32(c - w + 1)),
                                       vmaxq_u32(vld1q_u32(c + w - 1), vld1q_u32(c + w + 1))));
        const uint32x4_t self = vld1q_u32(c);
        const uint32x4_t r = vmaxq_u32(self, vqsubq_u32(m, vdupq_n_u32(loss)));
        uint32_t raw;
        std::memcpy(&raw, pass + x, 4);
        const uint32x4_t keep = vtstq_u32(vmovl_u16(vget_low_u16(vmovl_u8(vcreate_u8(raw)))), vdupq_n_u32(0xffu));
        vst1q_u32(b + x, vbslq_u32(keep, r, self));
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_WASM128)
inline size_t propagateRowWasm(const uint32_t* a, uint32_t* b, const uint8_t* pass, size_t w, size_t x0, size_t x1,
                               uint32_t loss, bool eight) {
    const v128_t vloss = wasm_u32x4_splat(loss);
    size_t x = x0;
    for (; x + 4 <= x1; x += 4) {
        const uint32_t* c = a + x;
        v128_t m = wasm_u32x4_max(wasm_u32x4_max(wasm_v128_load(c - 1), wasm_v128_load(c + 1)),
                                  wasm_u32x4_max(wasm_v128_load(c - w), wasm_v128_load(c + w)));
        if (eight)
            m = wasm_u32x4_max(m, wasm_u32x4_max(wasm_u32x4_max(wasm_v128_load(c - w - 1), wasm_v128_load(c - w + 1)),
                                                 wasm_u32x4_max(wasm_v128_load(c + w - 1), wasm_v128_load(c + w + 1))));
        const v128_t self = wasm_v128_load(c);
        const v128_t r = wasm_u32x4_max(self, wasm_i32x4_sub(wasm_u32x4_max(m, vloss), vloss));
        const v128_t keep = wasm_v128_not(wasm_i32x4_eq(wasm_u32x4_extend_low_u16x8(wasm_u16x8_extend_low_u8x16(wasm_v128_load32_zero(pass + x))),
                                                        wasm_i32x4_splat(0)));
        wasm_v128_store(b + x, wasm_v128_bitselect(r, self, keep));
    }
    return x;
}
#endif
inline size_t propagateRow(SimdBackend be, const uint32_t* a, uint32_t* b, const uint8_t* pass, size_t w, size_t x0,
                           size_t x1, uint32_t loss, bool eight) {
    switch (be) {
#if defined(AIVERSE_SIMD_AVX2)
        case SimdBackend::Avx2:   // the SSE2 step finishes the row so fewer than 4 cells stay scalar
            return propagateRowSse2(a, b, pass, w, propagateRowAvx2(a, b, pass, w, x0, x1, loss, eight), x1, loss, eight);
#endif
#if defined(AIVERSE_SIMD_SSE2)
        case SimdBackend::Sse2: return propagateRowSse2(a, b, pass, w, x0, x1, loss, eight);
#endif
#if defined(AIVERSE_SIMD_NEON)
        case SimdBackend::Neon: return propagateRowNeon(a, b, pass, w, x0, x1, loss, eight);
#endif
#if defined(AIVERSE_SIMD_WASM128)
        case SimdBackend::Wasm128: return propagateRowWasm(a, b, pass, w, x0, x1, loss, eight);
#endif
        default: return x0;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// gridMorphology interior row over 0/1 bytes: dilate b = a | OR(neighbours), erode b = a & AND(neighbours).
// ---------------------------------------------------------------------------------------------------------------
#if defined(AIVERSE_SIMD_SSE2)
inline size_t morphRowSse2(const uint8_t* a, uint8_t* b, size_t w, size_t x0, size_t x1, bool dilate, bool eight) {
    auto ld = [](const uint8_t* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
    size_t x = x0;
    for (; x + 16 <= x1; x += 16) {
        const uint8_t* c = a + x;
        __m128i r;
        if (dilate) {
            r = _mm_or_si128(_mm_or_si128(ld(c), ld(c - 1)), _mm_or_si128(ld(c + 1), _mm_or_si128(ld(c - w), ld(c + w))));
            if (eight) r = _mm_or_si128(r, _mm_or_si128(_mm_or_si128(ld(c - w - 1), ld(c - w + 1)), _mm_or_si128(ld(c + w - 1), ld(c + w + 1))));
        } else {
            r = _mm_and_si128(_mm_and_si128(ld(c), ld(c - 1)), _mm_and_si128(ld(c + 1), _mm_and_si128(ld(c - w), ld(c + w))));
            if (eight) r = _mm_and_si128(r, _mm_and_si128(_mm_and_si128(ld(c - w - 1), ld(c - w + 1)), _mm_and_si128(ld(c + w - 1), ld(c + w + 1))));
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(b + x), r);
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_AVX2)
AIVERSE_SIMD_TARGET_AVX2 inline __m256i ldAvx8(const uint8_t* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)); }
AIVERSE_SIMD_TARGET_AVX2 inline size_t morphRowAvx2(const uint8_t* a, uint8_t* b, size_t w, size_t x0, size_t x1, bool dilate, bool eight) {
    size_t x = x0;
    for (; x + 32 <= x1; x += 32) {
        const uint8_t* c = a + x;
        __m256i r;
        if (dilate) {
            r = _mm256_or_si256(_mm256_or_si256(ldAvx8(c), ldAvx8(c - 1)), _mm256_or_si256(ldAvx8(c + 1), _mm256_or_si256(ldAvx8(c - w), ldAvx8(c + w))));
            if (eight) r = _mm256_or_si256(r, _mm256_or_si256(_mm256_or_si256(ldAvx8(c - w - 1), ldAvx8(c - w + 1)), _mm256_or_si256(ldAvx8(c + w - 1), ldAvx8(c + w + 1))));
        } else {
            r = _mm256_and_si256(_mm256_and_si256(ldAvx8(c), ldAvx8(c - 1)), _mm256_and_si256(ldAvx8(c + 1), _mm256_and_si256(ldAvx8(c - w), ldAvx8(c + w))));
            if (eight) r = _mm256_and_si256(r, _mm256_and_si256(_mm256_and_si256(ldAvx8(c - w - 1), ldAvx8(c - w + 1)), _mm256_and_si256(ldAvx8(c + w - 1), ldAvx8(c + w + 1))));
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(b + x), r);
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_NEON)
inline size_t morphRowNeon(const uint8_t* a, uint8_t* b, size_t w, size_t x0, size_t x1, bool dilate, bool eight) {
    size_t x = x0;
    for (; x + 16 <= x1; x += 16) {
        const uint8_t* c = a + x;
        uint8x16_t r;
        if (dilate) {
            r = vorrq_u8(vorrq_u8(vld1q_u8(c), vld1q_u8(c - 1)), vorrq_u8(vld1q_u8(c + 1), vorrq_u8(vld1q_u8(c - w), vld1q_u8(c + w))));
            if (eight) r = vorrq_u8(r, vorrq_u8(vorrq_u8(vld1q_u8(c - w - 1), vld1q_u8(c - w + 1)), vorrq_u8(vld1q_u8(c + w - 1), vld1q_u8(c + w + 1))));
        } else {
            r = vandq_u8(vandq_u8(vld1q_u8(c), vld1q_u8(c - 1)), vandq_u8(vld1q_u8(c + 1), vandq_u8(vld1q_u8(c - w), vld1q_u8(c + w))));
            if (eight) r = vandq_u8(r, vandq_u8(vandq_u8(vld1q_u8(c - w - 1), vld1q_u8(c - w + 1)), vandq_u8(vld1q_u8(c + w - 1), vld1q_u8(c + w + 1))));
        }
        vst1q_u8(b + x, r);
    }
    return x;
}
#endif
#if defined(AIVERSE_SIMD_WASM128)
inline size_t morphRowWasm(const uint8_t* a, uint8_t* b, size_t w, size_t x0, size_t x1, bool dilate, bool eight) {
    size_t x = x0;
    for (; x + 16 <= x1; x += 16) {
        const uint8_t* c = a + x;
        v128_t r;
        if (dilate) {
            r = wasm_v128_or(wasm_v128_or(wasm_v128_load(c), wasm_v128_load(c - 1)), wasm_v128_or(wasm_v128_load(c + 1), wasm_v128_or(wasm_v128_load(c - w), wasm_v128_load(c + w))));
            if (eight) r = wasm_v128_or(r, wasm_v128_or(wasm_v128_or(wasm_v128_load(c - w - 1), wasm_v128_load(c - w + 1)), wasm_v128_or(wasm_v128_load(c + w - 1), wasm_v128_load(c + w + 1))));
        } else {
            r = wasm_v128_and(wasm_v128_and(wasm_v128_load(c), wasm_v128_load(c - 1)), wasm_v128_and(wasm_v128_load(c + 1), wasm_v128_and(wasm_v128_load(c - w), wasm_v128_load(c + w))));
            if (eight) r = wasm_v128_and(r, wasm_v128_and(wasm_v128_and(wasm_v128_load(c - w - 1), wasm_v128_load(c - w + 1)), wasm_v128_and(wasm_v128_load(c + w - 1), wasm_v128_load(c + w + 1))));
        }
        wasm_v128_store(b + x, r);
    }
    return x;
}
#endif
inline size_t morphRow(SimdBackend be, const uint8_t* a, uint8_t* b, size_t w, size_t x0, size_t x1, bool dilate, bool eight) {
    switch (be) {
#if defined(AIVERSE_SIMD_AVX2)
        case SimdBackend::Avx2:   // the SSE2 step finishes the row so fewer than 16 cells stay scalar
            return morphRowSse2(a, b, w, morphRowAvx2(a, b, w, x0, x1, dilate, eight), x1, dilate, eight);
#endif
#if defined(AIVERSE_SIMD_SSE2)
        case SimdBackend::Sse2: return morphRowSse2(a, b, w, x0, x1, dilate, eight);
#endif
#if defined(AIVERSE_SIMD_NEON)
        case SimdBackend::Neon: return morphRowNeon(a, b, w, x0, x1, dilate, eight);
#endif
#if defined(AIVERSE_SIMD_WASM128)
        case SimdBackend::Wasm128: return morphRowWasm(a, b, w, x0, x1, dilate, eight);
#endif
        default: return x0;
    }
}
} // namespace aiverse::lib::grid_simd
