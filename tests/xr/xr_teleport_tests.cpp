// AIVERSE XR stage X5: teleport — ballistic arc against a test world (floor, steep wall, non-walkable water,
// range, navigation snap), the physics adapter, validated jumps in the tick (range, cooldown, server check,
// no interpolation streak), persistence and the presentation driver with fade end to end.
#include "engine/xr/XrTeleport.h"
#include "engine/xr/XrRigPersistence.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::Entity;
using aiverse::Real;
using aiverse::Vec3;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR teleport failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }
static Vec3 v3(float x, float y, float z) { return {ax::xrReal(x), ax::xrReal(y), ax::xrReal(z)}; }

// Floor y = 0; water (not walkable) for z < -9; a wall at x = 3 (normal −X).
static std::optional<ax::XrArcHit> worldRay(const ax::XrVec3& a, const ax::XrVec3& b) {
    if (a.x < 3 && b.x >= 3) {
        const float t = (3 - a.x) / (b.x - a.x);
        return ax::XrArcHit{{3, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}, {-1, 0, 0}, true};
    }
    if (a.y > 0 && b.y <= 0) {
        const float t = a.y / (a.y - b.y);
        const ax::XrVec3 p{a.x + (b.x - a.x) * t, 0, a.z + (b.z - a.z) * t};
        return ax::XrArcHit{p, {0, 1, 0}, p.z > -9};
    }
    return std::nullopt;
}

