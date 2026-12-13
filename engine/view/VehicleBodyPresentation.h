#pragma once
// Vehicle body presentation (capability V1, visible part): turns the authoritative sprung-body motion of a wheeled
// vehicle (lib::mechanics::vehicleBody: heave, pitch, roll; VehicleTelemetry wheel compressions) into a draw
// transform for the body and a vertical offset per wheel. Presentation only: it reads VehicleState / telemetry and
// never writes simulation state. Game-independent: the grid-map host view (GameView), the actor host client
// (apps/fps) and the capture fixture (tests/view/vehicle_body_capture.cpp) all use it.
//
// Conventions (VehicleControllers.h): pitch + = nose up, roll + = the library's right side down, heave + = body
// lower (metres of spring compression at the body reference). The model is authored at rest, i.e. at the static sag,
// so the drawn drop is heave - static sag. A wheel hub moves with the body plus its own lift in the body frame:
// lift = compression - static sag (compression already includes the road / kerb height under the wheel when the host
// reported it), which keeps the tyre on the ground or the kerb while the body dives and rolls over it.
// World axes: the hosts map the controller's metres to their own x / z directly (forward = (sin yaw, cos yaw)), so
// the library's right of a world forward f = (fx, fz) is (fz, 0, -fx).
#include "engine/mechanics/VehicleControllers.h"
#include "engine/render/Math3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aiverse::view {

struct VehicleBodyPose {
    bool active = false;      // a wheeled vehicle with suspension enabled; otherwise everything below stays zero
    float pitch = 0;          // rad, + = nose up
    float roll = 0;           // rad, + = the library's right side down
    float drop = 0;           // m the body sits below its rest (authored) height: heave - static sag
    float pivotHeight = 0;    // m above the ground point: rotations are about the centre of gravity (cgHeight)
    uint8_t wheels = 0;
    std::array<float, lib::mechanics::kVehicleMaxWheels> wheelLift{};   // m, + = hub up in the body frame (compression - sag)
    bool operator==(const VehicleBodyPose&) const = default;
};

namespace vehicle_body_detail {
inline float f(Fixed v) { return float(v.toDouble()); }
inline constexpr float kTwoPi = 6.2831853f;
}

// From the controller state alone: wheel compressions from the body pose over flat ground (the grid-map host reports
// no per-wheel heights, so this equals the step telemetry there).
inline VehicleBodyPose vehicleBodyPose(const lib::mechanics::VehicleControllerDef& d, const lib::mechanics::VehicleState& s) {
    using namespace vehicle_body_detail;
    VehicleBodyPose p;
    if (d.kind != lib::mechanics::VehicleKind::Wheeled || !d.wheeled.suspension.enabled()) return p;
    const auto b = lib::mechanics::vehicleBody(s);
    const float sag = f(lib::mechanics::vehicleStaticSag(d.wheeled)), travel = f(d.wheeled.suspension.travel);
    p.active = true;
    p.pitch = f(b.pitch) * kTwoPi;
    p.roll = f(b.roll) * kTwoPi;
    p.drop = f(b.heave) - sag;
    p.pivotHeight = f(d.wheeled.cgHeight);
    p.wheels = uint8_t(std::min<std::size_t>(d.wheeled.wheels.size(), lib::mechanics::kVehicleMaxWheels));
    for (uint8_t i = 0; i < p.wheels; ++i) {
        const auto& w = d.wheeled.wheels[i];
        const float comp = f(b.heave) - f(w.offset.z) * p.pitch + f(w.offset.x) * p.roll;
        p.wheelLift[i] = std::clamp(comp, 0.0f, travel * 2) - sag;
    }
    return p;
}

