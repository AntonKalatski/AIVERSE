// SYNAPSE (engine/neural): CPU reference of every float neural-network kernel.
//
// Every kernel is written as "compute one output element from its index", so the GPU twin (GpuNeural.h) runs the same
// formula with one thread per element and the CPU reference is a loop over the same function. Reductions inside one
// element (dot products, pooling windows, row statistics) run in a fixed sequential order on both sides; the check is
// Tolerance (float32, see docs/neural.md for the thresholds).
//
// A step reads and writes two flat float memories: W (constants: weights, folded tensors) and A (activations and
// scratch). StepParams::slot[k] is the element offset of operand k; bit kSlotConst set means the operand lives in W.
// The kernels are templates over the scalar so the planner can fold constant subgraphs (shape arithmetic) in double.
//
// GPU-TWIN catalog ids: neural.gemm (MatMul), neural.conv (Conv, ConvTranspose), neural.pointwise (Pointwise),
// neural.reduce (Pool, RowStats, RowApply, Reduce, CumSum), neural.layout (Copy, Gather, Pad, Resize, GatherElements,
// GatherND, ScatterND, NonZero), neural.recurrent (LstmStep, GruStep), neural.pointwise also covers Random.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace aiverse::neural {

inline constexpr int kMaxRank = 8;
inline constexpr uint32_t kSlotConst = 0x80000000u;

enum class Kernel : uint32_t {
    None = 0,
    Pointwise,      // up to 3 broadcast inputs -> out
    MatMul,         // batched (A x B) * alpha + beta * C, optional post activation
    Conv,           // 2D (1D as H = 1) grouped / dilated convolution, optional post activation
    ConvTranspose,  // 2D (1D as H = 1) transposed convolution
    Pool,           // max / average pooling
    RowStats,       // per row: softmax (max, sum) or normalization (mean, inverse std) into scratch
    RowApply,       // per element: apply row statistics (softmax, log softmax, layer / instance norm)
    Reduce,         // reduce over a set of axes (sum, mean, max, min, prod, sum of squares, L1, L2, argmax, argmin)
    Copy,           // strided region copy (transpose, slice, concat part, expand, depth to space)
    Gather,         // gather along an axis with an index tensor
    Pad,            // constant / reflect / edge padding
    Resize,         // nearest / linear resize of the last two axes
    LstmStep,       // one time step of one LSTM direction
    GruStep,        // one time step of one GRU direction
    Quantize,       // QuantizeLinear / DequantizeLinear (NeuralQuant.h, bit-exact)
    QMatMul,        // QLinearMatMul: int8 / uint8 x int8 / uint8 -> int32, integer requantization (bit-exact)
    QConv,          // QLinearConv (bit-exact)
    GatherElements, // gather with a per-element index along one axis
    GatherND,       // gather index tuples (batch dims, inner block)
    ScatterND,      // data with index-tuple updates (none / add / mul / max / min), per output element
    CumSum,         // inclusive / exclusive, forward / reverse prefix sum along one axis
    NonZero,        // coordinates of the non-zero elements, [rank, count]
    Random,         // counter-based normal / uniform numbers (seed, element index)
    Count
};

enum class PwOp : int32_t {
    Identity = 0, Add, Sub, Mul, Div, DivInt, Pow, Max, Min, PRelu, Equal, Less, Greater, LessOrEqual, GreaterOrEqual,
    And, Or, Mod, Where, MulAdd,
    // unary
    Relu, LeakyRelu, Sigmoid, Tanh, Gelu, GeluTanh, Elu, Selu, HardSigmoid, HardSwish, Clip, Sqrt, Exp, Log, Neg, Abs,
    Reciprocal, Erf, Softplus, Not, Floor, Ceil, Round, Trunc, Sin, Cos, Sign, Mish, Softsign, Atan,
    Count
};

inline constexpr bool pwUnary(PwOp op) { return op >= PwOp::Relu || op == PwOp::Identity; }

// Fixed-size parameter block shared with the GPU twin (uploaded as one uniform / push block per dispatch).
struct alignas(16) StepParams {
    uint32_t count = 0;                // output elements (threads)
    uint32_t kernel = 0;               // Kernel
    uint32_t pad0 = 0, pad1 = 0;
    std::array<uint32_t, 8> slot{};    // operand offsets (| kSlotConst for W)
    std::array<int32_t, 64> i{};       // kernel-specific integers
    std::array<float, 8> f{};          // kernel-specific floats
};
static_assert(sizeof(StepParams) == 16 + 32 + 256 + 32);

// ---- scalar helpers (same formulas as the GPU twin) -------------------------------------------------------------

// Abramowitz-Stegun 7.1.26, max abs error 1.5e-7.
template <class T> inline T erfApprox(T x) {
    const T s = x < T(0) ? T(-1) : T(1);
    const T a = std::fabs(x);
    const T t = T(1) / (T(1) + T(0.3275911) * a);
    const T y = T(1) - (((((T(1.061405429) * t - T(1.453152027)) * t) + T(1.421413741)) * t - T(0.284496736)) * t + T(0.254829592)) * t * std::exp(-a * a);
    return s * y;
}

template <class T> inline T sigmoidOf(T x) { return T(1) / (T(1) + std::exp(-x)); }
template <class T> inline T softplusOf(T x) { return x > T(20) ? x : std::log(T(1) + std::exp(x)); }

template <class T> inline T powOf(T a, T b) {
    if (a >= T(0)) return std::pow(a, b);
    const T r = std::round(b);
    if (r != b) return std::numeric_limits<T>::quiet_NaN();
    const T m = std::pow(-a, b);
    return std::fmod(std::fabs(r), T(2)) == T(1) ? -m : m;
}

template <class T> inline T roundEven(T x) {
    const T r = std::floor(x + T(0.5));
    if (r - x == T(0.5) && std::fmod(r, T(2)) != T(0)) return r - T(1);   // tie at .5: pick even
    return r;
}

