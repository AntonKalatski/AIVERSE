// Simulation numbers: deterministic fixed point (Fixed) and the per-project simulation scalar (Real).
//
// Fixed is Q47.16 stored in int64: bit-identical on every CPU, compiler and WASM, as lockstep, rollback over inputs
// and cross-machine replays/checksums need. Fixed point is optional per project (owner rule 2026-12-12,
// docs/agents/contracts/architecture-common.md, GPU twin section): the build-time numeric mode picks what Real is.
//   deterministic (AIVERSE_NUMERIC_FLOAT=0, default until the staged migration ends): Real = Fixed
//   float         (AIVERSE_NUMERIC_FLOAT=1, CMake AIVERSE_NUMERIC_MODE=float):       Real = FloatReal (double)
// Shared simulation algorithms are written against Real / Vec2 / Vec3 and never touch Fixed::raw, kFracBits or
// kOne (tools/numeric/check_numeric_mode.py keeps that debt shrinking). Use Fixed by name only where a value must
// stay deterministic in every mode (network input quantization, data hashes). Use bits() to hash a value.
#pragma once
#include <bit>
#include <cmath>
#include <cstdint>
#include <compare>
#include <limits>
#include <string>
#include "NumericMode.h"

namespace aiverse {

namespace detail {
// Portable signed 64x64 -> 128 multiply, then shift right by `shift` with round-half-up.
// Rounding (instead of truncation) keeps per-tick accumulations like growth*dt unbiased.
// Works on MSVC (no __int128), GCC, Clang, Emscripten; both paths are bit-identical.
inline int64_t mulShift(int64_t a, int64_t b, int shift) {
    const uint64_t half = uint64_t(1) << (shift - 1);
#if defined(__SIZEOF_INT128__) && !defined(AIVERSE_FORCE_PORTABLE_MUL)
    __extension__ typedef __int128 i128;
    i128 p = static_cast<i128>(a) * b + static_cast<i128>(half);
    return static_cast<int64_t>(p >> shift);
#else
    const bool neg = (a < 0) != (b < 0);
    uint64_t ua = a < 0 ? 0ull - static_cast<uint64_t>(a) : static_cast<uint64_t>(a);
    uint64_t ub = b < 0 ? 0ull - static_cast<uint64_t>(b) : static_cast<uint64_t>(b);
    uint64_t aLo = ua & 0xffffffffull, aHi = ua >> 32;
    uint64_t bLo = ub & 0xffffffffull, bHi = ub >> 32;
    uint64_t ll = aLo * bLo, lh = aLo * bHi, hl = aHi * bLo, hh = aHi * bHi;
    uint64_t mid = (ll >> 32) + (lh & 0xffffffffull) + (hl & 0xffffffffull);
    uint64_t lo = (ll & 0xffffffffull) | (mid << 32);
    uint64_t hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    if (neg) { // two's complement negate 128-bit
        lo = ~lo + 1; hi = ~hi + (lo == 0 ? 1 : 0);
    }
    { uint64_t nlo = lo + half; hi += (nlo < lo) ? 1 : 0; lo = nlo; } // + half with carry
    // arithmetic shift of (hi:lo) right by shift (0 < shift < 64)
    uint64_t r = (lo >> shift) | (hi << (64 - shift));
    return static_cast<int64_t>(r);
#endif
}
} // namespace detail

struct Fixed {
    static constexpr int kFracBits = 16;
    static constexpr int64_t kOne = int64_t(1) << kFracBits;

    int64_t raw = 0;

    constexpr Fixed() = default;
    static constexpr Fixed fromRaw(int64_t r) { Fixed f; f.raw = r; return f; }
    static constexpr Fixed fromInt(int64_t i) { return fromRaw(i * kOne); }
    // num/den evaluated with integer math only (safe for data loading and constants)
    static constexpr Fixed fromRatio(int64_t num, int64_t den) {
        if (den < 0) { num = -num; den = -den; }
        const int64_t n = num * kOne;
        return fromRaw(n >= 0 ? (n + den / 2) / den : -((-n + den / 2) / den)); // round to nearest
    }
    // Parse decimal string ("1.25", "-3", "0.5") without touching floating point.
    static Fixed parse(const std::string& s, bool* ok = nullptr);

