// AIVERSE XR · grab and throw (roadmap xr-ar, stage X4).
//
//  * Simulation (ECS, authoritative): entities with Transform + XrGrabbable can be held. XrGrabCommand (Grab, Hold,
//    Release) is validated in the tick by applyXrGrabCommands(): reach from the hand and from the rig, ownership by
//    one rig, optional two-handed holding, clamped target and throw speeds. Held entities carry XrHeld with the
//    target pose; releasing returns XrThrow events (linear and angular velocity) for the physics owner.
//  * Physics bridge: driveHeldBodies() / applyXrThrows() steer dynamic bodies by velocity toward the held target
//    (collisions stay physical, nothing is teleported) and launch thrown bodies. Templated on the scene type so the
//    engine's Box3D physics::Scene and test doubles share it.
//  * Presentation: XrGrabDriver turns GrabLeft / GrabRight actions and hand poses into commands, using near and ray
//    queries supplied by the game; XrThrowEstimator fits release velocity over the last ~0.1 s of motion.
// All command values are quantised with xrReal() at the boundary; both numeric modes are supported.
//
// GPU-TWIN: exempt — at most two held objects per player and a 16-sample velocity fit per hand; control code.
#pragma once

#include "engine/xr/XrRig.h"

#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::xr {

struct XrRealQuat {
    Real x{}, y{}, z{}, w = Real::fromInt(1);
    constexpr bool operator==(const XrRealQuat&) const = default;
};

// Simulation component: tuning per grabbable entity.
struct XrGrabbable {
    Real nearDistance = Real::fromRatio(15, 100);   // hand ↔ object centre for a direct grab, metres
    Real remoteDistance = Real::fromInt(8);         // ray grab range when allowRemote
    Real maxHoldDistance = Real::fromRatio(25, 10); // held target ↔ rig origin
    Real maxThrowSpeed = Real::fromInt(20);         // m/s
    Real maxThrowSpin = Real::fromInt(30);          // rad/s
    bool allowRemote = false;
    bool twoHanded = false;
    constexpr bool operator==(const XrGrabbable&) const = default;
};

// Simulation component present while held.
struct XrHeld {
    Entity rig = kNullEntity;
    std::uint8_t hands = 0;          // bit 0 left, bit 1 right
    Vec3 targetPosition{};
    XrRealQuat targetOrientation{};
    constexpr bool operator==(const XrHeld&) const = default;
};

enum class XrGrabOp : std::uint8_t { Grab, Hold, Release };

struct XrGrabCommand {
    Entity rig = kNullEntity;
    Entity target = kNullEntity;
    std::uint8_t hand = 0;           // 0 left, 1 right
    XrGrabOp op = XrGrabOp::Hold;
    bool remote = false;             // Grab through a ray instead of touching
    Vec3 handPosition{};             // world, for reach checks
    Vec3 position{};                 // Hold: target pose of the object
    XrRealQuat orientation{};
    Vec3 velocity{};                 // Release: estimated throw
    Vec3 angularVelocity{};
};

struct XrThrow {
    Entity target = kNullEntity;
    Vec3 velocity{}, angularVelocity{};
};

namespace detail {
inline Vec3 clampLength(Vec3 v, Real limit) {
    const Real len = v.length();
    return len > limit && len > Real{} ? v * (limit / len) : v;
}
inline Real distance(Vec3 a, Vec3 b) { return (a - b).length(); }
inline XrRealQuat normalized(XrRealQuat q) {
    const Real n = fxSqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(n > Real{})) return {};
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}
} // namespace detail