// With the step telemetry (VehicleHost::stepped): per-wheel compressions include the host's road / kerb heights.
inline VehicleBodyPose vehicleBodyPose(const lib::mechanics::VehicleControllerDef& d, const lib::mechanics::VehicleState& s,
                                       const lib::mechanics::VehicleTelemetry& t) {
    using namespace vehicle_body_detail;
    VehicleBodyPose p = vehicleBodyPose(d, s);
    if (!p.active || !t.suspended || t.wheelCount != p.wheels) return p;
    const float sag = f(lib::mechanics::vehicleStaticSag(d.wheeled)), travel = f(d.wheeled.suspension.travel);
    for (uint8_t i = 0; i < p.wheels; ++i) p.wheelLift[i] = std::clamp(f(t.wheels[i].compression), 0.0f, travel * 2) - sag;
    return p;
}

// Between two simulation ticks (alpha 0..1), like Transform prevPos -> pos.
inline VehicleBodyPose lerp(const VehicleBodyPose& a, const VehicleBodyPose& b, float t) {
    if (!a.active || !b.active || a.wheels != b.wheels) return t < 0.5f ? a : b;
    VehicleBodyPose p = b;
    auto mix = [t](float x, float y) { return x + (y - x) * t; };
    p.pitch = mix(a.pitch, b.pitch); p.roll = mix(a.roll, b.roll); p.drop = mix(a.drop, b.drop);
    for (uint8_t i = 0; i < p.wheels; ++i) p.wheelLift[i] = mix(a.wheelLift[i], b.wheelLift[i]);
    return p;
}

// World-space premultiplier for the body model: identity when inactive. `ground` is the vehicle's ground point in
// world units, `forward` its world facing (any length, xz used), `unitsPerMetre` the host's world units per metre
// (grid maps: 1 / metersPerCell; metre maps: 1). Draw = vehicleBodyFrame(...) * the host's usual model matrix.
inline render::mat4 vehicleBodyFrame(const VehicleBodyPose& p, render::float3 ground, render::float3 forward, float unitsPerMetre) {
    using render::float3; using render::mat4; using render::quat;
    if (!p.active) return mat4{};
    const float fl = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    if (!(fl > 1e-6f) || !std::isfinite(unitsPerMetre)) return mat4{};
    const float3 f{forward.x / fl, 0, forward.z / fl}, up{0, 1, 0}, right{f.z, 0, -f.x};   // the library's right
    const float3 pivot{ground.x, ground.y + p.pivotHeight * unitsPerMetre, ground.z};
    // nose up: rotate forward toward up (axis f x up); right side down: rotate right toward -up (axis up x right)
    const quat q = quat::axisAngle(render::cross(f, up), p.pitch) * quat::axisAngle(render::cross(up, right), p.roll);
    return mat4::translate({0, -p.drop * unitsPerMetre, 0}) * mat4::translate(pivot) * mat4::rotate(q) * mat4::translate({-pivot.x, -pivot.y, -pivot.z});
}

// World-space position of a wheel hub at the vehicle's ground point (offset: the definition's wheel offset in metres,
// x = library right, z = forward; y = hub height above the ground). Used by hosts that draw wheels as separate
// primitives and by tests: the hub follows the body frame plus its own lift.
inline render::float3 vehicleWheelHub(const VehicleBodyPose& p, uint8_t wheel, render::float3 ground, render::float3 forward,
                                      float unitsPerMetre, render::float3 offset) {
    using render::float3;
    const float fl = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    const float3 f = fl > 1e-6f ? float3{forward.x / fl, 0, forward.z / fl} : float3{0, 0, 1}, right{f.z, 0, -f.x};
    const float lift = p.active && wheel < p.wheels ? p.wheelLift[wheel] : 0.0f;
    const float3 rest{ground.x + (right.x * offset.x + f.x * offset.z) * unitsPerMetre, ground.y + offset.y * unitsPerMetre,
                      ground.z + (right.z * offset.x + f.z * offset.z) * unitsPerMetre};
    const render::mat4 m = vehicleBodyFrame(p, ground, forward, unitsPerMetre);
    // the rest hub moves with the body frame; the lift is along the body's own up axis
    const float3 moved = m.transformPoint(rest), upAxis = m.transformDir({0, lift * unitsPerMetre, 0});
    return {moved.x + upAxis.x, moved.y + upAxis.y, moved.z + upAxis.z};
}

} // namespace aiverse::view
