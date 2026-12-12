// SYNAPSE (engine/neural): integer (quantized) kernels for the deterministic numeric mode.
//
// Standard ONNX quantized operators: QuantizeLinear, DequantizeLinear, QLinearMatMul, QLinearConv. Quantized tensors hold
// 8-bit values (uint8 or int8) that are stored in the float arena exactly; accumulation is int32 in a fixed order and the
// requantization is integer only: out = zp + round_half_up(acc * M / 2^n) with a 31-bit multiplier M and shift n computed
// once at plan time from the scales (IEEE double, identical on every machine). Every CPU, GPU and platform therefore
// produces the same bits; the GPU twin (GpuNeural.h, catalog neural.int_gemm and neural.quantize) is checked BitExact.
//
// QuantizeLinear multiplies by the reciprocal of the scale (one correctly rounded float multiply) and rounds half to
// even (roundEven / rint); DequantizeLinear is (q - zp) * scale, again one multiply. No division, no fused multiply-add.
#pragma once
#include "NeuralOps.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aiverse::neural {

// Real multiplier r > 0 -> (M in [2^30, 2^31), n) with r ~= M / 2^n. n is clamped to [1, 62].
struct QuantMultiplier { int32_t m = 0; int32_t n = 31; };
inline QuantMultiplier quantizeMultiplier(double r) {
    QuantMultiplier q;
    if (!(r > 0.0)) return q;
    int e = 0;
    const double f = std::frexp(r, &e);   // r = f 2^e, f in [0.5, 1)
    int64_t m = int64_t(std::llround(f * double(1ll << 31)));
    if (m == (1ll << 31)) { m /= 2; ++e; }
    int n = 31 - e;
    while (n > 62) { m >>= 1; --n; }
    while (n < 1) { m = std::min<int64_t>(m * 2, 0x7fffffff); ++n; }
    q.m = int32_t(m);
    q.n = n;
    return q;
}

// round_half_up(acc * m / 2^n), arithmetic shift (the GPU twin builds the same 64-bit value from two 32-bit halves).
inline int32_t requantize(int32_t acc, int32_t m, int32_t n) {
    const int64_t prod = int64_t(acc) * int64_t(m) + (int64_t(1) << (n - 1));
    return int32_t(prod >> n);
}

inline int32_t clampQ(int32_t v, bool isUnsigned) { return isUnsigned ? std::max(0, std::min(255, v)) : std::max(-128, std::min(127, v)); }

inline int32_t bitsI(float f) { int32_t v; std::memcpy(&v, &f, 4); return v; }
inline float fromBitsI(int32_t v) { float f; std::memcpy(&f, &v, 4); return f; }

template <class T> inline int32_t ldInt(const StepMemory<T>& m, uint32_t slot, uint32_t i) { return int32_t(m.ld(slot, i)); }
template <class T> inline int32_t ldBits(const StepMemory<T>& m, uint32_t slot, uint32_t i) {
    if constexpr (sizeof(T) == 4) return bitsI(float(m.ld(slot, i)));
    else return int32_t(m.ld(slot, i));   // constant folding never runs integer kernels
}

// Quantize: i[0] mode (0 quantize, 1 dequantize), i[1] axis length (1 = per tensor), i[2] inner, i[3] unsigned output.
// Quantize: q = clamp(roundEven(x * invScale[c]) + zp[c]); dequantize: x = float(q - zp[c]) * scale[c].
// Slots: 0 x, 1 scale (quantize: 1 / scale), 2 zero point, 7 out.
template <class T> void elemQuantize(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t c = p.i[1] > 1 ? (idx / uint32_t(p.i[2])) % uint32_t(p.i[1]) : 0u;
    const float s = float(m.ld(p.slot[1], c));
    const int32_t zp = ldInt(m, p.slot[2], c);
    if (p.i[0] == 0) {
        const float t = float(m.ld(p.slot[0], idx)) * s;
        const int32_t q = int32_t(std::nearbyint(t)) + zp;
        m.st(p.slot[7], idx, T(clampQ(q, p.i[3] != 0)));
    } else {
        const int32_t q = ldInt(m, p.slot[0], idx) - zp;
        m.st(p.slot[7], idx, T(float(q) * s));
    }
}

