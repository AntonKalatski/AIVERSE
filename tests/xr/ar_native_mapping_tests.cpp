// AIVERSE XR stage X8: conversions shared by the native ARCore / ARKit backends — raw and column-major poses, the
// display-oriented ARKit camera, plane outline winding and centring, the ARCore / ARKit light estimates, and the
// desktop stub of makeNativeArBackend.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArNativeMapping.h"

#include <cmath>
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

    // ---- No native backend in a desktop build: nullptr with a reason, so a game offering AR still starts ----
    {
        std::string why;
        CHECK(ax::makeNativeArBackend(&why) == nullptr);
        CHECK(why.find("AIVERSE_ARCORE") != std::string::npos);
        CHECK(ax::makeNativeArBackend() == nullptr);
    }

    std::cout << "AR native mapping passed\n";
    return 0;
}
