// AIVERSE XR · teleport (roadmap xr-ar, stage X5).
//
//  * Presentation (client): XrTeleportDriver reads the TeleportAim action (inputflow_presets::xrReference()) and the
//    aim pose of one hand, casts a parabolic arc with computeTeleportArc() through a ray callback supplied by the game
//    (physics, terrain or a test double), checks the landing point (slope, range, optional navigation snap) and runs
//    a fade-out → jump → fade-in sequence. The arc points and the fade value are exposed for drawing; nothing here
//    touches the simulation directly.
//  * Simulation (ECS, authoritative): the jump arrives as an XrTeleportCommand and is validated in the tick by
//    applyXrTeleportCommands(): finite values, range from the current rig position (XrTeleporter::maxDistance),
//    cooldown, and an optional server-side target check (for example the game's navigation query). Accepted jumps
//    move Transform::pos and set prevPos to the same value, so the renderer does not interpolate a streak.
//  * Physics bridge: physicsArcRay() adapts the engine's Box3D physics::Scene::raycast (templated, any scene with the
//    same raycast signature works).
// Navigation is a callback on purpose: NavMesh, VoxelNav, cave navigation or a game rule can all decide where a
// player may stand, and the engine does not pick one.
//
// GPU-TWIN: exempt — one arc of at most a few hundred ray segments per local player per frame; control code.
#pragma once

#include "engine/xr/XrRig.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::xr {

using lib::gameplay::enhanced::XrVec3;

// ---- Simulation -----------------------------------------------------------------------------------------
// Simulation component on the rig entity (with XrRig + Transform): teleport limits the server enforces.
struct XrTeleporter {
    Real maxDistance = Real::fromInt(15);            // metres from the current rig position (floor plane and height)
    Real cooldownSeconds = Real::fromRatio(25, 100); // between accepted jumps
    Real cooldownLeft{};                             // runtime, counts down per tick
    constexpr bool operator==(const XrTeleporter&) const = default;
};

struct XrTeleportCommand {
    Entity rig = kNullEntity;
    Vec3 target{};   // new rig floor origin, world metres
    Real turn{};     // optional yaw change applied with the jump, turns (clamped to ±0.5)
};

enum class XrTeleportReject : std::uint8_t { None, NoRig, NotFinite, TooFar, Cooldown, Refused };

struct XrTeleportResult {
    Entity rig = kNullEntity;
    XrTeleportReject reject = XrTeleportReject::None;
    bool accepted() const { return reject == XrTeleportReject::None; }
};

// Server-side target check: return false to refuse the landing point (e.g. not on the navigation mesh).
using XrTeleportValidator = std::function<bool(Entity rig, const Vec3& target)>;

// Count cooldowns down and apply this tick's jumps. Returns one result per command, in order.
inline std::vector<XrTeleportResult> applyXrTeleportCommands(World& world, std::span<const XrTeleportCommand> commands,
                                                             Real tickSeconds, const XrTeleportValidator& validate = {}) {
    world.each<XrTeleporter>([&](Entity, XrTeleporter& t) {
        t.cooldownLeft = fxMax(Real{}, t.cooldownLeft - tickSeconds);
    });
    std::vector<XrTeleportResult> results;
    results.reserve(commands.size());
    const Real kLimit = Real::fromInt(1000000);
    for (const auto& c : commands) {
        XrTeleportResult r{c.rig};
        if (!world.alive(c.rig) || !world.has<XrRig>(c.rig) || !world.has<Transform>(c.rig) || !world.has<XrTeleporter>(c.rig)) {
            r.reject = XrTeleportReject::NoRig;
        } else {
            XrTeleporter& tp = world.get<XrTeleporter>(c.rig);
            Transform& t = world.get<Transform>(c.rig);
            const auto finite = [&](Real v) { return v > -kLimit && v < kLimit; };
            if (!finite(c.target.x) || !finite(c.target.y) || !finite(c.target.z) || !finite(c.turn)) {
                r.reject = XrTeleportReject::NotFinite;
            } else if (tp.cooldownLeft > Real{}) {
                r.reject = XrTeleportReject::Cooldown;
            } else if ((c.target - t.pos).length() > tp.maxDistance) {
                r.reject = XrTeleportReject::TooFar;
            } else if (validate && !validate(c.rig, c.target)) {
                r.reject = XrTeleportReject::Refused;
            } else {
                t.pos = c.target;
                t.prevPos = c.target;  // a jump, not motion: no interpolation streak
                const Real half = Real::fromRatio(1, 2);
                t.yaw = detail::wrapTurns(t.yaw + detail::toFixed(fxClamp(c.turn, -half, half)));
                tp.cooldownLeft = tp.cooldownSeconds;
            }
        }
        results.push_back(r);
    }
    return results;
}