template <class T> inline T pwApply(PwOp op, T a, T b, T c, T alpha, T beta) {
    switch (op) {
    case PwOp::Identity: return a;
    case PwOp::Add: return a + b;
    case PwOp::Sub: return a - b;
    case PwOp::Mul: return a * b;
    case PwOp::Div: return a / b;
    case PwOp::DivInt: return b == T(0) ? T(0) : std::trunc(a / b);
    case PwOp::Pow: return powOf(a, b);
    case PwOp::Max: return a > b ? a : b;
    case PwOp::Min: return a < b ? a : b;
    case PwOp::PRelu: return a < T(0) ? a * b : a;
    case PwOp::Equal: return a == b ? T(1) : T(0);
    case PwOp::Less: return a < b ? T(1) : T(0);
    case PwOp::Greater: return a > b ? T(1) : T(0);
    case PwOp::LessOrEqual: return a <= b ? T(1) : T(0);
    case PwOp::GreaterOrEqual: return a >= b ? T(1) : T(0);
    case PwOp::And: return (a != T(0) && b != T(0)) ? T(1) : T(0);
    case PwOp::Or: return (a != T(0) || b != T(0)) ? T(1) : T(0);
    case PwOp::Mod: {   // fmod = 0 (sign of dividend) / 1 (python style, sign of divisor) in alpha
        if (b == T(0)) return T(0);
        const T m = std::fmod(a, b);
        if (alpha != T(0)) return m;
        return (m != T(0) && ((m < T(0)) != (b < T(0)))) ? m + b : m;
    }
    case PwOp::Where: return a != T(0) ? b : c;
    case PwOp::MulAdd: return a * b + c;
    case PwOp::Relu: return a > T(0) ? a : T(0);
    case PwOp::LeakyRelu: return a < T(0) ? a * alpha : a;
    case PwOp::Sigmoid: return sigmoidOf(a);
    case PwOp::Tanh: return std::tanh(a);
    case PwOp::Gelu: return T(0.5) * a * (T(1) + erfApprox(a * T(0.70710678118654752)));
    case PwOp::GeluTanh: return T(0.5) * a * (T(1) + std::tanh(T(0.79788456080286536) * (a + T(0.044715) * a * a * a)));
    case PwOp::Elu: return a < T(0) ? alpha * (std::exp(a) - T(1)) : a;
    case PwOp::Selu: return a <= T(0) ? beta * (alpha * std::exp(a) - alpha) : beta * a;
    case PwOp::HardSigmoid: return std::max(T(0), std::min(T(1), alpha * a + beta));
    case PwOp::HardSwish: return a * std::max(T(0), std::min(T(1), a / T(6) + T(0.5)));
    case PwOp::Clip: return std::max(alpha, std::min(beta, a));
    case PwOp::Sqrt: return std::sqrt(a);
    case PwOp::Exp: return std::exp(a);
    case PwOp::Log: return std::log(a);
    case PwOp::Neg: return -a;
    case PwOp::Abs: return std::fabs(a);
    case PwOp::Reciprocal: return T(1) / a;
    case PwOp::Erf: return erfApprox(a);
    case PwOp::Softplus: return softplusOf(a);
    case PwOp::Not: return a == T(0) ? T(1) : T(0);
    case PwOp::Floor: return std::floor(a);
    case PwOp::Ceil: return std::ceil(a);
    case PwOp::Round: return roundEven(a);
    case PwOp::Trunc: return std::trunc(a);
    case PwOp::Sin: return std::sin(a);
    case PwOp::Cos: return std::cos(a);
    case PwOp::Sign: return a > T(0) ? T(1) : (a < T(0) ? T(-1) : T(0));
    case PwOp::Mish: return a * std::tanh(softplusOf(a));
    case PwOp::Softsign: return a / (T(1) + std::fabs(a));
    case PwOp::Atan: return std::atan(a);
    default: return a;
    }
}

// ---- memory access ------------------------------------------------------------------------------------------------

template <class T> struct StepMemory {
    const T* w = nullptr;
    T* a = nullptr;
    T ld(uint32_t slot, uint32_t i) const { return (slot & kSlotConst) ? w[(slot & ~kSlotConst) + i] : a[slot + i]; }
    void st(uint32_t slot, uint32_t i, T v) const { a[slot + i] = v; }
};

// ---- per-element kernels ------------------------------------------------------------------------------------------
// Parameter layouts (StepParams::i / f). Shapes are row-major; "strides" are element strides, 0 = broadcast.

// Pointwise: i[0] op, i[1] rank, i[2] inputs; i[8..15] out shape; i[16..23] / i[24..31] / i[32..39] strides of
// inputs a / b / c; f[0] alpha, f[1] beta. Slots: 0 a, 1 b, 2 c, 7 out.
template <class T> inline void elemPointwise(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int rank = p.i[1];
    uint32_t rem = idx, oa = 0, ob = 0, oc = 0;
    for (int d = rank - 1; d >= 0; --d) {
        const uint32_t n = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % n;
        rem /= n;
        oa += k * uint32_t(p.i[16 + d]);
        ob += k * uint32_t(p.i[24 + d]);
        oc += k * uint32_t(p.i[32 + d]);
    }
    const int inputs = p.i[2];
    const T a = m.ld(p.slot[0], oa);
    const T b = inputs > 1 ? m.ld(p.slot[1], ob) : T(0);
    const T c = inputs > 2 ? m.ld(p.slot[2], oc) : T(0);
    m.st(p.slot[7], idx, pwApply(PwOp(p.i[0]), a, b, c, T(p.f[0]), T(p.f[1])));
}

// CPU fast path of Pointwise: one run along the last axis at a time (offsets computed once per run), same values as
// elemPointwise. `begin` is the first element of the run, `len` its length (<= last dimension).
template <class T> inline void pointwiseRun(const StepParams& p, const StepMemory<T>& m, uint32_t begin, uint32_t len) {
    const int rank = p.i[1];
    uint32_t rem = begin, oa = 0, ob = 0, oc = 0;
    for (int d = rank - 1; d >= 0; --d) {
        const uint32_t n = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % n;
        rem /= n;
        oa += k * uint32_t(p.i[16 + d]);
        ob += k * uint32_t(p.i[24 + d]);
        oc += k * uint32_t(p.i[32 + d]);
    }
    const int last = rank - 1;
    const uint32_t sa = rank ? uint32_t(p.i[16 + last]) : 0, sb = rank ? uint32_t(p.i[24 + last]) : 0, sc = rank ? uint32_t(p.i[32 + last]) : 0;
    const int inputs = p.i[2];
    const PwOp op = PwOp(p.i[0]);
    const T alpha = T(p.f[0]), beta = T(p.f[1]);
    auto base = [&](uint32_t slot) { return (slot & kSlotConst) ? m.w + (slot & ~kSlotConst) : m.a + slot; };
    const T* A = base(p.slot[0]) + oa;
    const T* B = inputs > 1 ? base(p.slot[1]) + ob : nullptr;
    const T* Cc = inputs > 2 ? base(p.slot[2]) + oc : nullptr;
    T* O = m.a + p.slot[7] + begin;
    if (inputs == 1)
        for (uint32_t j = 0; j < len; ++j) O[j] = pwApply(op, A[j * sa], T(0), T(0), alpha, beta);
    else if (inputs == 2) {
        if (op == PwOp::Add && sa == 1 && sb == 1) for (uint32_t j = 0; j < len; ++j) O[j] = A[j] + B[j];
        else if (op == PwOp::Mul && sa == 1 && sb == 1) for (uint32_t j = 0; j < len; ++j) O[j] = A[j] * B[j];
        else if (op == PwOp::Add && sa == 1 && sb == 0) { const T b = B[0]; for (uint32_t j = 0; j < len; ++j) O[j] = A[j] + b; }
        else if (op == PwOp::Mul && sa == 1 && sb == 0) { const T b = B[0]; for (uint32_t j = 0; j < len; ++j) O[j] = A[j] * b; }
        else for (uint32_t j = 0; j < len; ++j) O[j] = pwApply(op, A[j * sa], B[j * sb], T(0), alpha, beta);
    } else
        for (uint32_t j = 0; j < len; ++j) O[j] = pwApply(op, A[j * sa], B[j * sb], Cc[j * sc], alpha, beta);
}

// MatMul: i[0] M, i[1] N, i[2] K, i[3] batch rank, i[4] transA, i[5] transB, i[6] hasC, i[7] post op;
// i[8..13] batch shape, i[16..21] A batch strides, i[24..29] B batch strides, i[30] C stride m, i[31] C stride n;
// f[0] alpha, f[1] beta, f[2] / f[3] post alpha / beta. Slots: 0 A, 1 B, 2 C, 7 out.
template <class T> inline void elemMatMul(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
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
    const bool ta = p.i[4] != 0, tb = p.i[5] != 0;
    T acc = T(0);
    for (uint32_t k = 0; k < K; ++k) {
        const T a = m.ld(p.slot[0], ba + (ta ? k * M + mm : mm * K + k));
        const T b = m.ld(p.slot[1], bb + (tb ? n * K + k : k * N + n));
        acc += a * b;
    }
    acc *= T(p.f[0]);
    if (p.i[6]) acc += T(p.f[1]) * m.ld(p.slot[2], mm * uint32_t(p.i[30]) + n * uint32_t(p.i[31]));
    m.st(p.slot[7], idx, pwApply(PwOp(p.i[7]), acc, T(0), T(0), T(p.f[2]), T(p.f[3])));
}