    // Value bits for hashing and checksums (the raw Q47.16 integer).
    constexpr uint64_t bits() const { return static_cast<uint64_t>(raw); }

    constexpr int64_t toInt() const { return raw >= 0 ? raw >> kFracBits : -((-raw) >> kFracBits); } // truncate toward 0
    constexpr int64_t floorInt() const { return raw >> kFracBits; }
    // For rendering/debug only. Never feed back into the simulation.
    double toDouble() const { return static_cast<double>(raw) / static_cast<double>(kOne); }
    std::string toString() const;

    constexpr Fixed operator-() const { return fromRaw(-raw); }
    constexpr Fixed operator+(Fixed o) const { return fromRaw(raw + o.raw); }
    constexpr Fixed operator-(Fixed o) const { return fromRaw(raw - o.raw); }
    Fixed operator*(Fixed o) const { return fromRaw(detail::mulShift(raw, o.raw, kFracBits)); }
    Fixed operator/(Fixed o) const;
    constexpr Fixed operator*(int64_t i) const { return fromRaw(raw * i); }
    constexpr Fixed operator/(int64_t i) const { return fromRaw(raw / i); }

    Fixed& operator+=(Fixed o) { raw += o.raw; return *this; }
    Fixed& operator-=(Fixed o) { raw -= o.raw; return *this; }
    Fixed& operator*=(Fixed o) { *this = *this * o; return *this; }
    Fixed& operator/=(Fixed o) { *this = *this / o; return *this; }

    constexpr auto operator<=>(const Fixed&) const = default;
};

inline constexpr Fixed fxAbs(Fixed a) { return a.raw < 0 ? -a : a; }
inline constexpr Fixed fxMin(Fixed a, Fixed b) { return a < b ? a : b; }
inline constexpr Fixed fxMax(Fixed a, Fixed b) { return a < b ? b : a; }
inline constexpr Fixed fxClamp(Fixed v, Fixed lo, Fixed hi) { return fxMin(fxMax(v, lo), hi); }
Fixed fxSqrt(Fixed a);

// Floating-point simulation scalar of the float numeric mode. Same interface as Fixed (fromRatio, fromInt, parse,
// toInt, floorInt, toDouble, toString, arithmetic, comparisons, bits()) so migrated code compiles in both modes; it
// has no raw / kFracBits / kOne on purpose. A Fixed converts implicitly (exact: every Fixed value is a double);
// the way back is explicit (toFixed, rounds to nearest). Division by zero saturates like Fixed.
struct FloatReal {
    double v = 0.0;

    constexpr FloatReal() = default;
    constexpr FloatReal(Fixed f) : v(static_cast<double>(f.raw) / static_cast<double>(Fixed::kOne)) {}
    static constexpr FloatReal fromDouble(double d) { FloatReal r; r.v = d; return r; }
    static constexpr FloatReal fromInt(int64_t i) { return fromDouble(static_cast<double>(i)); }
    static constexpr FloatReal fromRatio(int64_t num, int64_t den) {
        return fromDouble(static_cast<double>(num) / static_cast<double>(den));
    }
    // Decimal string ("1.25", "-3", "0.5"), the same grammar as Fixed::parse (no exponent, no locale).
    static FloatReal parse(const std::string& s, bool* ok = nullptr);

    constexpr uint64_t bits() const { return std::bit_cast<uint64_t>(v == 0.0 ? 0.0 : v); } // -0 hashes as +0
    constexpr int64_t toInt() const { return static_cast<int64_t>(v); }                 // truncate toward 0
    int64_t floorInt() const { return static_cast<int64_t>(std::floor(v)); }
    constexpr double toDouble() const { return v; }
    Fixed toFixed() const { return Fixed::fromRaw(static_cast<int64_t>(std::llround(v * static_cast<double>(Fixed::kOne)))); }
    std::string toString() const;