// ---- Arc ------------------------------------------------------------------------------------------------
struct XrArcHit {
    XrVec3 point{}, normal{0, 1, 0};
    bool walkable = true;  // the ray source may mark surfaces players must not stand on (water, props, ...)
};
// Segment query: first hit between `from` and `to`, or nullopt.
using XrArcRay = std::function<std::optional<XrArcHit>(const XrVec3& from, const XrVec3& to)>;
// Navigation snap: the nearest standable point for a landing point, or nullopt when there is none close enough.
using XrArcNav = std::function<std::optional<XrVec3>(const XrVec3& point)>;

struct XrTeleportArcOptions {
    float launchSpeed = 7.0f;      // m/s along the aim direction
    float gravity = 9.81f;         // m/s²
    float timeStep = 0.025f;       // seconds per arc segment
    int maxSegments = 120;
    float maxSlopeDegrees = 35.0f; // steeper landing surfaces are refused
    float maxDistance = 15.0f;     // horizontal, from the aim origin; keep ≤ XrTeleporter::maxDistance
    float minDropBelowOrigin = -50.0f; // stop the arc once it falls this far (negative = below the aim origin)
};

enum class XrArcStatus : std::uint8_t { NoHit, Invalid, TooSteep, TooFar, OffNav, Valid };

struct XrTeleportArc {
    std::vector<XrVec3> points;  // polyline for drawing, ends at the hit when there is one
    XrArcStatus status = XrArcStatus::NoHit;
    XrVec3 hitPoint{}, hitNormal{0, 1, 0};
    XrVec3 target{};             // landing point after the navigation snap (valid only when status == Valid)
    bool valid() const { return status == XrArcStatus::Valid; }
};

// Cast a ballistic arc from an aim pose (forward = −Z of the orientation).
inline XrTeleportArc computeTeleportArc(const lib::gameplay::enhanced::XrPose& aim, const XrArcRay& ray,
                                        const XrArcNav& nav = {}, const XrTeleportArcOptions& o = {}) {
    XrTeleportArc arc;
    if (!aim.valid || !ray) return arc;
    const XrVec3 dir = lib::gameplay::enhanced::xrRotate(aim.orientation, {0, 0, -1});
    XrVec3 p = aim.position;
    XrVec3 v{dir.x * o.launchSpeed, dir.y * o.launchSpeed, dir.z * o.launchSpeed};
    arc.points.push_back(p);
    const int segments = std::clamp(o.maxSegments, 1, 1000);
    const float dt = std::clamp(o.timeStep, 0.001f, 0.25f);
    for (int i = 0; i < segments; ++i) {
        const XrVec3 next{p.x + v.x * dt, p.y + v.y * dt - 0.5f * o.gravity * dt * dt, p.z + v.z * dt};
        v.y -= o.gravity * dt;
        if (auto hit = ray(p, next)) {
            arc.points.push_back(hit->point);
            arc.hitPoint = hit->point;
            const float nl = std::sqrt(hit->normal.x * hit->normal.x + hit->normal.y * hit->normal.y + hit->normal.z * hit->normal.z);
            arc.hitNormal = nl > 1e-6f ? XrVec3{hit->normal.x / nl, hit->normal.y / nl, hit->normal.z / nl} : XrVec3{0, 1, 0};
            const float dx = hit->point.x - aim.position.x, dz = hit->point.z - aim.position.z;
            const float cosMax = std::cos(std::clamp(o.maxSlopeDegrees, 0.0f, 90.0f) * 0.017453292519943295f);
            if (!hit->walkable) arc.status = XrArcStatus::Invalid;
            else if (arc.hitNormal.y < cosMax) arc.status = XrArcStatus::TooSteep;
            else if (std::sqrt(dx * dx + dz * dz) > o.maxDistance) arc.status = XrArcStatus::TooFar;
            else if (nav) {
                if (auto snapped = nav(hit->point)) { arc.target = *snapped; arc.status = XrArcStatus::Valid; }
                else arc.status = XrArcStatus::OffNav;
            } else { arc.target = hit->point; arc.status = XrArcStatus::Valid; }
            return arc;
        }
        p = next;
        arc.points.push_back(p);
        if (p.y - aim.position.y < o.minDropBelowOrigin) break;
    }
    return arc;
}

