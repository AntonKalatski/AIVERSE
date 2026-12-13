#pragma once
// AIVERSE XR · conversions shared by the native phone AR backends (roadmap xr-ar, stage X8).
//
// ARCore (engine/platform/android/ArCoreBackend.cpp, CMake AIVERSE_ARCORE) and ARKit
// (engine/platform/apple/ArKitBackend.mm, CMake AIVERSE_ARKIT) hand their raw values to these functions, so the
// part that decides what the game sees — poses, plane outlines and winding, light — is plain C++ tested on Linux
// (tests/xr/ar_native_mapping_tests.cpp). Both SDKs use the XR convention: metres, +Y up, the camera looks along −Z,
// and a plane's local +Y is its normal.
//
// GPU-TWIN: exempt — per-frame conversion of a handful of planes; no bulk computation.
#include "engine/xr/ArSession.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::xr {

// ARCore ArPose_getPoseRaw layout: qx, qy, qz, qw, tx, ty, tz.
inline XrPose arPoseFromArCoreRaw(const float raw[7]) {
    XrPose p;
    p.orientation = {raw[0], raw[1], raw[2], raw[3]};
    p.position = {raw[4], raw[5], raw[6]};
    p.valid = true;
    return p;
}
inline void arPoseToArCoreRaw(const XrPose& p, float raw[7]) {
    raw[0] = p.orientation.x; raw[1] = p.orientation.y; raw[2] = p.orientation.z; raw[3] = p.orientation.w;
    raw[4] = p.position.x; raw[5] = p.position.y; raw[6] = p.position.z;
}

// Rigid 4×4 transform, column-major (simd_float4x4 columns[0..3], OpenGL order): m[col * 4 + row].
inline XrPose arPoseFromColumnMajor(const float m[16]) {
    auto at = [&](int row, int col) { return m[col * 4 + row]; };
    const float m00 = at(0, 0), m11 = at(1, 1), m22 = at(2, 2);
    const float trace = m00 + m11 + m22;
    XrQuat q;
    if (trace > 0) {
        const float s = std::sqrt(trace + 1.0f) * 2;
        q = {(at(2, 1) - at(1, 2)) / s, (at(0, 2) - at(2, 0)) / s, (at(1, 0) - at(0, 1)) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2;
        q = {0.25f * s, (at(0, 1) + at(1, 0)) / s, (at(0, 2) + at(2, 0)) / s, (at(2, 1) - at(1, 2)) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2;
        q = {(at(0, 1) + at(1, 0)) / s, 0.25f * s, (at(1, 2) + at(2, 1)) / s, (at(0, 2) - at(2, 0)) / s};
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2;
        q = {(at(0, 2) + at(2, 0)) / s, (at(1, 2) + at(2, 1)) / s, 0.25f * s, (at(1, 0) - at(0, 1)) / s};
    }
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0) q = {q.x / n, q.y / n, q.z / n, q.w / n};
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    XrPose p;
    p.orientation = q;
    p.position = {at(0, 3), at(1, 3), at(2, 3)};
    p.valid = true;
    return p;
}
inline void arPoseToColumnMajor(const XrPose& p, float m[16]) {
    const auto x = lib::gameplay::enhanced::xrRotate(p.orientation, {1, 0, 0});
    const auto y = lib::gameplay::enhanced::xrRotate(p.orientation, {0, 1, 0});
    const auto z = lib::gameplay::enhanced::xrRotate(p.orientation, {0, 0, 1});
    const float c[16] = {x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, p.position.x, p.position.y, p.position.z, 1};
    std::copy(c, c + 16, m);
}

// ARKit camera transforms are in the sensor's landscape-right frame. Turn the camera about its view axis by the
// interface orientation (quarter turns counter-clockwise: 0 landscape right, 1 portrait, 2 landscape left,
// 3 portrait upside down) so its +Y is the screen's up.
inline XrPose arDisplayOrientedCamera(const XrPose& sensorCamera, int quarterTurns) {
    const int k = ((quarterTurns % 4) + 4) % 4;
    if (k == 0) return sensorCamera;
    const float a = float(k) * 1.5707963267948966f * 0.5f;
    const XrQuat r{0, 0, std::sin(a), std::cos(a)};   // about the camera's local +Z (towards the viewer)
    const XrQuat q = sensorCamera.orientation;
    XrPose out = sensorCamera;
    out.orientation = {q.w * r.x + q.x * r.w + q.y * r.z - q.z * r.y, q.w * r.y - q.x * r.z + q.y * r.w + q.z * r.x,
                       q.w * r.z + q.x * r.y - q.y * r.x + q.z * r.w, q.w * r.w - q.x * r.x - q.y * r.y - q.z * r.z};
    return out;
}

// Signed area in the plane's local XZ, by the engine's winding rule (positive = counter-clockwise seen from +Y with
// x right and z towards the viewer, i.e. the order ArSession.h expects).
inline float arPolygonWindingArea(const std::vector<ArVec2>& poly) {
    float a = 0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const ArVec2& p = poly[i];
        const ArVec2& q = poly[(i + 1) % poly.size()];
        a += p.x * q.z - q.x * p.z;
    }
    return -0.5f * a;
}
inline void arNormalizeWinding(std::vector<ArVec2>& poly) {
    if (poly.size() >= 3 && arPolygonWindingArea(poly) < 0) std::reverse(poly.begin(), poly.end());
}