    constexpr FloatReal operator-() const { return fromDouble(-v); }
    friend constexpr FloatReal operator+(FloatReal a, FloatReal b) { return fromDouble(a.v + b.v); }
    friend constexpr FloatReal operator-(FloatReal a, FloatReal b) { return fromDouble(a.v - b.v); }
    friend constexpr FloatReal operator*(FloatReal a, FloatReal b) { return fromDouble(a.v * b.v); }
    friend constexpr FloatReal operator/(FloatReal a, FloatReal b) {
        if (b.v == 0.0) return fromDouble(a.v >= 0.0 ? std::numeric_limits<double>::max() : -std::numeric_limits<double>::max());
        return fromDouble(a.v / b.v);
    }
    friend constexpr FloatReal operator*(FloatReal a, int64_t i) { return fromDouble(a.v * static_cast<double>(i)); }
    friend constexpr FloatReal operator/(FloatReal a, int64_t i) { return a / fromInt(i); }

    FloatReal& operator+=(FloatReal o) { v += o.v; return *this; }
    FloatReal& operator-=(FloatReal o) { v -= o.v; return *this; }
    FloatReal& operator*=(FloatReal o) { v *= o.v; return *this; }
    FloatReal& operator/=(FloatReal o) { *this = *this / o; return *this; }