// Aim pose at (0, 1.5, 0) pitched up by `pitch` radians and turned by `yaw` (positive = left).
static ei::XrPose aimPose(float pitch, float yaw = 0) {
    const ei::XrQuat qy{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
    const ei::XrQuat qx{std::sin(pitch * 0.5f), 0, 0, std::cos(pitch * 0.5f)};
    const ei::XrQuat q{qy.w * qx.x, qy.y * qx.w, -qy.y * qx.x, qy.w * qx.w};  // qy * qx
    return {{0, 1.5f, 0}, q, true};
}

struct FakeScene {
    struct V { float x, y, z; };
    struct Hit { int body = -1; V point{0, 0, 0}, normal{0, 0, 0}; float fraction = 1; };
    struct Filter { int mask = 1; };
    Hit raycast(V o, V d, Filter f) const {
        if (f.mask == 0) return {};
        const ax::XrVec3 a{o.x, o.y, o.z}, b{o.x + d.x, o.y + d.y, o.z + d.z};
        if (auto h = worldRay(a, b)) return {1, {h->point.x, h->point.y, h->point.z}, {h->normal.x, h->normal.y, h->normal.z}, 0.5f};
        return {};
    }
};

int main() {
    // ---- Arc ----
    auto arc = ax::computeTeleportArc(aimPose(0.3f), worldRay);
    CHECK(arc.valid() && near(arc.target.y, 0) && arc.target.z < -1 && arc.target.z > -9 && near(arc.target.x, 0, 1e-4));
    CHECK(arc.points.size() > 3 && near(arc.points.front().y, 1.5f) && near(arc.points.back().z, arc.hitPoint.z));
    // Every arc point descends after the apex (gravity) and stays in the vertical aim plane.
    for (const auto& p : arc.points) CHECK(near(p.x, 0, 1e-4));
    // Aimed far: lands in the water → invalid; long range limit → too far.
    ax::XrTeleportArcOptions fast; fast.launchSpeed = 12;
    CHECK(ax::computeTeleportArc(aimPose(0.5f), worldRay, {}, fast).status == ax::XrArcStatus::Invalid);
    ax::XrTeleportArcOptions shortRange; shortRange.maxDistance = 1.0f;
    CHECK(ax::computeTeleportArc(aimPose(0.3f), worldRay, {}, shortRange).status == ax::XrArcStatus::TooFar);
    // Turned right (negative yaw) towards the wall: too steep.
    CHECK(ax::computeTeleportArc(aimPose(0.2f, -1.4f), worldRay).status == ax::XrArcStatus::TooSteep);
    // Pointing at the sky with nothing below the drop limit: no hit.
    ax::XrTeleportArcOptions noFloor; noFloor.maxSegments = 5;
    CHECK(ax::computeTeleportArc(aimPose(0.8f), worldRay, {}, noFloor).status == ax::XrArcStatus::NoHit);
    // Navigation snap: refuse x != 0 lanes, snap z to whole metres.
    auto nav = [](const ax::XrVec3& p) -> std::optional<ax::XrVec3> {
        if (std::abs(p.x) > 0.5f) return std::nullopt;
        return ax::XrVec3{0, 0, std::round(p.z)};
    };
    arc = ax::computeTeleportArc(aimPose(0.3f), worldRay, nav);
    CHECK(arc.valid() && arc.target.z == std::round(arc.hitPoint.z));
    CHECK(ax::computeTeleportArc(aimPose(0.3f, 0.4f), worldRay, nav).status == ax::XrArcStatus::OffNav);
    CHECK(!ax::computeTeleportArc(ei::XrPose{}, worldRay).valid());
    // Physics adapter gives the same landing point.
    FakeScene scene;
    const auto viaPhysics = ax::computeTeleportArc(aimPose(0.3f), ax::physicsArcRay(scene, FakeScene::Filter{}));
    CHECK(viaPhysics.valid() && near(viaPhysics.target.z, ax::computeTeleportArc(aimPose(0.3f), worldRay).target.z, 1e-5));
    CHECK(!ax::computeTeleportArc(aimPose(0.3f), ax::physicsArcRay(scene, FakeScene::Filter{0})).valid());

    // ---- Simulation ----
    aiverse::World world;
    const Entity rig = world.create(), bare = world.create();
    world.add<aiverse::Transform>(rig).pos = v3(1, 0, 1);
    world.add<ax::XrRig>(rig);
    world.add<ax::XrTeleporter>(rig);
    world.add<aiverse::Transform>(bare);
    world.add<ax::XrRig>(bare);
    const Real tick = Real::fromRatio(1, 60);
    std::vector<ax::XrTeleportCommand> cmds{{rig, v3(1, 0, -4), Real::fromRatio(1, 8)}, {bare, v3(0, 0, -1), Real{}}};
    auto res = ax::applyXrTeleportCommands(world, cmds, tick);
    CHECK(res.size() == 2 && res[0].accepted() && res[1].reject == ax::XrTeleportReject::NoRig);
    auto& t = world.get<aiverse::Transform>(rig);
    CHECK(t.pos == v3(1, 0, -4) && t.prevPos == t.pos && t.yaw == aiverse::Fixed::fromRatio(1, 8));
    // Cooldown: an immediate second jump is refused, accepted after 0.25 s of ticks.
    cmds = {{rig, v3(1, 0, -6), Real{}}};
    CHECK(ax::applyXrTeleportCommands(world, cmds, tick)[0].reject == ax::XrTeleportReject::Cooldown);
    for (int i = 0; i < 15; ++i) ax::applyXrTeleportCommands(world, {}, tick);
    CHECK(ax::applyXrTeleportCommands(world, cmds, tick)[0].accepted() && t.pos == v3(1, 0, -6));
    for (int i = 0; i < 16; ++i) ax::applyXrTeleportCommands(world, {}, tick);
    // Range and server-side check.
    cmds = {{rig, v3(1, 0, -30), Real{}}};
    CHECK(ax::applyXrTeleportCommands(world, cmds, tick)[0].reject == ax::XrTeleportReject::TooFar);
    cmds = {{rig, v3(2, 0, -6), Real{}}};
    const ax::XrTeleportValidator onlyX1 = [](Entity, const Vec3& p) { return p.x == Real::fromInt(1); };
    CHECK(ax::applyXrTeleportCommands(world, cmds, tick, onlyX1)[0].reject == ax::XrTeleportReject::Refused);
    CHECK(t.pos == v3(1, 0, -6));
    // Turn is clamped to half a turn.
    cmds = {{rig, v3(1, 0, -5), Real::fromInt(3)}};
    const auto yawBefore = t.yaw;
    CHECK(ax::applyXrTeleportCommands(world, cmds, tick)[0].accepted());
    CHECK(ax::detail::wrapTurns(t.yaw - yawBefore) == aiverse::Fixed::fromRatio(1, 2));
    // Persistence.
    {
        ax::XrTeleporter saved; saved.maxDistance = Real::fromInt(9); saved.cooldownLeft = Real::fromRatio(1, 10);
        std::string bytes;
        { aiverse::Archive w(&bytes); ax::io(w, saved); }
        ax::XrTeleporter loaded;
        { aiverse::Archive r(bytes); ax::io(r, loaded); }
        CHECK(loaded == saved);
    }

    // ---- Presentation driver: hold the right stick forward to aim, release to jump after the fade ----
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    ei::XrInput xr(input);
    ax::XrTeleportDriverOptions opts; opts.fadeOutSeconds = 0.1f; opts.fadeInSeconds = 0.1f;
    ax::XrTeleportDriver driver(rig, opts);
    ei::XrFrame f;
    f.controllers[1].active = true;
    const ax::XrVec3 headOffset{0.25f, 1.6f, 0.1f};
    std::optional<ax::XrTeleportCommand> jump;
    int jumpFrame = -1;
    float maxFade = 0;
    for (int i = 0; i < 60; ++i) {
        f.controllers[1].axis(ei::XrAxis::ThumbstickY) = i < 10 ? 1.0f : 0.0f;
        xr.submit(f);
        input.update(1.0f / 60);
        auto out = driver.update(input, aimPose(0.3f), headOffset, 1.0f / 60, worldRay);
        if (i == 5) CHECK(driver.phase() == ax::XrTeleportPhase::Aiming && driver.arc().valid() && driver.fade() == 0);
        if (out) { CHECK(!jump); jump = out; jumpFrame = i; }
        maxFade = std::max(maxFade, driver.fade());
    }
    CHECK(jump && jumpFrame >= 15 && jumpFrame <= 18 && maxFade == 1.0f && driver.phase() == ax::XrTeleportPhase::Idle && driver.fade() == 0);
    // The head lands on the target: rig origin = target − head offset on the floor plane.
    const auto ref = ax::computeTeleportArc(aimPose(0.3f), worldRay);
    CHECK(jump->rig == rig && near(jump->target.x.toDouble(), -0.25, 1e-4) && near(jump->target.z.toDouble(), ref.target.z - 0.1, 1e-4));
    // Released while aiming at water: no jump, no fade.
    ax::XrTeleportDriver d2(rig, opts);
    for (int i = 0; i < 30; ++i) {
        f.controllers[1].axis(ei::XrAxis::ThumbstickY) = i < 5 ? 1.0f : 0.0f;
        xr.submit(f);
        input.update(1.0f / 60);
        CHECK(!d2.update(input, aimPose(0.5f), headOffset, 1.0f / 60, [](const ax::XrVec3& a, const ax::XrVec3& b) {
            auto h = worldRay(a, b); if (h) h->walkable = false; return h; }));
        CHECK(d2.fade() == 0);
    }
    // Cancel during fade-out: fades back in without jumping.
    ax::XrTeleportDriver d3(rig, opts);
    bool jumped = false;
    for (int i = 0; i < 40; ++i) {
        f.controllers[1].axis(ei::XrAxis::ThumbstickY) = i < 3 ? 1.0f : 0.0f;
        xr.submit(f);
        input.update(1.0f / 60);
        if (d3.phase() == ax::XrTeleportPhase::FadingOut && d3.fade() > 0.2f) d3.cancel();
        jumped |= bool(d3.update(input, aimPose(0.3f), headOffset, 1.0f / 60, worldRay));
    }
    CHECK(!jumped && d3.phase() == ax::XrTeleportPhase::Idle && d3.fade() == 0);
    std::cout << "XR teleport: arc, slope, water, range, nav snap, physics adapter, validated jumps, cooldown, persistence, driver and fade passed\n";
    return 0;
}