// Apply this tick's grab commands; returns throws for the physics owner (applyXrThrows).
inline std::vector<XrThrow> applyXrGrabCommands(World& world, std::span<const XrGrabCommand> commands) {
    std::vector<XrThrow> throws;
    for (const auto& c : commands) {
        if (c.hand > 1 || !world.alive(c.rig) || !world.has<Transform>(c.rig)) continue;
        if (!world.alive(c.target) || !world.has<XrGrabbable>(c.target) || !world.has<Transform>(c.target)) continue;
        const XrGrabbable g = world.get<XrGrabbable>(c.target);
        const Vec3 rigPos = world.get<Transform>(c.rig).pos;
        const std::uint8_t bit = std::uint8_t(1u << c.hand);
        XrHeld* held = world.tryGet<XrHeld>(c.target);
        switch (c.op) {
        case XrGrabOp::Grab: {
            if (detail::distance(c.handPosition, rigPos) > g.maxHoldDistance) break;
            const Real reach = c.remote ? (g.allowRemote ? g.remoteDistance : Real{}) : g.nearDistance;
            if (detail::distance(c.handPosition, world.get<Transform>(c.target).pos) > reach) break;
            if (held && held->rig != c.rig) break;                       // someone else holds it
            if (held) held->hands = g.twoHanded ? std::uint8_t(held->hands | bit) : bit;
            else world.add<XrHeld>(c.target, XrHeld{c.rig, bit, world.get<Transform>(c.target).pos, {}});
            break;
        }
        case XrGrabOp::Hold: {
            if (!held || held->rig != c.rig || !(held->hands & bit)) break;
            Vec3 offset = c.position - rigPos;
            held->targetPosition = rigPos + detail::clampLength(offset, g.maxHoldDistance);
            held->targetOrientation = detail::normalized(c.orientation);
            break;
        }
        case XrGrabOp::Release: {
            if (!held || held->rig != c.rig || !(held->hands & bit)) break;
            held->hands = std::uint8_t(held->hands & ~bit);
            if (held->hands) break;                                      // still held by the other hand
            world.remove<XrHeld>(c.target);
            throws.push_back({c.target, detail::clampLength(c.velocity, g.maxThrowSpeed),
                              detail::clampLength(c.angularVelocity, g.maxThrowSpin)});
            break;
        }
        }
    }
    return throws;
}

// ---- Physics bridge ------------------------------------------------------------------------------------
namespace detail {
// Box3D b3Quat is {v, s}; test scenes may use {x, y, z, w}.
template <class Q> lib::gameplay::enhanced::XrQuat quatParts(const Q& q) {
    if constexpr (requires { q.v.x; q.s; }) return {q.v.x, q.v.y, q.v.z, q.s};
    else return {q.x, q.y, q.z, q.w};
}
} // namespace detail
// Scene needs position(h), rotation(h) (b3Quat {v, s} or {x, y, z, w}), setLinearVelocity(h, {x,y,z}), setAngularVelocity(h, {x,y,z});
// bodyOf(Entity) returns std::optional<handle>. engine/physics/Scene.h satisfies it.
template <class Scene, class BodyOf>
void driveHeldBodies(Scene& scene, World& world, BodyOf&& bodyOf, float tickSeconds, float maxSpeed = 30.0f) {
    if (!(tickSeconds > 0)) return;
    world.each<XrHeld>([&](Entity e, XrHeld& h) {
        const auto body = bodyOf(e);
        if (!body) return;
        const auto p = scene.position(*body);
        const float tx = float(h.targetPosition.x.toDouble()), ty = float(h.targetPosition.y.toDouble()),
                    tz = float(h.targetPosition.z.toDouble());
        float vx = (tx - p.x) / tickSeconds, vy = (ty - p.y) / tickSeconds, vz = (tz - p.z) / tickSeconds;
        const float len = std::sqrt(vx * vx + vy * vy + vz * vz);
        if (len > maxSpeed) { vx *= maxSpeed / len; vy *= maxSpeed / len; vz *= maxSpeed / len; }
        scene.setLinearVelocity(*body, {vx, vy, vz});
        // Angular: shortest rotation from current to target, over one tick.
        const auto q = detail::quatParts(scene.rotation(*body));
        const float qx = float(h.targetOrientation.x.toDouble()), qy = float(h.targetOrientation.y.toDouble()),
                    qz = float(h.targetOrientation.z.toDouble()), qw = float(h.targetOrientation.w.toDouble());
        // d = target * conj(current)
        float dx = qw * -q.x + qx * q.w + qy * -q.z - qz * -q.y;
        float dy = qw * -q.y - qx * -q.z + qy * q.w + qz * -q.x;
        float dz = qw * -q.z + qx * -q.y - qy * -q.x + qz * q.w;
        float dw = qw * q.w - qx * -q.x - qy * -q.y - qz * -q.z;
        if (dw < 0) { dx = -dx; dy = -dy; dz = -dz; dw = -dw; }
        const float s = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float angle = 2.0f * std::atan2(s, dw);
        const float k = s > 1e-6f ? angle / (s * tickSeconds) : 0.0f;
        scene.setAngularVelocity(*body, {dx * k, dy * k, dz * k});
    });
}

template <class Scene, class BodyOf>
void applyXrThrows(Scene& scene, std::span<const XrThrow> throws, BodyOf&& bodyOf) {
    for (const auto& t : throws) {
        const auto body = bodyOf(t.target);
        if (!body) continue;
        scene.setLinearVelocity(*body, {float(t.velocity.x.toDouble()), float(t.velocity.y.toDouble()), float(t.velocity.z.toDouble())});
        scene.setAngularVelocity(*body, {float(t.angularVelocity.x.toDouble()), float(t.angularVelocity.y.toDouble()),
                                         float(t.angularVelocity.z.toDouble())});
    }
}