// CPU fast path of MatMul: one output row (batch, m) at a time; each element sums a * b over k in ascending order
// like elemMatMul (bit-identical), but B is read along its rows so the inner loop is contiguous. `acc` holds N values.
template <class T> inline void matMulRow(const StepParams& p, const StepMemory<T>& m, uint32_t row, T* acc) {
    const uint32_t M = uint32_t(p.i[0]), N = uint32_t(p.i[1]), K = uint32_t(p.i[2]);
    const uint32_t mm = row % M;
    uint32_t rem = row / M, ba = 0, bb = 0;
    for (int d = p.i[3] - 1; d >= 0; --d) {
        const uint32_t s = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % s;
        rem /= s;
        ba += k * uint32_t(p.i[16 + d]);
        bb += k * uint32_t(p.i[24 + d]);
    }
    const bool ta = p.i[4] != 0, tb = p.i[5] != 0;
    const T* A = ((p.slot[0] & kSlotConst) ? m.w + (p.slot[0] & ~kSlotConst) : m.a + p.slot[0]) + ba;
    const T* B = ((p.slot[1] & kSlotConst) ? m.w + (p.slot[1] & ~kSlotConst) : m.a + p.slot[1]) + bb;
    for (uint32_t n = 0; n < N; ++n) acc[n] = T(0);
    for (uint32_t k = 0; k < K; ++k) {
        const T a = A[ta ? k * M + mm : mm * K + k];
        if (!tb) {
            const T* br = B + size_t(k) * N;
            for (uint32_t n = 0; n < N; ++n) acc[n] += a * br[n];
        } else
            for (uint32_t n = 0; n < N; ++n) acc[n] += a * B[size_t(n) * K + k];
    }
    const uint32_t base = row * N;
    for (uint32_t n = 0; n < N; ++n) {
        T v = acc[n] * T(p.f[0]);
        if (p.i[6]) v += T(p.f[1]) * m.ld(p.slot[2], mm * uint32_t(p.i[30]) + n * uint32_t(p.i[31]));
        m.st(p.slot[7], base + n, pwApply(PwOp(p.i[7]), v, T(0), T(0), T(p.f[2]), T(p.f[3])));
    }
}

// Conv / ConvTranspose: i[0] N, i[1] C, i[2] H, i[3] W, i[4] M, i[5] OH, i[6] OW, i[7] kH, i[8] kW, i[9] sH, i[10] sW,
// i[11] pad top, i[12] pad left, i[13] dH, i[14] dW, i[15] group, i[16] hasBias, i[17] post op; f[2] / f[3] post
// alpha / beta. Slots: 0 X, 1 W, 2 bias, 7 out.
template <class T> inline void elemConv(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int C = p.i[1], H = p.i[2], Wd = p.i[3], M = p.i[4], OH = p.i[5], OW = p.i[6], kH = p.i[7], kW = p.i[8];
    const int ow = int(idx % uint32_t(OW)), oh = int((idx / uint32_t(OW)) % uint32_t(OH));
    const int mo = int((idx / uint32_t(OW * OH)) % uint32_t(M)), n = int(idx / uint32_t(OW * OH * M));
    const int G = p.i[15], Cg = C / G, Mg = M / G, g = mo / Mg;
    T acc = T(0);
    for (int c = 0; c < Cg; ++c) {
        const int ci = g * Cg + c;
        for (int kh = 0; kh < kH; ++kh) {
            const int ih = oh * p.i[9] - p.i[11] + kh * p.i[13];
            if (ih < 0 || ih >= H) continue;
            for (int kw = 0; kw < kW; ++kw) {
                const int iw = ow * p.i[10] - p.i[12] + kw * p.i[14];
                if (iw < 0 || iw >= Wd) continue;
                acc += m.ld(p.slot[0], uint32_t(((n * C + ci) * H + ih) * Wd + iw)) *
                       m.ld(p.slot[1], uint32_t(((mo * Cg + c) * kH + kh) * kW + kw));
            }
        }
    }
    if (p.i[16]) acc += m.ld(p.slot[2], uint32_t(mo));
    m.st(p.slot[7], idx, pwApply(PwOp(p.i[17]), acc, T(0), T(0), T(p.f[2]), T(p.f[3])));
}

// Weight layout [C, M / group, kH, kW]; output padding is already folded into OH / OW.
template <class T> inline void elemConvTranspose(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int C = p.i[1], H = p.i[2], Wd = p.i[3], M = p.i[4], OH = p.i[5], OW = p.i[6], kH = p.i[7], kW = p.i[8];
    const int sH = p.i[9], sW = p.i[10];
    const int ow = int(idx % uint32_t(OW)), oh = int((idx / uint32_t(OW)) % uint32_t(OH));
    const int mo = int((idx / uint32_t(OW * OH)) % uint32_t(M)), n = int(idx / uint32_t(OW * OH * M));
    const int G = p.i[15], Cg = C / G, Mg = M / G, g = mo / Mg, mg = mo - g * Mg;
    T acc = T(0);
    for (int c = 0; c < Cg; ++c) {
        const int ci = g * Cg + c;
        for (int kh = 0; kh < kH; ++kh) {
            const int th = oh + p.i[11] - kh * p.i[13];
            if (th < 0 || th % sH != 0) continue;
            const int ih = th / sH;
            if (ih >= H) continue;
            for (int kw = 0; kw < kW; ++kw) {
                const int tw = ow + p.i[12] - kw * p.i[14];
                if (tw < 0 || tw % sW != 0) continue;
                const int iw = tw / sW;
                if (iw >= Wd) continue;
                acc += m.ld(p.slot[0], uint32_t(((n * C + ci) * H + ih) * Wd + iw)) *
                       m.ld(p.slot[1], uint32_t(((ci * Mg + mg) * kH + kh) * kW + kw));
            }
        }
    }
    if (p.i[16]) acc += m.ld(p.slot[2], uint32_t(mo));
    m.st(p.slot[7], idx, pwApply(PwOp(p.i[17]), acc, T(0), T(0), T(p.f[2]), T(p.f[3])));
}

