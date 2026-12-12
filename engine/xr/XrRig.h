// AIVERSE XR · rig (roadmap xr-ar, stage X3).
//
// Split by authority, as for every input in AIVERSE:
//  * Simulation (ECS, authoritative): an entity with Transform + XrRig is the player's tracking origin on the floor.
//    It only moves through XrRigCommand, applied by applyXrRigCommands() inside the tick. Commands are validated
//    (speed limit, finite values) and quantised at the boundary (xrReal), so deterministic projects stay bit exact.
//  * Presentation (client): XrRigDriver reads InputFlow actions and XrInput tracking every frame, builds commands
//    (move relative to where the head looks, snap or smooth turn), keeps the head/hand poses in rig space, applies
//    recentering and reports a comfort vignette strength for the post stack. Poses never enter the simulation.
// Coordinates: AIVERSE right-handed, +Y up, −Z forward, metres; Transform::yaw is in turns [0,1), positive = left
// (counter-clockwise seen from above), matching a rotation about +Y.
//
// GPU-TWIN: exempt — one rig per local player, a handful of commands per tick; control code.
#pragma once

#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/platform/input/InputFlowCore.h"
#include "engine/sim/CommonComponents.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>

namespace aiverse::xr {

enum class XrTurnMode : std::uint8_t { Snap, Smooth, Off };

// Simulation component on the rig entity (with Transform). Tuning lives here so saves, replays and the server see it.
struct XrRig {
    Real moveSpeed = Real::fromRatio(2, 1);              // m/s, also the server-side speed limit
    Real snapTurn = Real::fromRatio(30, 360);             // turns per snap
    Real smoothTurnSpeed = Real::fromRatio(90, 360);      // turns per second
    XrTurnMode turnMode = XrTurnMode::Snap;
    std::uint8_t localUser = 0;
    constexpr bool operator==(const XrRig&) const = default;
};

// One validated request from a client for one tick.
struct XrRigCommand {
    Entity rig = kNullEntity;
    Vec3 move{};        // world-space displacement on the floor plane this tick, metres (y ignored)
    Real turn{};        // turns, positive = left
};

// Quantise a presentation float at the command boundary: identical bits in both numeric modes for the same input.
inline Real xrReal(float v) {
    if (!std::isfinite(v)) return {};
    return Real::fromRatio(std::llround(double(std::clamp(v, -1.0e6f, 1.0e6f)) * 65536.0), 65536);
}

namespace detail {
inline Fixed wrapTurns(Fixed t) {
    const Fixed one = Fixed::fromInt(1);
    while (t >= one) t -= one;
    while (t < Fixed{}) t += one;
    return t;
}
// Transform::yaw is Fixed turns in every numeric mode.
inline Fixed toFixed(Fixed r) { return r; }
inline Fixed toFixed(FloatReal r) { return Fixed::fromRatio(std::llround(r.toDouble() * 65536.0), 65536); }
} // namespace detail

// Apply this tick's commands. Invalid or foreign commands are ignored; displacement is clamped to
// moveSpeed × tickSeconds (+5 %), turn to one snap or smoothTurnSpeed × tickSeconds, whichever is larger.
inline void applyXrRigCommands(World& world, std::span<const XrRigCommand> commands, Real tickSeconds) {
    for (const auto& c : commands) {
        if (!world.alive(c.rig) || !world.has<XrRig>(c.rig) || !world.has<Transform>(c.rig)) continue;
        const XrRig& rig = world.get<XrRig>(c.rig);
        Transform& t = world.get<Transform>(c.rig);
        Vec3 d{c.move.x, Real{}, c.move.z};
        const Real limit = rig.moveSpeed * tickSeconds * Real::fromRatio(105, 100);
        const Real len = d.length();
        if (len > limit && len > Real{}) d = d * (limit / len);
        t.prevPos = t.pos;
        t.pos = t.pos + d;
        const Real maxTurn = fxMax(rig.snapTurn, rig.smoothTurnSpeed * tickSeconds);
        const Real turn = rig.turnMode == XrTurnMode::Off ? Real{} : fxClamp(c.turn, -maxTurn, maxTurn);
        t.yaw = detail::wrapTurns(t.yaw + detail::toFixed(turn));
    }
}

// ---- Presentation --------------------------------------------------------------------------------------
enum class XrNode : std::uint8_t { Head, LeftGrip, RightGrip, LeftAim, RightAim, Count };

struct XrRigDriverOptions {
    std::string moveAction = "Move", turnAction = "Turn";  // names from inputflow_presets::xrReference()
    float snapThreshold = 0.6f, snapRearm = 0.3f;           // Turn axis hysteresis for snap turns
    float vignetteMove = 0.35f, vignetteTurn = 0.6f;        // comfort vignette at full speed / full smooth turn
    float vignetteFade = 6.0f;                              // 1/s
};

// Rig-space pose (relative to the rig entity's floor origin and yaw), after recentering.
using lib::gameplay::enhanced::XrPose;

class XrRigDriver {
public:
    explicit XrRigDriver(Entity rig, XrRigDriverOptions options = {}) : rig_(rig), options_(std::move(options)) {}

