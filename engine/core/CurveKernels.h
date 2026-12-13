#pragma once
// Scalar-generic cubic curve kernels shared by the deterministic curves (FixedCurves.h, Q47.16 Fixed / Real) and
// presentation curves (float: animation paths, editor splines). One formula body per curve, so the fixed-point and
// float variants cannot drift apart. The kernels do no range checks: FixedCurves.h keeps the overflow guards that only
// the fixed representation needs.
//
// Requirements on S: copyable, + - * between S values, S * int, comparison, and CurveScalar<S> below.
// Requirements on V: V + V, V - V, V * S, V / S.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace aiverse {

template<class S, class = void> struct CurveScalar {
    // Fixed, FloatReal and other Real-like types.
    static S fromInt(int64_t i) { return S::fromInt(i); }
};
template<class S> struct CurveScalar<S, std::enable_if_t<std::is_floating_point_v<S>>> {
    static S fromInt(int64_t i) { return static_cast<S>(i); }
};

template<class S> inline S curveClamp01(S t) {
    const S zero = CurveScalar<S>::fromInt(0), one = CurveScalar<S>::fromInt(1);
    return t < zero ? zero : (one < t ? one : t);
}

// Cubic Hermite: endpoints a, b with tangents ta, tb; t clamped to [0, 1].
template<class V, class S> inline V curveHermite(V a, V b, V ta, V tb, S t) {
    const S one = CurveScalar<S>::fromInt(1);
    t = curveClamp01(t);
    const S t2 = t * t, t3 = t2 * t;
    return a * (t3 * 2 - t2 * 3 + one) + ta * (t3 - t2 * 2 + t) + b * (t2 * 3 - t3 * 2) + tb * (t3 - t2);
}

// d/dt of curveHermite.
template<class V, class S> inline V curveHermiteDerivative(V a, V b, V ta, V tb, S t) {
    const S one = CurveScalar<S>::fromInt(1);
    t = curveClamp01(t);
    const S t2 = t * t;
    return a * (t2 * 6 - t * 6) + ta * (t2 * 3 - t * 4 + one) + b * (t * 6 - t2 * 6) + tb * (t2 * 3 - t * 2);
}

// Uniform Catmull-Rom through b (t = 0) and c (t = 1). `half` is 1/2 in S; callers pass their exact constant
// (Fixed::fromRatio(1, 2) or 0.5f) so the fixed and float results keep their established rounding.
template<class V, class S> inline V curveCatmullRom(V a, V b, V c, V d, S t, S half) {
    return curveHermite(b, c, (c - a) * half, (d - b) * half, t);
}
template<class V, class S> inline V curveCatmullRomDerivative(V a, V b, V c, V d, S t, S half) {
    return curveHermiteDerivative(b, c, (c - a) * half, (d - b) * half, t);
}

// Uniform Catmull-Rom in the expanded polynomial form, TIMES TWO:
//   2b + (c - a) t + (2a - 5b + 4c - d) t^2 + (3b - a - 3c + d) t^3
// Callers apply the final halving their own way (Fixed `/ 2`, `half *`, float `0.5f *`) so every existing result
// keeps its exact rounding; t2 = t * t and t3 = t2 * t are passed in because callers already hold them.
template<class V, class S> inline V curveCatmullRomPoly2(V a, V b, V c, V d, S t, S t2, S t3) {
    return b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t2 + (b * 3 - a - c * 3 + d) * t3;
}

// Uniform Catmull-Rom in Horner form: b + half t (c - a + t (2a - 5b + 4c - d + t (3 (b - c) + d - a))).
// Same curve as curveCatmullRom; a separate body because float callers (bicubic height synthesis) depend on this
// exact operation order.
template<class V, class S> inline V curveCatmullRomHorner(V a, V b, V c, V d, S t, S half) {
    return b + half * t * (c - a + t * (a * 2 - b * 5 + c * 4 - d + t * ((b - c) * 3 + d - a)));
}

// Uniform cubic B-spline segment with control points a..d.
template<class V, class S> inline V curveUniformBSpline(V a, V b, V c, V d, S t) {
    const S one = CurveScalar<S>::fromInt(1);
    t = curveClamp01(t);
    const S t2 = t * t, t3 = t2 * t, u = one - t;
    return (a * (u * u * u) + b * (t3 * 3 - t2 * 6 + CurveScalar<S>::fromInt(4)) +
            c * (t3 * (-3) + t2 * 3 + t * 3 + one) + d * t3) /
           CurveScalar<S>::fromInt(6);
}

// Inverse of a cumulative arc-length table sampled at uniform parameters i / (n - 1): the parameter in [0, 1] at
// which the curve has travelled `distance`. The table must start at zero and be non-decreasing (callers validate).
template<class S> inline S curveArcParameter(const std::vector<S>& a, S distance) {
    const S zero = CurveScalar<S>::fromInt(0), one = CurveScalar<S>::fromInt(1);
    if (!(zero < distance) || !(zero < a.back())) return zero;
    if (!(distance < a.back())) return one;
    auto i = size_t(std::lower_bound(a.begin(), a.end(), distance) - a.begin());
    auto t = (distance - a[i - 1]) / (a[i] - a[i - 1]);
    return (CurveScalar<S>::fromInt(int64_t(i - 1)) + t) / CurveScalar<S>::fromInt(int64_t(a.size() - 1));
}

} // namespace aiverse