    friend constexpr bool operator==(FloatReal a, FloatReal b) { return a.v == b.v; }
    friend constexpr std::partial_ordering operator<=>(FloatReal a, FloatReal b) { return a.v <=> b.v; }
};

inline constexpr FloatReal fxAbs(FloatReal a) { return a.v < 0.0 ? -a : a; }
inline constexpr FloatReal fxMin(FloatReal a, FloatReal b) { return a < b ? a : b; }
inline constexpr FloatReal fxMax(FloatReal a, FloatReal b) { return a < b ? b : a; }
inline constexpr FloatReal fxClamp(FloatReal v, FloatReal lo, FloatReal hi) { return fxMin(fxMax(v, lo), hi); }
inline FloatReal fxSqrt(FloatReal a) { return a.v <= 0.0 ? FloatReal{} : FloatReal::fromDouble(std::sqrt(a.v)); }

#if AIVERSE_NUMERIC_FLOAT
using Real = FloatReal;
#else
using Real = Fixed;
#endif

// Integer literal of the simulation scalar: 3_fx is Real::fromInt(3) in either mode (Fixed in deterministic builds).
constexpr Real operator""_fx(unsigned long long v) { return Real::fromInt(static_cast<int64_t>(v)); }

// Q16 quantization bridge (both modes). Some algorithms work on integers on purpose: hash keys and vertex welding,
// centimetre grids, exact geometric predicates, integer GPU-twin buffers (GpuFixedPoint.h), network quantization.
// They read a Real as a Q16 integer with q16() and build one back with fromQ16(). In the deterministic mode these
// are exactly Fixed::raw / Fixed::fromRaw (no generated code changes); in the float mode the value is rounded to the
// nearest 1/65536 at that boundary only, so the integer algorithm sees the same kind of input in both modes.
// New simulation code prefers Real arithmetic; tools/numeric/check_numeric_mode.py counts q16 bridge sites too.
inline constexpr int kQ16FracBits = Fixed::kFracBits;
inline constexpr int64_t kQ16One = Fixed::kOne;
inline constexpr int64_t q16(Fixed f) { return f.raw; }
inline constexpr int64_t q16(FloatReal f) {
    const double s = f.v * static_cast<double>(kQ16One);
    constexpr double kMax = 9.2e18;  // saturate: bounds checks on out-of-range values must not overflow
    if (!(s == s)) return 0;         // NaN
    if (s >= kMax) return static_cast<int64_t>(kMax);
    if (s <= -kMax) return -static_cast<int64_t>(kMax);
    return s >= 0.0 ? static_cast<int64_t>(s + 0.5) : -static_cast<int64_t>(-s + 0.5);
}
inline constexpr Real fromQ16(int64_t q) {
#if AIVERSE_NUMERIC_FLOAT
    return FloatReal::fromDouble(static_cast<double>(q) / static_cast<double>(kQ16One));
#else
    return Fixed::fromRaw(q);
#endif
}
// Inverse of bits(): rebuilds a Real of this build's mode from its value bits (snapshots of script values etc.).
inline constexpr Real realFromBits(uint64_t b) {
#if AIVERSE_NUMERIC_FLOAT
    return FloatReal::fromDouble(std::bit_cast<double>(b));
#else
    return Fixed::fromRaw(static_cast<int64_t>(b));
#endif
}

// True when the value is a whole number (exact in both modes).
inline constexpr bool isWhole(Fixed f) { return (f.raw & (Fixed::kOne - 1)) == 0; }
inline bool isWhole(FloatReal f) { return std::floor(f.v) == f.v; }

// Boundary from floating-point data (render, import, authoring) into the simulation scalar: Q16 rounding to nearest
// in the deterministic mode (the platform's double must be exact there, as for any such boundary), exact in float.
inline Real realFromDouble(double d) {
#if AIVERSE_NUMERIC_FLOAT
    return FloatReal::fromDouble(d);
#else
    return Fixed::fromRaw(static_cast<int64_t>(std::llround(d * static_cast<double>(Fixed::kOne))));
#endif
}

template <class S>
struct BasicVec2 {
    S x, y;
    constexpr BasicVec2 operator+(BasicVec2 o) const { return {x + o.x, y + o.y}; }
    constexpr BasicVec2 operator-(BasicVec2 o) const { return {x - o.x, y - o.y}; }
    BasicVec2 operator*(S s) const { return {x * s, y * s}; }
    BasicVec2 operator/(S s) const { return {x / s, y / s}; }
    BasicVec2& operator+=(BasicVec2 o) { x += o.x; y += o.y; return *this; }
    S dot(BasicVec2 o) const { return x * o.x + y * o.y; }
    S lengthSq() const { return dot(*this); }
    S length() const { return fxSqrt(lengthSq()); }
    constexpr bool operator==(const BasicVec2&) const = default;
};

// Simulation space is 3D: X/Z ground plane, Y up (height for terrain, air units, projectiles).
template <class S>
struct BasicVec3 {
    S x, y, z;
    constexpr BasicVec3 operator+(BasicVec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr BasicVec3 operator-(BasicVec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    BasicVec3 operator*(S s) const { return {x * s, y * s, z * s}; }
    BasicVec3 operator/(S s) const { return {x / s, y / s, z / s}; }
    BasicVec3& operator+=(BasicVec3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    S dot(BasicVec3 o) const { return x * o.x + y * o.y + z * o.z; }
    S lengthSq() const { return dot(*this); }
    S length() const { return fxSqrt(lengthSq()); }
    BasicVec2<S> xz() const { return {x, z}; }
    constexpr bool operator==(const BasicVec3&) const = default;
};

using Vec2 = BasicVec2<Real>;     // simulation vectors: follow the numeric mode
using Vec3 = BasicVec3<Real>;
using FxVec2 = BasicVec2<Fixed>;  // always deterministic (same types as Vec2/Vec3 in the deterministic mode)
using FxVec3 = BasicVec3<Fixed>;
using FloatVec2 = BasicVec2<FloatReal>;
using FloatVec3 = BasicVec3<FloatReal>;

// Move `from` toward `to` by at most `step`. Returns true if destination reached.
bool moveTowards(FxVec3& from, FxVec3 to, Fixed step);
inline bool moveTowards(FloatVec3& from, FloatVec3 to, FloatReal step) {
    const FloatVec3 d = to - from;
    const FloatReal dist = d.length();
    if (dist <= step || dist.v == 0.0) { from = to; return true; }
    from += d * (step / dist);
    return false;
}

} // namespace aiverse