    // Call once per frame after InputFlow::update(). `rig` is the client's view of the simulation component and
    // `rigYawTurns` the rig's current presentation yaw (interpolated Transform::yaw). Returns this frame's command.
    XrRigCommand update(const lib::gameplay::enhanced::InputFlow& input, const lib::gameplay::enhanced::XrInput& xr,
                        const XrRig& rig, float rigYawTurns, float dt) {
        namespace fl = lib::gameplay::enhanced;
        if (!(dt > 0) || !std::isfinite(dt)) dt = 0;
        const auto& frame = xr.tracking();
        poses_[std::size_t(XrNode::Head)] = toRig(frame.head);
        for (int h = 0; h < 2; ++h) {
            const auto& pad = frame.controllers[std::size_t(h)];
            fl::XrPose grip = pad.active ? pad.grip : fl::XrPose{};
            if (!grip.valid && frame.hands[std::size_t(h)].tracked) grip = frame.hands[std::size_t(h)][fl::XrHandJoint::Palm].pose;
            poses_[std::size_t(h ? XrNode::RightGrip : XrNode::LeftGrip)] = toRig(grip);
            poses_[std::size_t(h ? XrNode::RightAim : XrNode::LeftAim)] = toRig(xr.pointer(fl::XrHand(h)));
        }
        XrRigCommand cmd;
        cmd.rig = rig_;
        // Move relative to where the head looks, on the floor plane, at rig speed.
        float moveAmount = 0;
        if (const auto* s = input.state(options_.moveAction); s && s->active) {
            const float headYaw = yawOf(poses_[std::size_t(XrNode::Head)]) + rigYawTurns * kTau;
            const float c = std::cos(headYaw), sn = std::sin(headYaw);
            const float x = std::clamp(s->value.x, -1.0f, 1.0f), y = std::clamp(s->value.y, -1.0f, 1.0f);
            // Local forward is −Z: stick y moves along forward, x along right.
            const float fx = -sn, fz = -c, rx = c, rz = -sn;
            const float speed = float(rig.moveSpeed.toDouble()) * dt;
            cmd.move = {xrReal((fx * y + rx * x) * speed), Real{}, xrReal((fz * y + rz * x) * speed)};
            moveAmount = std::min(1.0f, std::sqrt(x * x + y * y));
        }
        float turnAmount = 0;
        if (const auto* s = input.state(options_.turnAction)) {
            const float v = s->active ? std::clamp(s->value.x, -1.0f, 1.0f) : 0.0f;
            if (rig.turnMode == XrTurnMode::Snap) {
                if (snapArmed_ && std::abs(v) >= options_.snapThreshold) {
                    cmd.turn = v > 0 ? -rig.snapTurn : rig.snapTurn;  // stick right = turn right = negative yaw
                    snapArmed_ = false;
                } else if (std::abs(v) <= options_.snapRearm) snapArmed_ = true;
            } else if (rig.turnMode == XrTurnMode::Smooth && v != 0) {
                cmd.turn = xrReal(-v * float(rig.smoothTurnSpeed.toDouble()) * dt);
                turnAmount = std::abs(v);
            }
        }
        const float target = std::min(1.0f, options_.vignetteMove * moveAmount + options_.vignetteTurn * turnAmount);
        vignette_ += (target - vignette_) * std::min(1.0f, options_.vignetteFade * dt);
        if (target > vignette_) vignette_ = target;  // rise at once, fade out smoothly
        return cmd;
    }

    // Make the current head position the rig origin and its heading the rig forward (floor height untouched).
    void recenter(const lib::gameplay::enhanced::XrInput& xr) {
        const auto& head = xr.tracking().head;
        if (!head.valid) return;
        recenterYaw_ = yawOf(head);
        recenterX_ = head.position.x;
        recenterZ_ = head.position.z;
    }
    void resetRecenter() { recenterYaw_ = recenterX_ = recenterZ_ = 0; }

    const XrPose& pose(XrNode n) const { return poses_[std::size_t(n)]; }
    // World pose of a node for rendering, given the rig's presentation position and yaw.
    XrPose worldPose(XrNode n, lib::gameplay::enhanced::XrVec3 rigPosition, float rigYawTurns) const {
        const XrPose& p = poses_[std::size_t(n)];
        if (!p.valid) return {};
        const float a = rigYawTurns * kTau;
        const auto q = yawQuat(a);
        const auto r = lib::gameplay::enhanced::xrRotate(q, p.position);
        return {{rigPosition.x + r.x, rigPosition.y + r.y, rigPosition.z + r.z}, mul(q, p.orientation), true};
    }
    float vignette() const { return vignette_; }
    Entity rig() const { return rig_; }

    static float yawOf(const XrPose& p) {
        // Heading of the pose's −Z axis projected on the floor; 0 = looking along −Z, positive = turned left.
        const auto f = lib::gameplay::enhanced::xrRotate(p.orientation, {0, 0, -1});
        return std::atan2(-f.x, -f.z);
    }

private:
    static constexpr float kTau = 6.28318530717958647692f;
    static lib::gameplay::enhanced::XrQuat yawQuat(float a) { return {0, std::sin(a * 0.5f), 0, std::cos(a * 0.5f)}; }
    static lib::gameplay::enhanced::XrQuat mul(lib::gameplay::enhanced::XrQuat a, lib::gameplay::enhanced::XrQuat b) {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }
    XrPose toRig(const XrPose& p) const {
        if (!p.valid) return {};
        const auto q = yawQuat(-recenterYaw_);
        const auto r = lib::gameplay::enhanced::xrRotate(q, {p.position.x - recenterX_, p.position.y, p.position.z - recenterZ_});
        return {r, mul(q, p.orientation), true};
    }

    Entity rig_;
    XrRigDriverOptions options_;
    std::array<XrPose, std::size_t(XrNode::Count)> poses_{};
    float recenterYaw_ = 0, recenterX_ = 0, recenterZ_ = 0;
    float vignette_ = 0;
    bool snapArmed_ = true;
};

} // namespace aiverse::xr