// Adapter for the engine's physics::Scene (or anything with raycast(origin, translation, filter) returning
// {body, point, normal, fraction}); the filter type is the scene's own.
template <class Scene, class Filter>
XrArcRay physicsArcRay(const Scene& scene, Filter filter) {
    return [&scene, filter](const XrVec3& from, const XrVec3& to) -> std::optional<XrArcHit> {
        const auto hit = scene.raycast({from.x, from.y, from.z}, {to.x - from.x, to.y - from.y, to.z - from.z}, filter);
        if (!(hit.fraction < 1.0f)) return std::nullopt;
        return XrArcHit{{hit.point.x, hit.point.y, hit.point.z}, {hit.normal.x, hit.normal.y, hit.normal.z}, true};
    };
}

// ---- Presentation driver --------------------------------------------------------------------------------
enum class XrTeleportPhase : std::uint8_t { Idle, Aiming, FadingOut, FadingIn };

struct XrTeleportDriverOptions {
    std::string aimAction = "TeleportAim";
    lib::gameplay::enhanced::XrHand hand = lib::gameplay::enhanced::XrHand::Right;
    float fadeOutSeconds = 0.12f, fadeInSeconds = 0.18f;  // 0 = instant
    XrTeleportArcOptions arc{};
};

class XrTeleportDriver {
public:
    explicit XrTeleportDriver(Entity rig, XrTeleportDriverOptions options = {}) : rig_(rig), options_(std::move(options)) {}

    // Call once per frame after InputFlow::update(). `aimWorld` is the aiming hand's world pose (XrRigDriver::worldPose
    // of LeftAim/RightAim) and `headOffsetWorld` head − rig origin in
    // world axes (so the player's head, not the rig origin, lands on the target). Returns the jump on the frame the
    // screen is fully faded out.
    std::optional<XrTeleportCommand> update(const lib::gameplay::enhanced::InputFlow& input,
                                            const lib::gameplay::enhanced::XrPose& aimWorld, XrVec3 headOffsetWorld,
                                            float dt, const XrArcRay& ray, const XrArcNav& nav = {}) {
        if (!(dt > 0) || !std::isfinite(dt)) dt = 0;
        const auto* s = input.state(options_.aimAction);
        const bool held = s && s->active;
        std::optional<XrTeleportCommand> out;
        switch (phase_) {
        case XrTeleportPhase::Idle:
            arc_ = {};
            if (held) { phase_ = XrTeleportPhase::Aiming; arc_ = computeTeleportArc(aimWorld, ray, nav, options_.arc); }
            break;
        case XrTeleportPhase::Aiming:
            if (held) { arc_ = computeTeleportArc(aimWorld, ray, nav, options_.arc); break; }
            if (arc_.valid()) {
                pending_.rig = rig_;
                pending_.target = {xrReal(arc_.target.x - headOffsetWorld.x), xrReal(arc_.target.y), xrReal(arc_.target.z - headOffsetWorld.z)};
                phase_ = XrTeleportPhase::FadingOut;
                if (options_.fadeOutSeconds <= 0) { fade_ = 1; out = pending_; phase_ = XrTeleportPhase::FadingIn; }
            } else phase_ = XrTeleportPhase::Idle;
            arc_.points.clear();
            break;
        case XrTeleportPhase::FadingOut:
            fade_ = std::min(1.0f, fade_ + dt / options_.fadeOutSeconds);
            if (fade_ >= 1) { out = pending_; phase_ = XrTeleportPhase::FadingIn; }
            break;
        case XrTeleportPhase::FadingIn:
            fade_ = options_.fadeInSeconds > 0 ? std::max(0.0f, fade_ - dt / options_.fadeInSeconds) : 0.0f;
            if (fade_ <= 0) phase_ = XrTeleportPhase::Idle;
            break;
        }
        return out;
    }

    // Focus or tracking lost: drop the aim, finish any fade without jumping.
    void cancel() {
        if (phase_ == XrTeleportPhase::Aiming || phase_ == XrTeleportPhase::Idle) { phase_ = XrTeleportPhase::Idle; fade_ = 0; }
        else if (phase_ == XrTeleportPhase::FadingOut) phase_ = XrTeleportPhase::FadingIn;
        arc_ = {};
    }

    XrTeleportPhase phase() const { return phase_; }
    const XrTeleportArc& arc() const { return arc_; }  // draw while phase() == Aiming; colour by arc().valid()
    float fade() const { return fade_; }               // 0..1 black overlay strength for the post stack
    Entity rig() const { return rig_; }

private:
    Entity rig_;
    XrTeleportDriverOptions options_;
    XrTeleportPhase phase_ = XrTeleportPhase::Idle;
    XrTeleportArc arc_;
    XrTeleportCommand pending_;
    float fade_ = 0;
};

} // namespace aiverse::xr
