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

// ---- Camera picture ----------------------------------------------------------------------------------------
// The affine map that sends the view corners (0,0), (1,0), (0,1) to the given image points (u0,v0, u1,v1, u2,v2):
// ARCore reports them through ArFrame_transformCoordinates2d(VIEW_NORMALIZED -> IMAGE_NORMALIZED).
inline ArUvTransform arUvTransformFromCorners(const float image[6]) {
    ArUvTransform t;
    t.a = image[2] - image[0]; t.b = image[3] - image[1];
    t.c = image[4] - image[0]; t.d = image[5] - image[1];
    t.tx = image[0]; t.ty = image[1];
    return t;
}
// Inverse map (ARKit's displayTransform goes image -> view; the background needs view -> image).
inline ArUvTransform arUvTransformInverse(const ArUvTransform& t) {
    const float det = t.a * t.d - t.b * t.c;
    if (std::abs(det) < 1e-12f) return {};
    ArUvTransform r;
    r.a = t.d / det; r.b = -t.b / det; r.c = -t.c / det; r.d = t.a / det;
    r.tx = -(r.a * t.tx + r.c * t.ty);
    r.ty = -(r.b * t.tx + r.d * t.ty);
    return r;
}

// Copies SDK planes into ArCameraImage's packed layout. Chroma comes either interleaved (ARKit 420f plane 1:
// cb = base, cr = base + 1, pixel stride 2) or as two planes with their own pixel stride (ARCore YUV_420_888).
inline bool arPackYuv420(ArCameraImage& out, int width, int height, const std::uint8_t* y, int yRowStride,
                         const std::uint8_t* cb, const std::uint8_t* cr, int cRowStride, int cPixelStride) {
    if (width < 2 || height < 2 || !y || !cb || !cr || yRowStride < width || cPixelStride < 1) return false;
    out.width = width;
    out.height = height;
    out.luma.resize(std::size_t(width) * height);
    for (int r = 0; r < height; ++r)
        std::copy(y + std::size_t(r) * yRowStride, y + std::size_t(r) * yRowStride + width, out.luma.begin() + std::size_t(r) * width);
    const int cw = width / 2, ch = height / 2;
    out.chroma.resize(std::size_t(cw) * ch * 2);
    for (int r = 0; r < ch; ++r)
        for (int c = 0; c < cw; ++c) {
            const std::size_t src = std::size_t(r) * cRowStride + std::size_t(c) * cPixelStride;
            out.chroma[(std::size_t(r) * cw + c) * 2] = cb[src];
            out.chroma[(std::size_t(r) * cw + c) * 2 + 1] = cr[src];
        }
    return true;
}

// Reference of the background shader (tests): the display colour (sRGB, 0..1) at a view point, nearest sample,
// full-range BT.601 YCbCr -> RGB. Outside the image: black.
inline void arCameraRgb(const ArCameraImage& img, float viewU, float viewV, float rgb[3]) {
    rgb[0] = rgb[1] = rgb[2] = 0;
    if (!img.valid()) return;
    const ArUv uv = img.viewToImage.apply(viewU, viewV);
    if (uv.u < 0 || uv.u > 1 || uv.v < 0 || uv.v > 1) return;
    const int x = std::min(img.width - 1, int(uv.u * float(img.width)));
    const int y = std::min(img.height - 1, int(uv.v * float(img.height)));
    const float Y = float(img.luma[std::size_t(y) * img.width + x]) / 255.0f;
    const std::size_t ci = (std::size_t(y / 2) * (img.width / 2) + std::size_t(x / 2)) * 2;
    const float cb = float(img.chroma[ci]) / 255.0f - 0.5f, cr = float(img.chroma[ci + 1]) / 255.0f - 0.5f;
    rgb[0] = std::clamp(Y + 1.402f * cr, 0.0f, 1.0f);
    rgb[1] = std::clamp(Y - 0.344136f * cb - 0.714136f * cr, 0.0f, 1.0f);
    rgb[2] = std::clamp(Y + 1.772f * cb, 0.0f, 1.0f);
}