// CPU fast path of Conv / ConvTranspose: one output row (n, m, oh) at a time, every element accumulating the same
// terms in the same (c, kh, kw) order as elemConv / elemConvTranspose, so the results are bit-identical to them; only
// the loop nest differs (the inner loop runs along the row). `acc` holds OW values.
template <class T> inline void convRow(const StepParams& p, const StepMemory<T>& m, uint32_t row, T* acc, bool transposed) {
    const int C = p.i[1], H = p.i[2], Wd = p.i[3], M = p.i[4], OH = p.i[5], OW = p.i[6], kH = p.i[7], kW = p.i[8];
    const int oh = int(row % uint32_t(OH)), mo = int((row / uint32_t(OH)) % uint32_t(M)), n = int(row / uint32_t(OH * M));
    const int G = p.i[15], Cg = C / G, Mg = M / G, g = mo / Mg, mg = mo - g * Mg;
    const int sH = p.i[9], sW = p.i[10], dH = p.i[13], dW = p.i[14], pt = p.i[11], pl = p.i[12];
    for (int ow = 0; ow < OW; ++ow) acc[ow] = T(0);
    // Plain pointers keep the inner loops free of the constant / buffer branch of StepMemory::ld (vectorizable).
    const T* X = (p.slot[0] & kSlotConst) ? m.w + (p.slot[0] & ~kSlotConst) : m.a + p.slot[0];
    const T* Wt = (p.slot[1] & kSlotConst) ? m.w + (p.slot[1] & ~kSlotConst) : m.a + p.slot[1];
    // Long rows run in tiles that stay in L1; every element still sums its terms in (c, kh, kw) order.
    constexpr int kTile = 512;
    const int tiles = transposed ? 1 : (OW + kTile - 1) / kTile;
    for (int tile = 0; tile < tiles; ++tile) {
    const int t0 = transposed ? 0 : tile * kTile, t1 = transposed ? OW : std::min(OW, t0 + kTile);
    for (int c = 0; c < Cg; ++c) {
        const int ci = g * Cg + c;
        for (int kh = 0; kh < kH; ++kh) {
            int ih;
            if (!transposed) {
                ih = oh * sH - pt + kh * dH;
                if (ih < 0 || ih >= H) continue;
            } else {
                const int th = oh + pt - kh * dH;
                if (th < 0 || th % sH != 0) continue;
                ih = th / sH;
                if (ih >= H) continue;
            }
            const uint32_t xrow = uint32_t(((n * C + ci) * H + ih) * Wd);
            for (int kw = 0; kw < kW; ++kw) {
                const T w = transposed ? Wt[((ci * Mg + mg) * kH + kh) * kW + kw] : Wt[((mo * Cg + c) * kH + kh) * kW + kw];
                if (!transposed) {
                    // iw = ow * sW - pl + kw * dW in [0, Wd)
                    const int off = kw * dW - pl;
                    int lo = off < 0 ? (-off + sW - 1) / sW : 0;
                    int hi = (Wd - 1 - off) >= 0 ? (Wd - 1 - off) / sW + 1 : 0;
                    lo = std::max(lo, t0);
                    hi = std::min(hi, t1);
                    const T* xr = X + xrow + off;
                    if (sW == 1)
                        for (int ow = lo; ow < hi; ++ow) acc[ow] += xr[ow] * w;
                    else
                        for (int ow = lo; ow < hi; ++ow) acc[ow] += xr[ow * sW] * w;
                } else {
                    // ow = iw * sW - pl + kw * dW in [0, OW)
                    const int off = kw * dW - pl;
                    for (int iw = 0; iw < Wd; ++iw) {
                        const int ow = iw * sW + off;
                        if (ow < 0) continue;
                        if (ow >= OW) break;
                        acc[ow] += X[xrow + uint32_t(iw)] * w;
                    }
                }
            }
        }
    }
    }   // tiles
    const uint32_t base = row * uint32_t(OW);
    for (int ow = 0; ow < OW; ++ow) {
        T v = acc[ow];
        if (p.i[16]) v += m.ld(p.slot[2], uint32_t(mo));
        m.st(p.slot[7], base + uint32_t(ow), pwApply(PwOp(p.i[17]), v, T(0), T(0), T(p.f[2]), T(p.f[3])));
    }
}

// CPU fast path of Conv (not transposed, stride 1 along W): four output channels of one row (n, oh) at a time.
// Inner tiles of 16 x 4 outputs stay in registers over the whole (c, kh, kw) loop; edge columns fall back to the same
// per-element loop. Every element sums the same terms in the same order as elemConv, so results are bit-identical.
template <class T> inline void convRowBlock(const StepParams& p, const StepMemory<T>& m, uint32_t n, uint32_t oh,
                                           uint32_t mo0, uint32_t mcount) {
    const int C = p.i[1], H = p.i[2], Wd = p.i[3], M = p.i[4], OH = p.i[5], OW = p.i[6], kH = p.i[7], kW = p.i[8];
    const int G = p.i[15], Cg = C / G, Mg = M / G, g = int(mo0) / Mg;
    const int sH = p.i[9], dH = p.i[13], dW = p.i[14], pt = p.i[11], pl = p.i[12];
    const T* X = (p.slot[0] & kSlotConst) ? m.w + (p.slot[0] & ~kSlotConst) : m.a + p.slot[0];
    const T* Wt = (p.slot[1] & kSlotConst) ? m.w + (p.slot[1] & ~kSlotConst) : m.a + p.slot[1];
    constexpr int kB = 4, kV = 8;
    // interior: every kw tap in range: ow - pl >= 0 and ow - pl + (kW - 1) * dW < Wd
    const int in0 = std::min(OW, std::max(0, pl)), in1 = std::max(in0, std::min(OW, Wd + pl - (kW - 1) * dW));
    auto element = [&](int mo, int ow) {
        T acc = T(0);
        for (int c = 0; c < Cg; ++c) {
            const int ci = g * Cg + c;
            for (int kh = 0; kh < kH; ++kh) {
                const int ih = int(oh) * sH - pt + kh * dH;
                if (ih < 0 || ih >= H) continue;
                for (int kw = 0; kw < kW; ++kw) {
                    const int iw = ow - pl + kw * dW;
                    if (iw < 0 || iw >= Wd) continue;
                    acc += X[((int(n) * C + ci) * H + ih) * Wd + iw] * Wt[((mo * Cg + c) * kH + kh) * kW + kw];
                }
            }
        }
        return acc;
    };
    auto store = [&](int mo, int ow, T acc) {
        if (p.i[16]) acc += m.ld(p.slot[2], uint32_t(mo));
        m.st(p.slot[7], uint32_t(((int(n) * M + mo) * OH + int(oh)) * OW + ow), pwApply(PwOp(p.i[17]), acc, T(0), T(0), T(p.f[2]), T(p.f[3])));
    };
    for (int ow = 0; ow < in0; ++ow)
        for (uint32_t j = 0; j < mcount; ++j) store(int(mo0 + j), ow, element(int(mo0 + j), ow));
    int ow = in0;
    for (; ow + kV <= in1; ow += kV) {
        T acc[kB][kV] = {};
        for (int c = 0; c < Cg; ++c) {
            const int ci = g * Cg + c;
            for (int kh = 0; kh < kH; ++kh) {
                const int ih = int(oh) * sH - pt + kh * dH;
                if (ih < 0 || ih >= H) continue;
                const T* xr = X + ((int(n) * C + ci) * H + ih) * Wd + ow - pl;
                for (int kw = 0; kw < kW; ++kw) {
                    const T* xv = xr + kw * dW;
                    T wv[kB];
                    for (int j = 0; j < kB; ++j)
                        wv[j] = uint32_t(j) < mcount ? Wt[((int(mo0) + j) * Cg + c) * kH * kW + kh * kW + kw] : T(0);
                    for (int j = 0; j < kB; ++j)
                        for (int v = 0; v < kV; ++v) acc[j][v] += xv[v] * wv[j];
                }
            }
        }
        for (uint32_t j = 0; j < mcount; ++j)
            for (int v = 0; v < kV; ++v) store(int(mo0 + j), ow + v, acc[j][v]);
    }
    for (; ow < OW; ++ow)
        for (uint32_t j = 0; j < mcount; ++j) store(int(mo0 + j), ow, element(int(mo0 + j), ow));
}