// QMatMul (2-D x 2-D, optional batch broadcast like MatMul): i[0] M, i[1] N, i[2] K, i[3] batch rank, i[4] a zp,
// i[5] y zp, i[6] unsigned output, i[7] per-column B (zero points / multipliers per n); i[8..13] batch shape,
// i[16..21] / i[24..29] batch strides; i[30] relu-style lower clamp (y zp) flag. Slots: 0 A, 1 B, 2 B zero points,
// 3 multipliers (int bits, per column or 1), 4 shifts (int bits), 7 out.
template <class T> void elemQMatMul(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t M = uint32_t(p.i[0]), N = uint32_t(p.i[1]), K = uint32_t(p.i[2]);
    const uint32_t n = idx % N, mm = (idx / N) % M;
    uint32_t rem = idx / (N * M), ba = 0, bb = 0;
    for (int d = p.i[3] - 1; d >= 0; --d) {
        const uint32_t s = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % s;
        rem /= s;
        ba += k * uint32_t(p.i[16 + d]);
        bb += k * uint32_t(p.i[24 + d]);
    }
    const uint32_t col = p.i[7] ? n : 0u;
    const int32_t za = p.i[4], zb = ldInt(m, p.slot[2], col);
    int32_t acc = 0;
    for (uint32_t k = 0; k < K; ++k) acc += (ldInt(m, p.slot[0], ba + mm * K + k) - za) * (ldInt(m, p.slot[1], bb + k * N + n) - zb);
    const int32_t y = requantize(acc, ldBits(m, p.slot[3], col), ldBits(m, p.slot[4], col)) + p.i[5];
    m.st(p.slot[7], idx, T(clampQ(y, p.i[6] != 0)));
}

// QConv (2-D, 1-D as H = 1): window layout as Conv (i[0..15]), i[16] has bias (int32 bits), i[17] x zp, i[18] y zp,
// i[19] unsigned output, i[20] per-channel W. Slots: 0 X, 1 W, 2 bias (int bits), 3 multipliers, 4 shifts,
// 5 W zero points, 7 out.
template <class T> void elemQConv(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int C = p.i[1], H = p.i[2], Wd = p.i[3], M = p.i[4], OH = p.i[5], OW = p.i[6], kH = p.i[7], kW = p.i[8];
    const int ow = int(idx % uint32_t(OW)), oh = int((idx / uint32_t(OW)) % uint32_t(OH));
    const int mo = int((idx / uint32_t(OW * OH)) % uint32_t(M)), n = int(idx / uint32_t(OW * OH * M));
    const int G = p.i[15], Cg = C / G, Mg = M / G, g = mo / Mg;
    const uint32_t ch = p.i[20] ? uint32_t(mo) : 0u;
    const int32_t zx = p.i[17], zw = ldInt(m, p.slot[5], ch);
    int32_t acc = p.i[16] ? ldBits(m, p.slot[2], uint32_t(mo)) : 0;
    for (int c = 0; c < Cg; ++c) {
        const int ci = g * Cg + c;
        for (int kh = 0; kh < kH; ++kh) {
            const int ih = oh * p.i[9] - p.i[11] + kh * p.i[13];
            if (ih < 0 || ih >= H) continue;
            for (int kw = 0; kw < kW; ++kw) {
                const int iw = ow * p.i[10] - p.i[12] + kw * p.i[14];
                if (iw < 0 || iw >= Wd) continue;
                acc += (ldInt(m, p.slot[0], uint32_t(((n * C + ci) * H + ih) * Wd + iw)) - zx) *
                       (ldInt(m, p.slot[1], uint32_t(((mo * Cg + c) * kH + kh) * kW + kw)) - zw);
            }
        }
    }
    const int32_t y = requantize(acc, ldBits(m, p.slot[3], ch), ldBits(m, p.slot[4], ch)) + p.i[18];
    m.st(p.slot[7], idx, T(clampQ(y, p.i[19] != 0)));
}

}  // namespace aiverse::neural