// ---- Presentation --------------------------------------------------------------------------------------
using lib::gameplay::enhanced::XrQuat;
using lib::gameplay::enhanced::XrVec3;

// Least-squares velocity over the last `window` seconds of samples; angular velocity from the orientation change.
class XrThrowEstimator {
public:
    static constexpr std::size_t kSamples = 16;
    void clear() { count_ = 0; }
    void add(double time, XrVec3 p, XrQuat q) {
        samples_[head_] = {time, p, q};
        head_ = (head_ + 1) % kSamples;
        count_ = std::min(count_ + 1, kSamples);
    }
    // Returns {linear, angular}; zero with fewer than two samples inside the window.
    std::pair<XrVec3, XrVec3> estimate(double window = 0.1) const {
        if (count_ < 2) return {};
        const Sample& last = at(count_ - 1);
        double st = 0, sx = 0, sy = 0, sz = 0, stt = 0, stx = 0, sty = 0, stz = 0;
        std::size_t n = 0;
        const Sample* first = &last;
        for (std::size_t i = 0; i < count_; ++i) {
            const Sample& s = at(count_ - 1 - i);
            if (last.time - s.time > window) break;
            const double t = s.time - last.time;
            st += t; stt += t * t; sx += s.p.x; sy += s.p.y; sz += s.p.z;
            stx += t * s.p.x; sty += t * s.p.y; stz += t * s.p.z;
            ++n;
            first = &s;
        }
        const double den = double(n) * stt - st * st;
        if (n < 2 || !(std::abs(den) > 1e-12)) return {};
        XrVec3 v{float((n * stx - st * sx) / den), float((n * sty - st * sy) / den), float((n * stz - st * sz) / den)};
        const double dt = last.time - first->time;
        XrVec3 w{};
        if (dt > 1e-6) {
            const XrQuat a = first->q, b = last.q;  // d = b * conj(a)
            float dx = b.w * -a.x + b.x * a.w + b.y * -a.z - b.z * -a.y;
            float dy = b.w * -a.y - b.x * -a.z + b.y * a.w + b.z * -a.x;
            float dz = b.w * -a.z + b.x * -a.y - b.y * -a.x + b.z * a.w;
            float dw = b.w * a.w - b.x * -a.x - b.y * -a.y - b.z * -a.z;
            if (dw < 0) { dx = -dx; dy = -dy; dz = -dz; dw = -dw; }
            const float s = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float k = s > 1e-6f ? 2.0f * std::atan2(s, dw) / (s * float(dt)) : 0.0f;
            w = {dx * k, dy * k, dz * k};
        }
        return {v, w};
    }

private:
    struct Sample { double time = 0; XrVec3 p{}; XrQuat q{}; };
    const Sample& at(std::size_t i) const { return samples_[(head_ + kSamples - count_ + i) % kSamples]; }
    std::array<Sample, kSamples> samples_{};
    std::size_t head_ = 0, count_ = 0;
};

struct XrGrabDriverOptions {
    std::array<std::string, 2> grabActions{"GrabLeft", "GrabRight"};
    float nearRadius = 0.15f;
    float rayDistance = 8.0f;
    bool remote = true;  // try a ray grab when nothing is in reach (the simulation still checks allowRemote)
};

class XrGrabDriver {
public:
    using NearQuery = std::function<Entity(XrVec3 centre, float radius)>;
    using RayQuery = std::function<Entity(XrVec3 origin, XrVec3 direction, float distance)>;
    using PoseOf = std::function<lib::gameplay::enhanced::XrPose(Entity)>;

    XrGrabDriver(Entity rig, NearQuery nearQuery, RayQuery rayQuery, PoseOf poseOf, XrGrabDriverOptions options = {})
        : rig_(rig), near_(std::move(nearQuery)), ray_(std::move(rayQuery)), poseOf_(std::move(poseOf)),
          options_(std::move(options)) {}