// A plane from SDK values. `xz` holds local (x, z) pairs; `centreOffset` is ARKit's plane centre in the anchor's local
// frame (zero for ARCore, whose centre pose is already the centre). The outline is re-centred and normalised.
inline ArPlaneState arPlaneFromNative(std::uint64_t id, ArPlaneKind kind, const XrPose& anchorPose, const float* xz,
                                      int points, float extentX, float extentZ, XrVec3 centreOffset = {},
                                      ArTracking tracking = ArTracking::Tracking) {
    ArPlaneState p;
    p.id = id;
    p.kind = kind;
    p.tracking = tracking;
    p.extentX = extentX;
    p.extentZ = extentZ;
    p.pose = anchorPose;
    const auto off = lib::gameplay::enhanced::xrRotate(anchorPose.orientation, centreOffset);
    p.pose.position = {anchorPose.position.x + off.x, anchorPose.position.y + off.y, anchorPose.position.z + off.z};
    p.polygon.reserve(std::size_t(std::max(points, 0)));
    for (int i = 0; i < points; ++i) p.polygon.push_back({xz[2 * i] - centreOffset.x, xz[2 * i + 1] - centreOffset.z});
    arNormalizeWinding(p.polygon);
    return p;
}

// ARCore ambient intensity (pixel intensity, 0.466 = middle grey) and colour correction (gamma space).
inline ArLightEstimate arLightFromArCore(float pixelIntensity, const float colourCorrection[4]) {
    ArLightEstimate l;
    l.valid = true;
    l.intensity = std::max(0.0f, pixelIntensity / 0.466f);
    for (int i = 0; i < 3; ++i) l.colour[i] = std::pow(std::clamp(colourCorrection[i], 0.0f, 4.0f), 2.2f);
    const float m = std::max({l.colour[0], l.colour[1], l.colour[2]});
    if (m > 0) for (float& c : l.colour) c /= m;
    return l;
}

// Kelvin to a linear RGB tint, brightest channel 1 (approximation of the black-body curve, 1000–40000 K).
inline void arKelvinToLinear(float kelvin, float out[3]) {
    const double t = std::clamp(double(kelvin), 1000.0, 40000.0) / 100.0;
    double r, g, b;
    if (t <= 66) { r = 255; g = 99.4708025861 * std::log(t) - 161.1195681661; }
    else { r = 329.698727446 * std::pow(t - 60, -0.1332047592); g = 288.1221695283 * std::pow(t - 60, -0.0755148492); }
    if (t >= 66) b = 255;
    else if (t <= 19) b = 0;
    else b = 138.5177312231 * std::log(t - 10) - 305.0447927307;
    const double c[3] = {std::clamp(r, 0.0, 255.0) / 255.0, std::clamp(g, 0.0, 255.0) / 255.0, std::clamp(b, 0.0, 255.0) / 255.0};
    double m = 0;
    for (int i = 0; i < 3; ++i) { out[i] = float(std::pow(c[i], 2.2)); m = std::max(m, double(out[i])); }
    if (m > 0) for (int i = 0; i < 3; ++i) out[i] = float(out[i] / m);
}

// ARKit ambient intensity (lumens, 1000 = neutral) and colour temperature (Kelvin, 6500 = neutral white).
inline ArLightEstimate arLightFromArKit(float ambientIntensity, float colourTemperature) {
    ArLightEstimate l;
    l.valid = true;
    l.intensity = std::max(0.0f, ambientIntensity / 1000.0f);
    arKelvinToLinear(colourTemperature, l.colour);
    return l;
}

} // namespace aiverse::xr