// ---- Camera frustum and depth occlusion (X8f) -------------------------------------------------------------
// The view frustum from an SDK projection matrix, column-major (m[col * 4 + row], OpenGL layout: ARCore
// ArCamera_getProjectionMatrix, ARKit projectionMatrixForOrientation:viewportSize:zNear:zFar:). ndc.x =
// m00·(x/−z) − m02, so the slope at ndc ±1 is (±1 + m02) / m00; the same for y with m11, m12.
inline ArFov arFovFromProjection(const float m[16]) {
    ArFov f;
    const float m00 = m[0], m11 = m[5], m02 = m[8], m12 = m[9];
    if (!(m00 > 0) || !(m11 > 0)) return f;
    f.left = (-1 + m02) / m00;
    f.right = (1 + m02) / m00;
    f.down = (-1 + m12) / m11;
    f.up = (1 + m12) / m11;
    f.valid = f.left < 0 && f.right > 0 && f.down < 0 && f.up > 0;
    return f;
}

// Window depth (0..1) of a point `metres` in front of the camera for render::Camera's projection
// (mat4::perspective / mat4::frustum: same depth rows) with these clip planes. `zeroToOne` = DeviceInfo::
// clipDepthZeroToOne (Vulkan, Metal, WebGPU); otherwise GL's −1..1 mapped to 0..1. 1 = unknown or beyond far.
inline float arDepthToWindow(float metres, float zNear, float zFar, bool zeroToOne) {
    if (!(metres > 0) || !(zFar > zNear) || !(zNear > 0)) return 1.0f;
    const float a = zeroToOne ? zFar / (zNear - zFar) : (zFar + zNear) / (zNear - zFar);
    const float b = zeroToOne ? zNear * zFar / (zNear - zFar) : 2 * zFar * zNear / (zNear - zFar);
    const float ndc = (a * -metres + b) / metres;
    const float w = zeroToOne ? ndc : ndc * 0.5f + 0.5f;
    return std::clamp(w, 0.0f, 1.0f);
}

// ARCore DEPTH16 (ArFrame_acquireDepthImage16Bits): unsigned millimetres, 0 = unknown.
inline bool arDepthFromMillimetres(ArDepthImage& out, int width, int height, const std::uint16_t* mm, int rowStrideBytes) {
    if (width <= 0 || height <= 0 || !mm || rowStrideBytes < width * 2) return false;
    out.width = width; out.height = height;
    out.metres.resize(std::size_t(width) * height);
    out.confidence.clear();
    for (int y = 0; y < height; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(reinterpret_cast<const std::uint8_t*>(mm) + std::size_t(y) * rowStrideBytes);
        for (int x = 0; x < width; ++x) out.metres[std::size_t(y) * width + x] = float(row[x]) * 0.001f;
    }
    return true;
}

// Drops samples below `minConfidence` (0 keeps all) and non-finite ones: they become unknown (0). The
// background uploads the result, so this is the reference of what the occlusion shader sees.
inline void arDepthFilter(ArDepthImage& d, std::uint8_t minConfidence) {
    for (std::size_t i = 0; i < d.metres.size(); ++i) {
        float& m = d.metres[i];
        if (!std::isfinite(m) || m < 0 || (!d.confidence.empty() && d.confidence[i] < minConfidence)) m = 0;
    }
}

// Reference of the occlusion shader: the real-world depth at a view point (nearest sample), 0 = unknown.
inline float arDepthAt(const ArDepthImage& d, float viewU, float viewV) {
    if (!d.valid()) return 0;
    const ArUv uv = d.viewToDepth.apply(viewU, viewV);
    if (uv.u < 0 || uv.u > 1 || uv.v < 0 || uv.v > 1) return 0;
    const int x = std::min(d.width - 1, int(uv.u * float(d.width)));
    const int y = std::min(d.height - 1, int(uv.v * float(d.height)));
    return d.metres[std::size_t(y) * d.width + x];
}

// True when the real world at this view point is nearer than a virtual surface `sceneMetres` away (the camera
// picture shows there instead of the 3D scene).
inline bool arOccludes(const ArDepthImage& d, float viewU, float viewV, float sceneMetres) {
    const float real = arDepthAt(d, viewU, viewV);
    return real > 0 && real < sceneMetres;
}

} // namespace aiverse::xr