// Pool: i[0] N*C, i[2] H, i[3] W, i[5] OH, i[6] OW, i[7] kH, i[8] kW, i[9] sH, i[10] sW, i[11] pad top, i[12] pad left,
// i[13] dH, i[14] dW, i[15] mode (0 max, 1 average without pads, 2 average with pads, 3 Lp with p = f[0]),
// i[16] pad bottom, i[17] pad right. Slots: 0 X, 7 out.
template <class T> inline void elemPool(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int H = p.i[2], Wd = p.i[3], OH = p.i[5], OW = p.i[6];
    const int ow = int(idx % uint32_t(OW)), oh = int((idx / uint32_t(OW)) % uint32_t(OH)), nc = int(idx / uint32_t(OW * OH));
    const int mode = p.i[15];
    T acc = mode == 0 ? T(-3.4028234663852886e38) : T(0);
    int count = 0, padded = 0;
    for (int kh = 0; kh < p.i[7]; ++kh) {
        const int ih = oh * p.i[9] - p.i[11] + kh * p.i[13];
        const bool inH = ih >= 0 && ih < H;
        const bool inPadH = ih >= -p.i[11] && ih < H + p.i[16];
        for (int kw = 0; kw < p.i[8]; ++kw) {
            const int iw = ow * p.i[10] - p.i[12] + kw * p.i[14];
            const bool inW = iw >= 0 && iw < Wd;
            if (inPadH && iw >= -p.i[12] && iw < Wd + p.i[17]) ++padded;
            if (!inH || !inW) continue;
            const T v = m.ld(p.slot[0], uint32_t((nc * H + ih) * Wd + iw));
            if (mode == 0) acc = v > acc ? v : acc;
            else if (mode == 3) acc += powOf(std::fabs(v), T(p.f[0]));
            else acc += v;
            ++count;
        }
    }
    if (mode == 1) acc = count ? acc / T(count) : T(0);
    else if (mode == 2) acc = padded ? acc / T(padded) : T(0);
    else if (mode == 3) acc = powOf(acc, T(1) / T(p.f[0]));
    m.st(p.slot[7], idx, acc);
}

// RowStats: rows = outer * inner, each of length len with stride inner. i[0] mode (0 softmax: max, sum of exp;
// 1 normalization: mean, 1 / sqrt(var + eps)), i[1] len, i[2] inner; f[0] eps. Slots: 0 X, 7 scratch (2 per row).
template <class T> inline void elemRowStats(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t len = uint32_t(p.i[1]), inner = uint32_t(p.i[2]);
    const uint32_t base = (idx / inner) * len * inner + idx % inner;
    if (p.i[0] == 0) {
        T mx = T(-3.4028234663852886e38);
        for (uint32_t j = 0; j < len; ++j) { const T v = m.ld(p.slot[0], base + j * inner); mx = v > mx ? v : mx; }
        T s = T(0);
        for (uint32_t j = 0; j < len; ++j) s += std::exp(m.ld(p.slot[0], base + j * inner) - mx);
        m.st(p.slot[7], idx * 2, mx);
        m.st(p.slot[7], idx * 2 + 1, s);
    } else {
        T s = T(0);
        for (uint32_t j = 0; j < len; ++j) s += m.ld(p.slot[0], base + j * inner);
        const T mean = s / T(len);
        T v = T(0);
        for (uint32_t j = 0; j < len; ++j) { const T d = m.ld(p.slot[0], base + j * inner) - mean; v += d * d; }
        m.st(p.slot[7], idx * 2, mean);
        m.st(p.slot[7], idx * 2 + 1, T(1) / std::sqrt(v / T(len) + T(p.f[0])));
    }
}

// RowApply: i[0] mode (0 softmax, 1 log softmax, 2 layer norm: scale / bias indexed by j, 3 instance norm: scale / bias
// indexed by row % i[4]), i[1] len, i[2] inner, i[3] has bias, i[4] channels. Slots: 0 X, 1 stats, 2 scale, 3 bias, 7 out.
template <class T> inline void elemRowApply(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t len = uint32_t(p.i[1]), inner = uint32_t(p.i[2]);
    const uint32_t row = (idx / (len * inner)) * inner + idx % inner, j = (idx / inner) % len;
    const T x = m.ld(p.slot[0], idx), s0 = m.ld(p.slot[1], row * 2), s1 = m.ld(p.slot[1], row * 2 + 1);
    T y;
    switch (p.i[0]) {
    case 0: y = std::exp(x - s0) / s1; break;
    case 1: y = x - s0 - std::log(s1); break;
    default: {
        const uint32_t k = p.i[0] == 2 ? j : row % uint32_t(p.i[4]);
        y = (x - s0) * s1 * m.ld(p.slot[2], k);
        if (p.i[3]) y += m.ld(p.slot[3], k);
    }
    }
    m.st(p.slot[7], idx, y);
}

// Reduce: i[0] mode (0 sum, 1 mean, 2 max, 3 min, 4 prod, 5 sum square, 6 L1, 7 L2, 8 log sum exp, 9 argmax, 10 argmin),
// i[1] rank, i[2] reduced element count, i[3] select last index; i[8..15] input shape, i[16..23] reduce flags.
// Input is contiguous. Slots: 0 X, 7 out.
template <class T> inline void elemReduce(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int rank = p.i[1], mode = p.i[0];
    uint32_t stride[kMaxRank];
    uint32_t s = 1;
    for (int d = rank - 1; d >= 0; --d) { stride[d] = s; s *= uint32_t(p.i[8 + d]); }
    uint32_t rem = idx, base = 0;
    for (int d = rank - 1; d >= 0; --d) {
        if (p.i[16 + d]) continue;
        const uint32_t n = uint32_t(p.i[8 + d]);
        base += (rem % n) * stride[d];
        rem /= n;
    }
    const uint32_t total = uint32_t(p.i[2]);
    T acc = mode == 2 || mode == 9 ? T(-3.4028234663852886e38)
          : mode == 3 || mode == 10 ? T(3.4028234663852886e38)
          : mode == 4 ? T(1) : T(0);
    T mx = T(-3.4028234663852886e38);
    if (mode == 8)
        for (uint32_t r = 0; r < total; ++r) {
            uint32_t rr = r, off = base;
            for (int d = rank - 1; d >= 0; --d) {
                if (!p.i[16 + d]) continue;
                const uint32_t n = uint32_t(p.i[8 + d]);
                off += (rr % n) * stride[d];
                rr /= n;
            }
            const T v = m.ld(p.slot[0], off);
            mx = v > mx ? v : mx;
        }
    uint32_t best = 0;
    for (uint32_t r = 0; r < total; ++r) {
        uint32_t rr = r, off = base;
        for (int d = rank - 1; d >= 0; --d) {
            if (!p.i[16 + d]) continue;
            const uint32_t n = uint32_t(p.i[8 + d]);
            off += (rr % n) * stride[d];
            rr /= n;
        }
        const T v = m.ld(p.slot[0], off);
        switch (mode) {
        case 0: case 1: acc += v; break;
        case 2: acc = v > acc ? v : acc; break;
        case 3: acc = v < acc ? v : acc; break;
        case 4: acc *= v; break;
        case 5: case 7: acc += v * v; break;
        case 6: acc += std::fabs(v); break;
        case 8: acc += std::exp(v - mx); break;
        case 9: if (v > acc || (p.i[3] && v == acc)) { acc = v; best = r; } break;
        case 10: if (v < acc || (p.i[3] && v == acc)) { acc = v; best = r; } break;
        }
    }
    if (mode == 1) acc /= T(total);
    else if (mode == 7) acc = std::sqrt(acc);
    else if (mode == 8) acc = mx + std::log(acc);
    else if (mode >= 9) acc = T(best);
    m.st(p.slot[7], idx, acc);
}

// Copy: i[0] rank, i[1] src offset, i[2] dst offset; i[8..15] region shape, i[16..23] src strides, i[24..31] dst
// strides. Slots: 0 src, 7 dst.
template <class T> inline void elemCopy(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    uint32_t rem = idx, so = uint32_t(p.i[1]), dof = uint32_t(p.i[2]);
    for (int d = p.i[0] - 1; d >= 0; --d) {
        const uint32_t n = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % n;
        rem /= n;
        so += uint32_t(int32_t(k) * p.i[16 + d]);
        dof += k * uint32_t(p.i[24 + d]);
    }
    m.st(p.slot[7], dof, m.ld(p.slot[0], so));
}

