// Deterministic fixed-point trigonometry (simulation-safe). Angles are in TURNS (1.0 = 360 degrees,
// 0.25 = 90 degrees) so no irrational constant enters the simulation. Tables were generated offline
// (see the comment in FixedMath.cpp) and are embedded as integers: identical on every platform.
#pragma once
#include "Fixed.h"

namespace aiverse {

Fixed fxSinTurns(Fixed turns);           // |error| <= 2 raw units (Q16)
Fixed fxCosTurns(Fixed turns);
Fixed fxTanTurns(Fixed turns);           // undefined at +-0.25 (returns a large value of the right sign)
Fixed fxAtan2Turns(Fixed y, Fixed x);    // (-0.5, 0.5], atan2(0,0) = 0; CORDIC, |error| <= 2 raw units
Fixed fxAsinTurns(Fixed v);              // [-0.25, 0.25], v clamped to [-1, 1]
Fixed fxAcosTurns(Fixed v);              // [0, 0.5]

// Unit vector helpers (fixed-point, deterministic).
FxVec3 fxNormalize(FxVec3 v);            // zero vector -> zero vector
FxVec3 fxCross(FxVec3 a, FxVec3 b);

// Float numeric mode (FloatReal, see Fixed.h): the same functions on native double math, same conventions (turns,
// atan2(0,0) = 0, asin/acos clamp). Not bit-identical across machines; GPU twins compare them by tolerance.
namespace detail { inline constexpr double kTurn = 6.283185307179586476925286766559; }
inline FloatReal fxSinTurns(FloatReal t) { return FloatReal::fromDouble(std::sin(t.v * detail::kTurn)); }
inline FloatReal fxCosTurns(FloatReal t) { return FloatReal::fromDouble(std::cos(t.v * detail::kTurn)); }
inline FloatReal fxTanTurns(FloatReal t) { return FloatReal::fromDouble(std::tan(t.v * detail::kTurn)); }
inline FloatReal fxAtan2Turns(FloatReal y, FloatReal x) {
    if (y.v == 0.0 && x.v == 0.0) return {};
    const double a = std::atan2(y.v, x.v) / detail::kTurn;
    return FloatReal::fromDouble(a <= -0.5 ? 0.5 : a);  // (-0.5, 0.5] like the fixed-point CORDIC
}
inline FloatReal fxAsinTurns(FloatReal v) { return FloatReal::fromDouble(std::asin(v.v < -1.0 ? -1.0 : v.v > 1.0 ? 1.0 : v.v) / detail::kTurn); }
inline FloatReal fxAcosTurns(FloatReal v) { return FloatReal::fromDouble(std::acos(v.v < -1.0 ? -1.0 : v.v > 1.0 ? 1.0 : v.v) / detail::kTurn); }
inline FloatVec3 fxNormalize(FloatVec3 v) {
    const FloatReal l = v.length();
    if (l.v == 0.0) return FloatVec3{};
    return v / l;
}
inline FloatVec3 fxCross(FloatVec3 a, FloatVec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

} // namespace aiverse
