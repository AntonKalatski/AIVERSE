#pragma once
// Per-cell step masks for 8-neighbour grid A* (docs/simd.md, docs/nav.md). Bit k of mask[c] is set when the move
// from c by (kCellDx[k], kCellDy[k]) is legal: the target is passable, cliff levels differ by at most one and only
// through a ramp (levelRule), and a diagonal also needs the four side steps of its 2x2 block (no corner cutting).
// This is exactly the canStep / stepOk test of MapGrid::flatSteps, precomputed once per grid change instead of up to
// 24 canStep calls per expanded node. Inputs are byte planes: pass and ramp hold 0 or 0xFF, level the cliff level.
// SIMD: interior cells 16 at a time (SSE2 on x86 incl. AVX2 machines, NEON, WASM SIMD128); borders and the Scalar
// backend run gridStepMaskRef. Every backend returns the same bytes (integer lanes only).
// GPU-TWIN: exempt — a cache rebuilt on small dirty rectangles around grid edits; a GPU dispatch cannot pay off.
#include "engine/core/simd/Simd.h"
#include "engine/nav/CellGridSearch.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace aiverse::nav {

struct GridStepPlanes {
    int w = 0, h = 0;
    const uint8_t* pass = nullptr;   // 0 / 0xFF
    const int8_t* level = nullptr;   // cliff level (only read with levelRule)
    const uint8_t* ramp = nullptr;   // 0 / 0xFF (only read with levelRule)
    bool levelRule = false;          // false: air bodies and heightfield maps (slopes are in `pass`)
};

// canStep(a -> b) for in-range b.
inline bool gridStepRef(const GridStepPlanes& g, int a, int b) {
    if (!g.pass[b]) return false;
    if (!g.levelRule) return true;
    const int la = g.level[a], lb = g.level[b];
    if (la == lb) return true;
    if (std::abs(la - lb) > 1) return false;
    return g.ramp[a] || g.ramp[b];
}
inline uint8_t gridStepMaskRef(const GridStepPlanes& g, int x, int y) {
    auto in = [&](int px, int py) { return px >= 0 && py >= 0 && px < g.w && py < g.h; };
    auto step = [&](int ax, int ay, int bx, int by) { return in(bx, by) && gridStepRef(g, ay * g.w + ax, by * g.w + bx); };
    uint8_t m = 0;
    for (int k = 0; k < 8; ++k) {
        const int nx = x + kCellDx[k], ny = y + kCellDy[k];
        if (!step(x, y, nx, ny)) continue;
        if (k >= 4 && (!step(x, y, nx, y) || !step(x, y, x, ny) || !step(nx, y, nx, ny) || !step(x, ny, nx, ny))) continue;
        m = uint8_t(m | (1u << k));
    }
    return m;
}