// Gather: i[0] axis length, i[1] inner, i[2] index count. Out layout [outer, indexCount, inner]. Slots: 0 data,
// 1 indices, 7 out.
template <class T> inline void elemGather(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t L = uint32_t(p.i[0]), inner = uint32_t(p.i[1]), nI = uint32_t(p.i[2]);
    const uint32_t in = idx % inner, j = (idx / inner) % nI, o = idx / (inner * nI);
    int32_t k = int32_t(m.ld(p.slot[1], j));
    if (k < 0) k += int32_t(L);
    k = std::max(0, std::min(int32_t(L) - 1, k));
    m.st(p.slot[7], idx, m.ld(p.slot[0], (o * L + uint32_t(k)) * inner + in));
}

// Pad: i[0] rank, i[1] mode (0 constant, 1 reflect, 2 edge, 3 wrap); i[8..15] out shape, i[16..23] in shape,
// i[24..31] pads at begin; f[0] constant. Slots: 0 X, 7 out.
template <class T> inline void elemPad(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int rank = p.i[0], mode = p.i[1];
    uint32_t rem = idx, off = 0, stride = 1;
    bool outside = false;
    for (int d = rank - 1; d >= 0; --d) {
        const uint32_t n = uint32_t(p.i[8 + d]);
        const int in = p.i[16 + d];
        int k = int(rem % n) - p.i[24 + d];
        rem /= n;
        if (k < 0 || k >= in) {
            if (mode == 0) outside = true;
            else if (mode == 1) {
                const int per = in > 1 ? 2 * (in - 1) : 1;
                k = ((k % per) + per) % per;
                if (k >= in) k = per - k;
            } else if (mode == 2) k = k < 0 ? 0 : in - 1;
            else k = ((k % in) + in) % in;
        }
        off += uint32_t(k) * stride;
        stride *= uint32_t(in);
    }
    m.st(p.slot[7], idx, outside ? T(p.f[0]) : m.ld(p.slot[0], off));
}

// Resize of the last two axes: i[0] mode (0 nearest, 1 linear), i[1] coordinate mode (0 half_pixel, 1 asymmetric,
// 2 align_corners, 3 pytorch_half_pixel, 4 tf_half_pixel_for_nn), i[2] nearest mode (0 round_prefer_floor,
// 1 round_prefer_ceil, 2 floor, 3 ceil), i[4] H, i[5] W, i[6] OH, i[7] OW; f[0] scale H, f[1] scale W.
// Slots: 0 X, 7 out.
template <class T> inline T resizeCoord(int mode, int o, T scale, int inLen, int outLen) {
    switch (mode) {
    case 1: return T(o) / scale;
    case 2: return outLen > 1 ? T(o) * T(inLen - 1) / T(outLen - 1) : T(0);
    case 3: return outLen > 1 ? (T(o) + T(0.5)) / scale - T(0.5) : T(0);
    case 4: return (T(o) + T(0.5)) / scale;
    default: return (T(o) + T(0.5)) / scale - T(0.5);
    }
}
template <class T> inline int resizeNearest(int mode, T x, int len) {
    int k;
    switch (mode) {
    case 1: k = int(std::floor(x + T(0.5))); break;
    case 2: k = int(std::floor(x)); break;
    case 3: k = int(std::ceil(x)); break;
    default: k = int(std::ceil(x - T(0.5))); break;
    }
    return std::max(0, std::min(len - 1, k));
}
template <class T> inline void elemResize(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int H = p.i[4], Wd = p.i[5], OH = p.i[6], OW = p.i[7];
    const int ow = int(idx % uint32_t(OW)), oh = int((idx / uint32_t(OW)) % uint32_t(OH));
    const uint32_t base = (idx / uint32_t(OW * OH)) * uint32_t(H * Wd);
    const T y = resizeCoord(p.i[1], oh, T(p.f[0]), H, OH), x = resizeCoord(p.i[1], ow, T(p.f[1]), Wd, OW);
    T v;
    if (p.i[0] == 0) {
        v = m.ld(p.slot[0], base + uint32_t(resizeNearest(p.i[2], y, H) * Wd + resizeNearest(p.i[2], x, Wd)));
    } else {
        const T yc = std::max(T(0), std::min(T(H - 1), y)), xc = std::max(T(0), std::min(T(Wd - 1), x));
        const int y0 = int(std::floor(yc)), x0 = int(std::floor(xc));
        const int y1 = std::min(y0 + 1, H - 1), x1 = std::min(x0 + 1, Wd - 1);
        const T fy = yc - T(y0), fx = xc - T(x0);
        const T a = m.ld(p.slot[0], base + uint32_t(y0 * Wd + x0)), b = m.ld(p.slot[0], base + uint32_t(y0 * Wd + x1));
        const T c = m.ld(p.slot[0], base + uint32_t(y1 * Wd + x0)), d = m.ld(p.slot[0], base + uint32_t(y1 * Wd + x1));
        v = (a * (T(1) - fx) + b * fx) * (T(1) - fy) + (c * (T(1) - fx) + d * fx) * fy;
    }
    m.st(p.slot[7], idx, v);
}

// LstmStep (ONNX gate order i, o, f, c; default activations sigmoid / tanh / tanh): one thread per (batch, hidden) of
// one direction at one time step. i[0] t (sequence position read and written), i[1] B, i[2] I, i[3] H, i[4] direction,
// i[5] directions, i[6] hasBias, i[7] input forget (coupled) flag; f[0] clip (0 = none).
// Slots: 0 X [T,B,I], 1 W [D,4H,I], 2 R [D,4H,H], 3 bias [D,8H], 4 h prev, 5 c prev, 6 h/c next ([B,H] h then [B,H] c),
// 7 Y [T,D,B,H].
template <class T> inline T lstmClip(T v, float clip) { return clip > 0.f ? std::max(T(-clip), std::min(T(clip), v)) : v; }
template <class T> inline void elemLstmStep(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t t = uint32_t(p.i[0]), B = uint32_t(p.i[1]), I = uint32_t(p.i[2]), H = uint32_t(p.i[3]);
    const uint32_t dir = uint32_t(p.i[4]), D = uint32_t(p.i[5]);
    const uint32_t b = idx / H, h = idx % H;
    T g[4];
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t row = dir * 4 * H + k * H + h;
        T acc = T(0);
        for (uint32_t i = 0; i < I; ++i) acc += m.ld(p.slot[0], (t * B + b) * I + i) * m.ld(p.slot[1], row * I + i);
        for (uint32_t j = 0; j < H; ++j) acc += m.ld(p.slot[4], b * H + j) * m.ld(p.slot[2], row * H + j);
        if (p.i[6]) acc += m.ld(p.slot[3], dir * 8 * H + k * H + h) + m.ld(p.slot[3], dir * 8 * H + 4 * H + k * H + h);
        g[k] = lstmClip(acc, p.f[0]);
    }
    const T ig = sigmoidOf(g[0]), og = sigmoidOf(g[1]);
    const T fg = p.i[7] ? T(1) - ig : sigmoidOf(g[2]);
    const T cg = std::tanh(g[3]);
    const T c = fg * m.ld(p.slot[5], b * H + h) + ig * cg;
    const T hn = og * std::tanh(c);
    m.st(p.slot[6], b * H + h, hn);
    m.st(p.slot[6], B * H + b * H + h, c);
    m.st(p.slot[7], ((t * D + dir) * B + b) * H + h, hn);
}

