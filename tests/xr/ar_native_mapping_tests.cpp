// AIVERSE XR stage X8: conversions shared by the native ARCore / ARKit backends — raw and column-major poses, the
// display-oriented ARKit camera, plane outline winding and centring, the ARCore / ARKit light estimates, and the
// desktop stub of makeNativeArBackend. X8f: the camera frustum from SDK projections, real-world depth (DEPTH16,
// confidence filter, view sampling) and its window depth for occlusion, the recorded fov.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArNativeMapping.h"
#include "engine/render/Math3D.h"

#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
namespace en = aiverse::lib::gameplay::enhanced;
#define CHECK(x) do { if (!(x)) { std::cerr << "AR native mapping failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-4) { return std::abs(a - b) <= eps; }
static bool nearV(en::XrVec3 a, en::XrVec3 b, double eps = 1e-4) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }
static bool sameRot(en::XrQuat a, en::XrQuat b) {
    const double d = std::abs(double(a.x) * b.x + double(a.y) * b.y + double(a.z) * b.z + double(a.w) * b.w);
    return near(d, 1.0, 1e-5);
}
static en::XrQuat axisAngle(en::XrVec3 axis, float rad) {
    const float s = std::sin(rad * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(rad * 0.5f)};
}

int main() {
    const float kQuarter = 1.5707963267948966f;

    // ---- ARCore raw pose ----
    {
        const float raw[7] = {0, 0.38268343f, 0, 0.92387953f, 1.5f, -0.25f, 2.0f};
        const auto p = ax::arPoseFromArCoreRaw(raw);
        CHECK(p.valid);
        CHECK(near(p.orientation.y, 0.38268343) && near(p.orientation.w, 0.92387953));
        CHECK(nearV(p.position, {1.5f, -0.25f, 2.0f}));
        float back[7];
        ax::arPoseToArCoreRaw(p, back);
        for (int i = 0; i < 7; ++i) CHECK(back[i] == raw[i]);
    }

    // ---- Column-major matrix <-> pose (every branch of the matrix-to-quaternion conversion) ----
    {
        const en::XrQuat cases[] = {
            {0, 0, 0, 1},
            axisAngle({0, 1, 0}, kQuarter),          // 90° yaw
            axisAngle({1, 0, 0}, 2 * kQuarter),      // 180° about X (trace < 0, X branch)
            axisAngle({0, 1, 0}, 2 * kQuarter),      // 180° about Y (Y branch)
            axisAngle({0, 0, 1}, 2 * kQuarter),      // 180° about Z (Z branch)
            axisAngle({0.48f, 0.6f, 0.64f}, 2.7f),   // arbitrary
        };
        for (const auto& q : cases) {
            en::XrPose p{{0.3f, 1.1f, -2.0f}, q, true};
            float m[16];
            ax::arPoseToColumnMajor(p, m);
            CHECK(m[3] == 0 && m[7] == 0 && m[11] == 0 && m[15] == 1);
            CHECK(near(m[12], 0.3) && near(m[13], 1.1) && near(m[14], -2.0));
            const auto r = ax::arPoseFromColumnMajor(m);
            CHECK(r.valid && r.orientation.w >= 0);
            CHECK(sameRot(r.orientation, q));
            CHECK(nearV(r.position, p.position));
            // Same rotation of a probe vector.
            CHECK(nearV(en::xrRotate(r.orientation, {0.2f, -0.7f, 0.5f}), en::xrRotate(q, {0.2f, -0.7f, 0.5f})));
        }
        // simd layout: columns[0] = basis X. A 90° yaw sends X to -Z.
        float m[16];
        ax::arPoseToColumnMajor({{0, 0, 0}, axisAngle({0, 1, 0}, kQuarter), true}, m);
        CHECK(near(m[0], 0) && near(m[2], -1));
    }

    // ---- ARKit display-oriented camera ----
    {
        const en::XrPose sensor{{0, 1.4f, 0}, axisAngle({0, 1, 0}, 0.4f), true};
        CHECK(sameRot(ax::arDisplayOrientedCamera(sensor, 0).orientation, sensor.orientation));
        CHECK(sameRot(ax::arDisplayOrientedCamera(sensor, 4).orientation, sensor.orientation));
        for (int k = 1; k < 4; ++k) {
            const auto c = ax::arDisplayOrientedCamera(sensor, k);
            CHECK(nearV(c.position, sensor.position));
            // The view direction (−Z) does not change; the up vector turns by k quarter turns about it.
            CHECK(nearV(en::xrRotate(c.orientation, {0, 0, -1}), en::xrRotate(sensor.orientation, {0, 0, -1})));
            const auto upLocal = en::xrRotate(en::XrQuat{-sensor.orientation.x, -sensor.orientation.y, -sensor.orientation.z,
                                                         sensor.orientation.w},
                                              en::xrRotate(c.orientation, {0, 1, 0}));
            const float a = float(k) * kQuarter;
            CHECK(nearV(upLocal, {-std::sin(a), std::cos(a), 0}));
        }
        // Portrait (1): in landscape right the sensor's +X points at the home button (the bottom of the phone held
        // upright), so the screen's up is the sensor's −X and the screen's right is the sensor's +Y.
        const auto p = ax::arDisplayOrientedCamera({{0, 0, 0}, {0, 0, 0, 1}, true}, 1);
        CHECK(nearV(en::xrRotate(p.orientation, {0, 1, 0}), {-1, 0, 0}));
        CHECK(nearV(en::xrRotate(p.orientation, {1, 0, 0}), {0, 1, 0}));
        CHECK(sameRot(ax::arDisplayOrientedCamera(sensor, -1).orientation, ax::arDisplayOrientedCamera(sensor, 3).orientation));
    }

    // ---- Winding ----
    {
        std::vector<ax::ArVec2> ccw = {{-0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, -0.5f}, {-0.5f, -0.5f}};  // ArSession order
        CHECK(near(ax::arPolygonWindingArea(ccw), 1.0));
        std::vector<ax::ArVec2> cw(ccw.rbegin(), ccw.rend());
        CHECK(near(ax::arPolygonWindingArea(cw), -1.0));
        auto a = ccw; ax::arNormalizeWinding(a); CHECK(a == ccw);
        auto b = cw; ax::arNormalizeWinding(b); CHECK(near(ax::arPolygonWindingArea(b), 1.0));
        std::vector<ax::ArVec2> two = {{0, 0}, {1, 1}}; ax::arNormalizeWinding(two); CHECK(two.size() == 2);
        // A normalised outline works with ArSession's containment test.
        ax::ArPlaneState plane; plane.extentX = plane.extentZ = 1; plane.polygon = b;
        CHECK(ax::arPlaneContains(plane, {0.1f, -0.2f}));
        CHECK(!ax::arPlaneContains(plane, {0.7f, 0}));
    }

    // ---- Planes from SDK values ----
    {
        // ARCore: centre pose, clockwise outline, no offset.
        const float xz[] = {-0.5f, -0.4f, 0.5f, -0.4f, 0.5f, 0.4f, -0.5f, 0.4f};
        const en::XrPose centre{{0.2f, -1.3f, -1.0f}, {0, 0, 0, 1}, true};
        const auto p = ax::arPlaneFromNative(7, ax::ArPlaneKind::HorizontalUp, centre, xz, 4, 1.0f, 0.8f);
        CHECK(p.id == 7 && p.kind == ax::ArPlaneKind::HorizontalUp && p.tracking == ax::ArTracking::Tracking);
        CHECK(p.polygon.size() == 4 && ax::arPolygonWindingArea(p.polygon) > 0);
        CHECK(nearV(p.pose.position, centre.position));
        CHECK(ax::arPlaneContains(p, {0.45f, 0.35f}) && !ax::arPlaneContains(p, {0.55f, 0}));

        // ARKit: anchor rotated 90° about Y, outline around center (0.3, 0, 0.1) in anchor space.
        const en::XrPose anchor{{1, 0, 0}, axisAngle({0, 1, 0}, kQuarter), true};
        const float kxz[] = {0.3f - 0.2f, 0.1f + 0.2f, 0.3f + 0.2f, 0.1f + 0.2f, 0.3f + 0.2f, 0.1f - 0.2f, 0.3f - 0.2f, 0.1f - 0.2f};
        const auto k = ax::arPlaneFromNative(9, ax::ArPlaneKind::Vertical, anchor, kxz, 4, 0.4f, 0.4f, {0.3f, 0, 0.1f},
                                             ax::ArTracking::Limited);
        CHECK(k.tracking == ax::ArTracking::Limited);
        // Centre in world: anchor + R·(0.3, 0, 0.1) where R turns +X to −Z and +Z to +X.
        CHECK(nearV(k.pose.position, {1.1f, 0, -0.3f}));
        CHECK(sameRot(k.pose.orientation, anchor.orientation));
        for (const auto& v : k.polygon) CHECK(near(std::abs(v.x), 0.2) && near(std::abs(v.z), 0.2));
        CHECK(ax::arPolygonWindingArea(k.polygon) > 0);
        CHECK(ax::arPlaneFromNative(1, ax::ArPlaneKind::HorizontalDown, centre, nullptr, 0, 1, 1).polygon.empty());
    }

    // ---- Light ----
    {
        const float neutral[4] = {1, 1, 1, 1};
        auto l = ax::arLightFromArCore(0.466f, neutral);
        CHECK(l.valid && near(l.intensity, 1.0));
        for (float c : l.colour) CHECK(near(c, 1.0));
        const float warm[4] = {1.0f, 0.8f, 0.6f, 1};
        l = ax::arLightFromArCore(0.233f, warm);
        CHECK(near(l.intensity, 0.5));
        CHECK(near(l.colour[0], 1.0) && near(l.colour[1], std::pow(0.8, 2.2), 1e-3) && near(l.colour[2], std::pow(0.6, 2.2), 1e-3));
        CHECK(ax::arLightFromArCore(-1, neutral).intensity == 0);

        auto k = ax::arLightFromArKit(1000, 6500);
        CHECK(k.valid && near(k.intensity, 1.0));
        for (float c : k.colour) CHECK(c > 0.95f && c <= 1.0f);   // 6500 K ≈ white
        k = ax::arLightFromArKit(500, 2700);                      // tungsten: warm
        CHECK(near(k.intensity, 0.5) && near(k.colour[0], 1.0) && k.colour[1] < 0.6f && k.colour[2] < k.colour[1]);
        k = ax::arLightFromArKit(1000, 12000);                    // overcast sky: cool
        CHECK(near(k.colour[2], 1.0) && k.colour[0] < 0.8f);
    }

    // ---- Camera picture: view -> image transforms, plane packing, the background shader's CPU reference ----
    {
        // ARCore-style corners: portrait view on a landscape sensor image, rotated 90° (view top-left -> image
        // top-right ...), 75% of the image width shown (crop to fill).
        const float corners[6] = {0.875f, 0.0f, 0.875f, 1.0f, 0.125f, 0.0f};
        const auto t = ax::arUvTransformFromCorners(corners);
        auto p = t.apply(0, 0); CHECK(near(p.u, 0.875) && near(p.v, 0));
        p = t.apply(1, 0); CHECK(near(p.u, 0.875) && near(p.v, 1));
        p = t.apply(0, 1); CHECK(near(p.u, 0.125) && near(p.v, 0));
        p = t.apply(1, 1); CHECK(near(p.u, 0.125) && near(p.v, 1));
        const auto inv = ax::arUvTransformInverse(t);
        for (float u : {0.0f, 0.3f, 1.0f})
            for (float v : {0.0f, 0.6f, 1.0f}) {
                const auto q = t.apply(u, v);
                const auto back = inv.apply(q.u, q.v);
                CHECK(near(back.u, u) && near(back.v, v));
            }
        const ax::ArUvTransform singular{0, 0, 0, 0, 0.5f, 0.5f};
        const auto id = ax::arUvTransformInverse(singular);
        CHECK(id.a == 1 && id.d == 1 && id.tx == 0);

        // 4×4 image: separate Cb/Cr planes with pixel stride 2 and row padding (ARCore), then interleaved (ARKit).
        std::vector<std::uint8_t> y(6 * 4), cbcr(8 * 2);
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) y[r * 6 + c] = std::uint8_t(r * 4 + c);
        for (int r = 0; r < 2; ++r) for (int c = 0; c < 2; ++c) { cbcr[r * 8 + c * 2] = std::uint8_t(100 + r * 2 + c); cbcr[r * 8 + c * 2 + 1] = std::uint8_t(200 + r * 2 + c); }
        ax::ArCameraImage a;
        CHECK(ax::arPackYuv420(a, 4, 4, y.data(), 6, cbcr.data(), cbcr.data() + 1, 8, 2));
        CHECK(a.valid() && a.luma[5] == 5 && a.luma[15] == 15);
        CHECK(a.chroma[0] == 100 && a.chroma[1] == 200 && a.chroma[6] == 103 && a.chroma[7] == 203);
        std::vector<std::uint8_t> cb = {100, 101, 102, 103}, cr = {200, 201, 202, 203};
        ax::ArCameraImage b;
        CHECK(ax::arPackYuv420(b, 4, 4, y.data(), 6, cb.data(), cr.data(), 2, 1));
        CHECK(b.chroma == a.chroma && b.luma == a.luma);
        CHECK(!ax::arPackYuv420(b, 4, 4, y.data(), 3, cb.data(), cr.data(), 2, 1));   // row stride below width

        // Colours: neutral grey, then pure red in full-range BT.601 (Y 76, Cb 85, Cr 255).
        ax::ArCameraImage img;
        img.width = img.height = 2;
        img.luma = {255, 255, 255, 255}; img.chroma = {128, 128};
        float rgb[3];
        ax::arCameraRgb(img, 0.5f, 0.5f, rgb);
        CHECK(near(rgb[0], 1.0, 0.01) && near(rgb[1], 1.0, 0.01) && near(rgb[2], 1.0, 0.01));
        img.luma = {76, 76, 76, 76}; img.chroma = {85, 255};
        ax::arCameraRgb(img, 0.5f, 0.5f, rgb);
        CHECK(rgb[0] > 0.97f && rgb[1] < 0.03f && rgb[2] < 0.03f);
        img.viewToImage = {1, 0, 0, 1, 2, 0};   // shifted out of the image: black
        ax::arCameraRgb(img, 0.5f, 0.5f, rgb);
        CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 0);
    }

    // ---- No native backend in a desktop build: nullptr with a reason, so a game offering AR still starts ----
    {
        std::string why;
        CHECK(ax::makeNativeArBackend(&why) == nullptr);
        CHECK(why.find("AIVERSE_ARCORE") != std::string::npos);
        CHECK(ax::makeNativeArBackend() == nullptr);
    }

    // ---- X8f: frustum from an SDK projection (column-major, the layout render::mat4 uses) ----
    {
        namespace rn = aiverse::render;
        const float l = -0.42f, r = 0.55f, d = -0.71f, u = 0.66f, n = 0.1f;
        for (bool zo : {false, true}) {
            const rn::mat4 p = rn::mat4::frustum(l * n, r * n, d * n, u * n, n, 100.0f, zo);
            const ax::ArFov f = ax::arFovFromProjection(p.m);
            CHECK(f.valid);
            CHECK(near(f.left, l) && near(f.right, r) && near(f.down, d) && near(f.up, u));
        }
        float bad[16] = {};
        CHECK(!ax::arFovFromProjection(bad).valid);
        // Symmetric perspective: slopes = ±tan(fov/2) (×aspect horizontally).
        const rn::mat4 sym = rn::mat4::perspective(1.0f, 0.5f, 0.1f, 50.0f, false);
        const ax::ArFov fs = ax::arFovFromProjection(sym.m);
        CHECK(near(fs.up, std::tan(0.5)) && near(fs.down, -std::tan(0.5)) && near(fs.right, 0.5 * std::tan(0.5)));
    }

    // ---- X8f: window depth of a real distance = depth of a scene point at that distance, both conventions ----
    {
        namespace rn = aiverse::render;
        const float n = 0.05f, fr = 100.0f;
        for (bool zo : {false, true}) {
            const rn::mat4 p = rn::mat4::perspective(1.1f, 1.6f, n, fr, zo);
            for (float m : {0.06f, 0.3f, 1.0f, 2.5f, 7.0f, 40.0f, 99.0f}) {
                // A point m metres in front: view z = -m.
                const float cz = p.at(2, 2) * -m + p.at(2, 3), cw = p.at(3, 2) * -m;
                const float ndc = cz / cw, want = zo ? ndc : ndc * 0.5f + 0.5f;
                CHECK(near(ax::arDepthToWindow(m, n, fr, zo), want, 1e-5));
            }
            CHECK(ax::arDepthToWindow(0, n, fr, zo) == 1.0f);       // unknown: far plane, hides nothing
            CHECK(ax::arDepthToWindow(500, n, fr, zo) == 1.0f);     // beyond far: clamped
            CHECK(ax::arDepthToWindow(0.3f, n, fr, zo) < ax::arDepthToWindow(1.0f, n, fr, zo));
        }
        CHECK(ax::arDepthToWindow(1, 0, 10, true) == 1.0f);        // bad clip planes
    }

    // ---- X8f: ARCore DEPTH16 (row stride with padding), confidence filter, sampling, occlusion ----
    {
        const int w = 4, h = 2, stride = 12;   // 4 pixels + 2 bytes padding per row
        std::vector<std::uint8_t> raw(std::size_t(stride) * h, 0xEE);
        const std::uint16_t mm[2][4] = {{500, 1000, 0, 65535}, {250, 2000, 3000, 4000}};
        for (int y = 0; y < h; ++y) std::memcpy(raw.data() + y * stride, mm[y], 8);
        ax::ArDepthImage d;
        CHECK(!ax::arDepthFromMillimetres(d, w, h, reinterpret_cast<const std::uint16_t*>(raw.data()), 6));
        CHECK(ax::arDepthFromMillimetres(d, w, h, reinterpret_cast<const std::uint16_t*>(raw.data()), stride));
        CHECK(d.valid() && d.confidence.empty());
        CHECK(near(d.metres[0], 0.5) && near(d.metres[1], 1.0) && d.metres[2] == 0 && near(d.metres[3], 65.535));
        CHECK(near(d.metres[4], 0.25) && near(d.metres[7], 4.0));
        // View = image (identity); nearest sample of the pixel the view point falls in.
        CHECK(near(ax::arDepthAt(d, 0.1f, 0.2f), 0.5));
        CHECK(near(ax::arDepthAt(d, 0.9f, 0.9f), 4.0));
        CHECK(ax::arDepthAt(d, 1.2f, 0.5f) == 0);                   // outside the depth map: unknown
        CHECK(ax::arOccludes(d, 0.1f, 0.2f, 1.0f));                 // real 0.5 m in front of a virtual 1 m surface
        CHECK(!ax::arOccludes(d, 0.1f, 0.2f, 0.4f));                // virtual surface nearer: stays visible
        CHECK(!ax::arOccludes(d, 0.6f, 0.2f, 1.0f));                // unknown depth hides nothing
        // Flipped view (portrait-like map): u -> 1 - u.
        d.viewToDepth = {-1, 0, 0, 1, 1, 0};
        CHECK(near(ax::arDepthAt(d, 0.1f, 0.2f), 65.535));
        // ARKit confidence: low samples (and NaN / negative) become unknown.
        d.confidence = {2, 0, 1, 2, 1, 1, 0, 2};
        d.metres[4] = std::nanf("");
        d.metres[5] = -1;
        ax::arDepthFilter(d, 1);
        CHECK(near(d.metres[0], 0.5) && d.metres[1] == 0 && d.metres[4] == 0 && d.metres[5] == 0 && d.metres[6] == 0);
        CHECK(near(d.metres[7], 4.0));
        d.confidence.resize(3);
        CHECK(!d.valid());
    }

    // ---- X8f: the recorded camera fov round-trips; a broken one is dropped ----
    {
        ax::ArFrame f;
        f.fov = {-0.5f, 0.6f, -0.7f, 0.8f, true};
        const ax::ArFrame back = ax::arFrameFromJson(ax::arFrameToJson(f));
        CHECK(back.fov.valid && near(back.fov.left, -0.5) && near(back.fov.up, 0.8));
        aiverse::Json j = ax::arFrameToJson(f);
        aiverse::Json bad = aiverse::Json::array();
        for (double v : {0.5, 0.6, -0.7, 0.8}) bad.push(aiverse::Json::number(v, 3));
        j.set("fov", std::move(bad));
        CHECK(!ax::arFrameFromJson(j).fov.valid);
        CHECK(!ax::arFrameFromJson(ax::arFrameToJson(ax::ArFrame{})).fov.valid);
    }

    std::cout << "AR native mapping passed\n";
    return 0;
}
