// Numeric-mode aware comparisons for tests (docs/numeric-mode.md). In the deterministic build results are compared
// bit for bit, as before; in the float build the same expectation holds within a stated tolerance, and golden hashes
// of simulation results (which only the deterministic build reproduces) are skipped.
#pragma once
#include "engine/core/Fixed.h"
#include <cmath>

namespace aiverse::test {

// a == b in the deterministic mode; |a - b| <= tol (absolute, plus relative to |b|) in the float mode.
inline bool realNear(Real a, Real b, double tol = 1e-9) {
    if constexpr (kDeterministicSimulation) return a == b;
    const double d = std::fabs(a.toDouble() - b.toDouble());
    return d <= tol + tol * std::fabs(b.toDouble());
}
inline bool vecNear(Vec3 a, Vec3 b, double tol = 1e-9) {
    return realNear(a.x, b.x, tol) && realNear(a.y, b.y, tol) && realNear(a.z, b.z, tol);
}
inline bool vecNear(Vec2 a, Vec2 b, double tol = 1e-9) { return realNear(a.x, b.x, tol) && realNear(a.y, b.y, tol); }
// A golden value recorded from the deterministic build: checked there, accepted in the float build.
template <class T, class U> inline bool goldenEq(const T& actual, const U& golden) {
    if constexpr (kDeterministicSimulation) return actual == golden;
    (void)actual; (void)golden;
    return true;
}

// Float-mode parity of an integer (Q16) GPU twin with the double CPU reference: discrete outcomes (cells, rectangles,
// node ids) may flip where a query sits within rounding of a border, values agree within a tolerance. A tally counts
// the cases that agree and passes when at most `fraction` of them differ.
struct TwinTally {
    size_t compared = 0, differ = 0;
    void add(bool agrees) { ++compared; differ += !agrees; }
    bool ok(double fraction = 0.01) const { return compared > 0 && double(differ) <= fraction * double(compared); }
};

} // namespace aiverse::test