namespace step_simd_detail {
// 16 byte lanes; masks are 0 / 0xFF per lane.
#if defined(AIVERSE_SIMD_SSE2)
struct VSse2 {
    using V = __m128i;
    static V ld(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
    static void st(void* p, V v) { _mm_storeu_si128(static_cast<__m128i*>(p), v); }
    static V splat(uint8_t v) { return _mm_set1_epi8(char(v)); }
    static V band(V a, V b) { return _mm_and_si128(a, b); }
    static V bor(V a, V b) { return _mm_or_si128(a, b); }
    static V eq(V a, V b) { return _mm_cmpeq_epi8(a, b); }
    static V sub(V a, V b) { return _mm_sub_epi8(a, b); }
    static V gt(V a, V b) { return _mm_cmpgt_epi8(a, b); }   // signed
};
#endif
#if defined(AIVERSE_SIMD_NEON)
struct VNeon {
    using V = uint8x16_t;
    static V ld(const void* p) { return vld1q_u8(static_cast<const uint8_t*>(p)); }
    static void st(void* p, V v) { vst1q_u8(static_cast<uint8_t*>(p), v); }
    static V splat(uint8_t v) { return vdupq_n_u8(v); }
    static V band(V a, V b) { return vandq_u8(a, b); }
    static V bor(V a, V b) { return vorrq_u8(a, b); }
    static V eq(V a, V b) { return vceqq_u8(a, b); }
    static V sub(V a, V b) { return vsubq_u8(a, b); }
    static V gt(V a, V b) { return vcgtq_s8(vreinterpretq_s8_u8(a), vreinterpretq_s8_u8(b)); }   // signed
};
#endif
#if defined(AIVERSE_SIMD_WASM128)
struct VWasm {
    using V = v128_t;
    static V ld(const void* p) { return wasm_v128_load(p); }
    static void st(void* p, V v) { wasm_v128_store(p, v); }
    static V splat(uint8_t v) { return wasm_u8x16_splat(v); }
    static V band(V a, V b) { return wasm_v128_and(a, b); }
    static V bor(V a, V b) { return wasm_v128_or(a, b); }
    static V eq(V a, V b) { return wasm_i8x16_eq(a, b); }
    static V sub(V a, V b) { return wasm_i8x16_sub(a, b); }
    static V gt(V a, V b) { return wasm_i8x16_gt(a, b); }   // signed
};
#endif

// canStep from the 16 cells at a to the 16 cells at a+off (all in range).
template <class O>
inline typename O::V step16(const GridStepPlanes& g, int a, int off) {
    using V = typename O::V;
    const V pass = O::ld(g.pass + a + off);
    if (!g.levelRule) return pass;
    const V la = O::ld(g.level + a), lb = O::ld(g.level + a + off);
    const V one = O::splat(1);
    // |la-lb| == 1 exactly: the wrapped byte difference is 1 and the order is right (rules out a true difference of 255)
    const V near = O::bor(O::band(O::eq(O::sub(la, lb), one), O::gt(la, lb)), O::band(O::eq(O::sub(lb, la), one), O::gt(lb, la)));
    const V ramp = O::bor(O::ld(g.ramp + a), O::ld(g.ramp + a + off));
    return O::band(pass, O::bor(O::eq(la, lb), O::band(near, ramp)));
}
// Interior row segment [x0, x1) of row y (1 <= y <= h-2, 1 <= x0, x1 <= w-1). Returns the first x not written.
template <class O>
inline int maskRow(const GridStepPlanes& g, uint8_t* out, int y, int x0, int x1) {
    using V = typename O::V;
    const int w = g.w;
    int x = x0;
    for (; x + 16 <= x1; x += 16) {
        const int c = y * w + x;
        // orthogonal steps of this cell (k = 0..3: +x, -x, +y, -y)
        const V e = step16<O>(g, c, 1), wv = step16<O>(g, c, -1), s = step16<O>(g, c, w), n = step16<O>(g, c, -w);
        V m = O::bor(O::bor(O::band(e, O::splat(1)), O::band(wv, O::splat(2))),
                     O::bor(O::band(s, O::splat(4)), O::band(n, O::splat(8))));
        // diagonal k = (dx, dy): direct step, both side steps of c, and the two steps into the target
        // from the side cells (side cell by dx steps by dy, side cell by dy steps by dx).
        auto diag = [&](int dx, int dy, V sideX, V sideY, uint8_t bit) {
            const int dOff = dy * w + dx;
            V ok = O::band(step16<O>(g, c, dOff), O::band(sideX, sideY));
            ok = O::band(ok, step16<O>(g, c + dx, dy * w));   // (c+dx) -> target
            ok = O::band(ok, step16<O>(g, c + dy * w, dx));   // (c+dy) -> target
            m = O::bor(m, O::band(ok, O::splat(bit)));
        };
        diag(+1, +1, e, s, 16);
        diag(+1, -1, e, n, 32);
        diag(-1, +1, wv, s, 64);
        diag(-1, -1, wv, n, 128);
        O::st(out + c, m);
    }
    return x;
}
} // namespace step_simd_detail

// Masks for the cells of the inclusive rectangle [x0..x1] x [y0..y1] (clipped to the grid).
inline void gridStepMasks(const GridStepPlanes& g, uint8_t* out, int x0, int y0, int x1, int y1,
                          aiverse::simd::SimdBackend backend = aiverse::simd::SimdBackend::Auto) {
    using aiverse::simd::SimdBackend;
    x0 = std::max(0, x0); y0 = std::max(0, y0); x1 = std::min(g.w - 1, x1); y1 = std::min(g.h - 1, y1);
    if (x0 > x1 || y0 > y1) return;
    const SimdBackend be = aiverse::simd::simdResolve(backend);
    for (int y = y0; y <= y1; ++y) {
        int x = x0;
        if (y > 0 && y < g.h - 1 && be != SimdBackend::Scalar) {
            for (; x <= x1 && x < 1; ++x) out[y * g.w + x] = gridStepMaskRef(g, x, y);
            const int end = std::min(x1 + 1, g.w - 1);
            switch (be) {
#if defined(AIVERSE_SIMD_SSE2)
                case SimdBackend::Avx2:   // 16 byte lanes are enough here; the SSE2 rows serve AVX2 machines
                case SimdBackend::Sse2: x = step_simd_detail::maskRow<step_simd_detail::VSse2>(g, out, y, x, end); break;
#endif
#if defined(AIVERSE_SIMD_NEON)
                case SimdBackend::Neon: x = step_simd_detail::maskRow<step_simd_detail::VNeon>(g, out, y, x, end); break;
#endif
#if defined(AIVERSE_SIMD_WASM128)
                case SimdBackend::Wasm128: x = step_simd_detail::maskRow<step_simd_detail::VWasm>(g, out, y, x, end); break;
#endif
                default: break;
            }
        }
        for (; x <= x1; ++x) out[y * g.w + x] = gridStepMaskRef(g, x, y);
    }
}

} // namespace aiverse::nav