// GruStep (ONNX gate order z, r, h): i[0] t, i[1] B, i[2] I, i[3] H, i[4] direction, i[5] directions, i[6] hasBias,
// i[7] linear_before_reset, i[8] phase; f[0] clip. Slots: 0 X, 1 W [D,3H,I], 2 R [D,3H,H], 3 bias [D,6H], 4 h prev,
// 5 scratch r (.) h_prev [B,H], 6 h next, 7 Y [T,D,B,H].
// Phase 0 (only without linear_before_reset): scratch[b, j] = r_j h_prev[b, j]. Phase 1: the new hidden state.
template <class T> inline void elemGruStep(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t t = uint32_t(p.i[0]), B = uint32_t(p.i[1]), I = uint32_t(p.i[2]), H = uint32_t(p.i[3]);
    const uint32_t dir = uint32_t(p.i[4]), D = uint32_t(p.i[5]);
    const uint32_t b = idx / H, h = idx % H;
    const bool bias = p.i[6] != 0, lbr = p.i[7] != 0;
    auto gate = [&](uint32_t k, uint32_t unit, bool withH) {   // x W_k^T (+ h R_k^T) + biases of gate k for one unit
        const uint32_t row = dir * 3 * H + k * H + unit;
        T acc = T(0);
        for (uint32_t i = 0; i < I; ++i) acc += m.ld(p.slot[0], (t * B + b) * I + i) * m.ld(p.slot[1], row * I + i);
        if (bias) acc += m.ld(p.slot[3], dir * 6 * H + k * H + unit);
        if (withH) {
            for (uint32_t j = 0; j < H; ++j) acc += m.ld(p.slot[4], b * H + j) * m.ld(p.slot[2], row * H + j);
            if (bias) acc += m.ld(p.slot[3], dir * 6 * H + 3 * H + k * H + unit);
        }
        return acc;
    };
    if (p.i[8] == 0) {
        const T r = sigmoidOf(lstmClip(gate(1, h, true), p.f[0]));
        m.st(p.slot[5], b * H + h, r * m.ld(p.slot[4], b * H + h));
        return;
    }
    const T z = sigmoidOf(lstmClip(gate(0, h, true), p.f[0]));
    const uint32_t row = dir * 3 * H + 2 * H + h;
    T rec = T(0);
    if (lbr) {
        const T r = sigmoidOf(lstmClip(gate(1, h, true), p.f[0]));
        for (uint32_t j = 0; j < H; ++j) rec += m.ld(p.slot[4], b * H + j) * m.ld(p.slot[2], row * H + j);
        if (bias) rec += m.ld(p.slot[3], dir * 6 * H + 3 * H + 2 * H + h);
        rec *= r;
    } else {
        for (uint32_t j = 0; j < H; ++j) rec += m.ld(p.slot[5], b * H + j) * m.ld(p.slot[2], row * H + j);
        if (bias) rec += m.ld(p.slot[3], dir * 6 * H + 3 * H + 2 * H + h);
    }
    const T hh = std::tanh(lstmClip(gate(2, h, false) + rec, p.f[0]));
    const T hn = (T(1) - z) * hh + z * m.ld(p.slot[4], b * H + h);
    m.st(p.slot[6], b * H + h, hn);
    m.st(p.slot[7], ((t * D + dir) * B + b) * H + h, hn);
}

// GatherElements: i[0] rank, i[1] axis, i[2] data axis length; i[8..15] out (= indices) shape; i[16..23] data strides.
// Slots: 0 data, 1 indices, 7 out.
template <class T> inline void elemGatherElements(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int rank = p.i[0], axis = p.i[1], L = p.i[2];
    uint32_t rem = idx, off = 0;
    for (int d = rank - 1; d >= 0; --d) {
        const uint32_t n = uint32_t(p.i[8 + d]);
        const uint32_t k = rem % n;
        rem /= n;
        if (d != axis) off += k * uint32_t(p.i[16 + d]);
    }
    int32_t k = int32_t(m.ld(p.slot[1], idx));
    if (k < 0) k += L;
    k = std::max(0, std::min(L - 1, k));
    m.st(p.slot[7], idx, m.ld(p.slot[0], off + uint32_t(k) * uint32_t(p.i[16 + axis])));
}

// GatherND: i[0] index depth k, i[1] inner block, i[2] index rows per batch, i[3] data elements per batch;
// i[8..15] indexed data dims, i[16..23] their strides. Out layout [batch, row, inner]. Slots: 0 data, 1 indices, 7 out.
template <class T> inline void elemGatherND(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int depth = p.i[0];
    const uint32_t inner = uint32_t(p.i[1]), rows = uint32_t(p.i[2]);
    const uint32_t in = idx % inner, row = idx / inner, b = row / rows;
    uint32_t off = b * uint32_t(p.i[3]) + in;
    for (int t = 0; t < depth; ++t) {
        const int32_t n = p.i[8 + t];
        int32_t k = int32_t(m.ld(p.slot[1], row * uint32_t(depth) + uint32_t(t)));
        if (k < 0) k += n;
        k = std::max(0, std::min(n - 1, k));
        off += uint32_t(k) * uint32_t(p.i[16 + t]);
    }
    m.st(p.slot[7], idx, m.ld(p.slot[0], off));
}

// ScatterND: i[0] index depth k, i[1] inner block, i[2] update rows, i[3] reduction (0 none, 1 add, 2 mul, 3 max,
// 4 min); i[8..15] indexed dims, i[16..23] their strides in inner blocks. Every output element starts from data and
// applies the update rows that address its block in row order (duplicates: the last row wins for none).
// Slots: 0 data, 1 indices, 2 updates, 7 out.
template <class T> inline void elemScatterND(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int depth = p.i[0], mode = p.i[3];
    const uint32_t inner = uint32_t(p.i[1]), rows = uint32_t(p.i[2]);
    const uint32_t in = idx % inner, block = idx / inner;
    T v = m.ld(p.slot[0], idx);
    for (uint32_t r = 0; r < rows; ++r) {
        uint32_t target = 0;
        for (int t = 0; t < depth; ++t) {
            const int32_t n = p.i[8 + t];
            int32_t k = int32_t(m.ld(p.slot[1], r * uint32_t(depth) + uint32_t(t)));
            if (k < 0) k += n;
            k = std::max(0, std::min(n - 1, k));
            target += uint32_t(k) * uint32_t(p.i[16 + t]);
        }
        if (target != block) continue;
        const T u = m.ld(p.slot[2], r * inner + in);
        if (mode == 0) v = u;
        else if (mode == 1) v = v + u;
        else if (mode == 2) v = v * u;
        else if (mode == 3) v = u > v ? u : v;
        else v = u < v ? u : v;
    }
    m.st(p.slot[7], idx, v);
}

// CumSum: i[0] axis length, i[1] inner, i[2] exclusive, i[3] reverse. Sums in scan order. Slots: 0 x, 7 out.
template <class T> inline void elemCumSum(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int32_t L = p.i[0];
    const uint32_t inner = uint32_t(p.i[1]);
    const uint32_t in = idx % inner, a = (idx / inner) % uint32_t(L), o = idx / (inner * uint32_t(L));
    const uint32_t base = o * uint32_t(L) * inner + in;
    T acc = T(0);
    if (p.i[3] == 0) {
        const int32_t last = p.i[2] ? int32_t(a) - 1 : int32_t(a);
        for (int32_t j = 0; j <= last; ++j) acc += m.ld(p.slot[0], base + uint32_t(j) * inner);
    } else {
        const int32_t first = p.i[2] ? int32_t(a) + 1 : int32_t(a);
        for (int32_t j = L - 1; j >= first; --j) acc += m.ld(p.slot[0], base + uint32_t(j) * inner);
    }
    m.st(p.slot[7], idx, acc);
}