    // hands / aims: world poses (XrRigDriver::worldPose). Call once per frame after InputFlow::update().
    std::vector<XrGrabCommand> update(const lib::gameplay::enhanced::InputFlow& input,
                                      const std::array<lib::gameplay::enhanced::XrPose, 2>& hands,
                                      const std::array<lib::gameplay::enhanced::XrPose, 2>& aims, double time) {
        namespace fl = lib::gameplay::enhanced;
        std::vector<XrGrabCommand> out;
        grabbed_ = {false, false};
        for (int h = 0; h < 2; ++h) {
            auto& s = hand_[std::size_t(h)];
            const auto* st = input.state(options_.grabActions[std::size_t(h)]);
            const bool down = st && st->active && hands[std::size_t(h)].valid;
            const auto& hp = hands[std::size_t(h)];
            if (down && !s.target.valid() && !s.wasDown) {
                bool remote = false;
                Entity e = near_ ? near_(hp.position, options_.nearRadius) : kNullEntity;
                if (!e.valid() && options_.remote && ray_ && aims[std::size_t(h)].valid) {
                    const auto dir = fl::xrRotate(aims[std::size_t(h)].orientation, {0, 0, -1});
                    e = ray_(aims[std::size_t(h)].position, dir, options_.rayDistance);
                    remote = e.valid();
                }
                if (e.valid() && poseOf_) {
                    const auto obj = poseOf_(e);
                    s.target = e;
                    // offset = inverse(hand) * object; a remote grab pulls the object into the hand.
                    const XrQuat inv{-hp.orientation.x, -hp.orientation.y, -hp.orientation.z, hp.orientation.w};
                    s.offsetPos = remote ? XrVec3{} : fl::xrRotate(inv, fl::xrSub(obj.position, hp.position));
                    s.offsetRot = mul(inv, obj.orientation);
                    s.estimator.clear();
                    XrGrabCommand c = base(h, XrGrabOp::Grab, hp);
                    c.target = e;
                    c.remote = remote;
                    out.push_back(c);
                    grabbed_[std::size_t(h)] = true;
                }
            }
            if (s.target.valid()) {
                const auto r = fl::xrRotate(hp.orientation, s.offsetPos);
                const XrVec3 p{hp.position.x + r.x, hp.position.y + r.y, hp.position.z + r.z};
                const XrQuat q = mul(hp.orientation, s.offsetRot);
                if (down) {
                    s.estimator.add(time, p, q);
                    XrGrabCommand c = base(h, XrGrabOp::Hold, hp);
                    c.target = s.target;
                    c.position = {xrReal(p.x), xrReal(p.y), xrReal(p.z)};
                    c.orientation = {xrReal(q.x), xrReal(q.y), xrReal(q.z), xrReal(q.w)};
                    out.push_back(c);
                } else {
                    const auto [v, w] = s.estimator.estimate();
                    XrGrabCommand c = base(h, XrGrabOp::Release, hp);
                    c.target = s.target;
                    c.velocity = {xrReal(v.x), xrReal(v.y), xrReal(v.z)};
                    c.angularVelocity = {xrReal(w.x), xrReal(w.y), xrReal(w.z)};
                    out.push_back(c);
                    s.target = kNullEntity;
                }
            }
            s.wasDown = down;
        }
        return out;
    }
    // Focus loss: drop holds without throwing (caller sends the returned releases).
    std::vector<XrGrabCommand> releaseAll() {
        std::vector<XrGrabCommand> out;
        for (int h = 0; h < 2; ++h) {
            auto& s = hand_[std::size_t(h)];
            if (s.target.valid()) {
                XrGrabCommand c = base(h, XrGrabOp::Release, {});
                c.target = s.target;
                out.push_back(c);
            }
            s = {};
        }
        return out;
    }
    Entity held(lib::gameplay::enhanced::XrHand h) const { return hand_[std::size_t(h)].target; }
    // True on the frame a hand grabbed: a good moment for a short vibration (OpenXrInput::vibrate).
    bool grabbedThisFrame(lib::gameplay::enhanced::XrHand h) const { return grabbed_[std::size_t(h)]; }

private:
    struct Hand {
        Entity target = kNullEntity;
        XrVec3 offsetPos{};
        XrQuat offsetRot{};
        XrThrowEstimator estimator;
        bool wasDown = false;
    };
    XrGrabCommand base(int h, XrGrabOp op, const lib::gameplay::enhanced::XrPose& hp) const {
        XrGrabCommand c;
        c.rig = rig_;
        c.hand = std::uint8_t(h);
        c.op = op;
        c.handPosition = {xrReal(hp.position.x), xrReal(hp.position.y), xrReal(hp.position.z)};
        return c;
    }
    static XrQuat mul(XrQuat a, XrQuat b) {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }
    Entity rig_;
    NearQuery near_;
    RayQuery ray_;
    PoseOf poseOf_;
    XrGrabDriverOptions options_;
    std::array<Hand, 2> hand_{};
    std::array<bool, 2> grabbed_{};
};

} // namespace aiverse::xr