// NonZero: i[0] rank, i[1] input elements, i[2] output count K; i[8..15] input shape. out[d, j] = coordinate d of the
// j-th non-zero element in row-major order (rows past the actual count read the last element's coordinates).
// Slots: 0 x, 7 out.
template <class T> inline void elemNonZero(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const int rank = p.i[0];
    const uint32_t N = uint32_t(p.i[1]), K = uint32_t(std::max(1, p.i[2]));
    const uint32_t d = idx / K, j = idx % K;
    uint32_t seen = 0, at = N ? N - 1 : 0;
    for (uint32_t q = 0; q < N; ++q)
        if (m.ld(p.slot[0], q) != T(0)) {
            if (seen == j) { at = q; break; }
            ++seen;
        }
    uint32_t c = 0;
    for (int t = rank - 1; t >= 0; --t) {
        const uint32_t n = uint32_t(p.i[8 + t]);
        if (t == int(d)) c = at % n;
        at /= n;
    }
    m.st(p.slot[7], idx, T(c));
}

// Counter-based generator shared with the GPU twin: 32-bit integer hash (bit-identical everywhere) of seed and element.
inline uint32_t neuralHash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

// Random: i[0] mode (0 normal, 1 uniform), i[1] seed bits; f[0] mean / low, f[1] scale / high. Normal: Box-Muller of
// two hashed uniforms. Slots: 7 out.
template <class T> inline void elemRandom(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    const uint32_t seed = uint32_t(p.i[1]);
    const uint32_t h1 = neuralHash(seed ^ neuralHash(idx * 2u + 1u)), h2 = neuralHash(seed ^ neuralHash(idx * 2u + 2u));
    const T u1 = T((h1 >> 8) + 1u) * T(1.0 / 16777216.0), u2 = T(h2 >> 8) * T(1.0 / 16777216.0);
    T v;
    if (p.i[0] == 0) v = T(p.f[0]) + T(p.f[1]) * std::sqrt(T(-2) * std::log(u1)) * std::cos(T(6.283185307179586) * u2);
    else v = T(p.f[0]) + (T(p.f[1]) - T(p.f[0])) * u2;
    m.st(p.slot[7], idx, v);
}

// ---- step dispatch ------------------------------------------------------------------------------------------------

template <class T> inline void runElement(const StepParams& p, const StepMemory<T>& m, uint32_t idx) {
    switch (Kernel(p.kernel)) {
    case Kernel::Pointwise: elemPointwise(p, m, idx); break;
    case Kernel::MatMul: elemMatMul(p, m, idx); break;
    case Kernel::Conv: elemConv(p, m, idx); break;
    case Kernel::ConvTranspose: elemConvTranspose(p, m, idx); break;
    case Kernel::Pool: elemPool(p, m, idx); break;
    case Kernel::RowStats: elemRowStats(p, m, idx); break;
    case Kernel::RowApply: elemRowApply(p, m, idx); break;
    case Kernel::Reduce: elemReduce(p, m, idx); break;
    case Kernel::Copy: elemCopy(p, m, idx); break;
    case Kernel::Gather: elemGather(p, m, idx); break;
    case Kernel::Pad: elemPad(p, m, idx); break;
    case Kernel::Resize: elemResize(p, m, idx); break;
    case Kernel::LstmStep: elemLstmStep(p, m, idx); break;
    case Kernel::GruStep: elemGruStep(p, m, idx); break;
    case Kernel::Quantize: elemQuantize(p, m, idx); break;
    case Kernel::QMatMul: elemQMatMul(p, m, idx); break;
    case Kernel::QConv: elemQConv(p, m, idx); break;
    case Kernel::GatherElements: elemGatherElements(p, m, idx); break;
    case Kernel::GatherND: elemGatherND(p, m, idx); break;
    case Kernel::ScatterND: elemScatterND(p, m, idx); break;
    case Kernel::CumSum: elemCumSum(p, m, idx); break;
    case Kernel::NonZero: elemNonZero(p, m, idx); break;
    case Kernel::Random: elemRandom(p, m, idx); break;
    default: break;
    }
}

template <class T> void elemQuantize(const StepParams& p, const StepMemory<T>& m, uint32_t idx);
template <class T> void elemQMatMul(const StepParams& p, const StepMemory<T>& m, uint32_t idx);
template <class T> void elemQConv(const StepParams& p, const StepMemory<T>& m, uint32_t idx);

// CPU reference of one step: every output element in index order.
template <class T> inline void runStep(const StepParams& p, const StepMemory<T>& m) {
    auto loop = [&](auto&& f) { for (uint32_t i = 0; i < p.count; ++i) f(p, m, i); };
    switch (Kernel(p.kernel)) {
    case Kernel::Pointwise: loop(elemPointwise<T>); break;
    case Kernel::MatMul: loop(elemMatMul<T>); break;
    case Kernel::Conv: loop(elemConv<T>); break;
    case Kernel::ConvTranspose: loop(elemConvTranspose<T>); break;
    case Kernel::Pool: loop(elemPool<T>); break;
    case Kernel::RowStats: loop(elemRowStats<T>); break;
    case Kernel::RowApply: loop(elemRowApply<T>); break;
    case Kernel::Reduce: loop(elemReduce<T>); break;
    case Kernel::Copy: loop(elemCopy<T>); break;
    case Kernel::Gather: loop(elemGather<T>); break;
    case Kernel::Pad: loop(elemPad<T>); break;
    case Kernel::Resize: loop(elemResize<T>); break;
    case Kernel::LstmStep: loop(elemLstmStep<T>); break;
    case Kernel::GruStep: loop(elemGruStep<T>); break;
    case Kernel::Quantize: loop(elemQuantize<T>); break;
    case Kernel::QMatMul: loop(elemQMatMul<T>); break;
    case Kernel::QConv: loop(elemQConv<T>); break;
    case Kernel::GatherElements: loop(elemGatherElements<T>); break;
    case Kernel::GatherND: loop(elemGatherND<T>); break;
    case Kernel::ScatterND: loop(elemScatterND<T>); break;
    case Kernel::CumSum: loop(elemCumSum<T>); break;
    case Kernel::NonZero: loop(elemNonZero<T>); break;
    case Kernel::Random: loop(elemRandom<T>); break;
    default: break;
    }
}

// Catalog id of the GPU twin that runs a kernel (engine/compute/ComputeTwinCatalog.h).
inline constexpr const char* kernelTwinId(Kernel k) {
    switch (k) {
    case Kernel::MatMul: return "neural.gemm";
    case Kernel::Conv: case Kernel::ConvTranspose: return "neural.conv";
    case Kernel::Pointwise: case Kernel::Random: return "neural.pointwise";
    case Kernel::Pool: case Kernel::RowStats: case Kernel::RowApply: case Kernel::Reduce: case Kernel::CumSum: return "neural.reduce";
    case Kernel::Copy: case Kernel::Gather: case Kernel::Pad: case Kernel::Resize: case Kernel::GatherElements:
    case Kernel::GatherND: case Kernel::ScatterND: case Kernel::NonZero: return "neural.layout";
    case Kernel::LstmStep: case Kernel::GruStep: return "neural.recurrent";
    case Kernel::Quantize: return "neural.quantize";
    case Kernel::QMatMul: case Kernel::QConv: return "neural.int_gemm";
    default: return "";
    }
}

}  // namespace aiverse::neural

#include "NeuralQuant.h"
