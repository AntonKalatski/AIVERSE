// AIVERSE XR stage X4: grab and throw — validated grab commands in the tick, two-handed holds, throws with
// clamped speeds, persistence of holds, velocity-driven physics bridge on a test scene, throw velocity
// estimation and the presentation driver end to end.
#include "engine/xr/XrGrab.h"
#include "engine/xr/XrRigPersistence.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::Entity;
using aiverse::Real;
using aiverse::Vec3;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR grab failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }
static Vec3 v3(float x, float y, float z) { return {ax::xrReal(x), ax::xrReal(y), ax::xrReal(z)}; }

struct FakeScene {  // the subset of physics::Scene the bridge uses
    struct V { float x, y, z; };
    struct Q { float x, y, z, w; };
    std::map<int, V> pos, vel, spin;
    std::map<int, Q> rot;
    V position(int h) const { return pos.at(h); }
    Q rotation(int h) const { return rot.at(h); }
    bool setLinearVelocity(int h, V v) { vel[h] = v; return true; }
    bool setAngularVelocity(int h, V v) { spin[h] = v; return true; }
};

int main() {
    aiverse::World world;
    const Entity rig = world.create(), other = world.create(), box = world.create();
    world.add<aiverse::Transform>(rig);
    world.add<aiverse::Transform>(other).pos = v3(3, 0, 0);
    world.add<aiverse::Transform>(box).pos = v3(0.1f, 1.0f, -0.4f);
    world.add<ax::XrGrabbable>(box);
    auto grab = [&](Entity r, int hand, Vec3 handPos, bool remote = false) {
        ax::XrGrabCommand c; c.rig = r; c.target = box; c.hand = std::uint8_t(hand); c.op = ax::XrGrabOp::Grab;
        c.handPosition = handPos; c.remote = remote; return c;
    };
    // Out of reach, remote not allowed: refused.
    auto c = grab(rig, 1, v3(0.1f, 1.0f, 0.2f));
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(!world.has<ax::XrHeld>(box));
    c.remote = true;
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(!world.has<ax::XrHeld>(box));
    // Touching: held by the right hand.
    c = grab(rig, 1, v3(0.1f, 1.0f, -0.35f));
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(world.has<ax::XrHeld>(box) && world.get<ax::XrHeld>(box).hands == 2 && world.get<ax::XrHeld>(box).rig == rig);
    // Another rig cannot take it.
    c = grab(other, 0, v3(0.1f, 1.0f, -0.35f));
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(world.get<ax::XrHeld>(box).rig == rig);
    // Hold moves the target, clamped to maxHoldDistance (2.5 m) from the rig.
    ax::XrGrabCommand hold; hold.rig = rig; hold.target = box; hold.hand = 1; hold.op = ax::XrGrabOp::Hold;
    hold.position = v3(0, 1.5f, -0.5f);
    ax::applyXrGrabCommands(world, std::span(&hold, 1));
    CHECK(near(world.get<ax::XrHeld>(box).targetPosition.y.toDouble(), 1.5));
    hold.position = v3(0, 0, -10);
    ax::applyXrGrabCommands(world, std::span(&hold, 1));
    CHECK(near(world.get<ax::XrHeld>(box).targetPosition.length().toDouble(), 2.5, 1e-3));
    // The left hand without twoHanded switches the hold; the right hand's commands are then ignored.
    c = grab(rig, 0, v3(0.1f, 1.0f, -0.35f));
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(world.get<ax::XrHeld>(box).hands == 1);
    // Persistence of the hold.
    {
        std::string bytes;
        auto saved = world.get<ax::XrHeld>(box);
        { aiverse::Archive w(&bytes); ax::io(w, saved); }
        ax::XrHeld loaded;
        { aiverse::Archive r(bytes); ax::io(r, loaded); }
        CHECK(loaded == saved);
        ax::XrGrabbable g, g2; g.allowRemote = true; bytes.clear();
        { aiverse::Archive w(&bytes); ax::io(w, g); }
        { aiverse::Archive r(bytes); ax::io(r, g2); }
        CHECK(g == g2);
    }
    // Two-handed: both bits; releasing one keeps the hold, the second release throws (clamped to 20 m/s).
    world.get<ax::XrGrabbable>(box).twoHanded = true;
    c = grab(rig, 1, v3(0.1f, 1.0f, -0.35f));
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(world.get<ax::XrHeld>(box).hands == 3);
    ax::XrGrabCommand rel; rel.rig = rig; rel.target = box; rel.hand = 0; rel.op = ax::XrGrabOp::Release;
    CHECK(ax::applyXrGrabCommands(world, std::span(&rel, 1)).empty() && world.get<ax::XrHeld>(box).hands == 2);
    rel.hand = 1; rel.velocity = v3(0, 0, -50); rel.angularVelocity = v3(0, 1, 0);
    auto throws = ax::applyXrGrabCommands(world, std::span(&rel, 1));
    CHECK(throws.size() == 1 && !world.has<ax::XrHeld>(box));
    CHECK(near(throws[0].velocity.z.toDouble(), -20, 1e-3) && near(throws[0].angularVelocity.y.toDouble(), 1));
    // Remote grab when allowed.
    world.get<ax::XrGrabbable>(box).allowRemote = true;
    c = grab(rig, 1, v3(0.1f, 1.0f, 0.5f), true);
    ax::applyXrGrabCommands(world, std::span(&c, 1));
    CHECK(world.has<ax::XrHeld>(box));

    // ---- Physics bridge on a test scene --------------------------------------------------------------
    FakeScene scene;
    scene.pos[7] = {0, 1, 0};
    scene.rot[7] = {0, 0, 0, 1};
    auto& held = world.get<ax::XrHeld>(box);
    held.targetPosition = v3(0, 1.2f, 0);
    const float s = std::sin(0.25f), co = std::cos(0.25f);  // 0.5 rad about +Y
    held.targetOrientation = {Real{}, ax::xrReal(s), Real{}, ax::xrReal(co)};
    auto bodyOf = [&](Entity e) { return e == box ? std::optional<int>(7) : std::nullopt; };
    ax::driveHeldBodies(scene, world, bodyOf, 0.02f);
    CHECK(near(scene.vel[7].y, 10.0, 1e-2) && near(scene.vel[7].x, 0) && near(scene.spin[7].y, 25.0, 1e-2));
    ax::applyXrThrows(scene, throws, bodyOf);
    CHECK(near(scene.vel[7].z, -20, 1e-3));

    // ---- Throw estimator ------------------------------------------------------------------------------
    ax::XrThrowEstimator est;
    for (int i = 0; i <= 10; ++i) {
        const double t = i / 90.0;
        const float a = float(3.0 * t);  // 3 rad/s about +Y
        est.add(t, {float(2.0 * t), 1.0f, float(-4.0 * t)}, {0, std::sin(a / 2), 0, std::cos(a / 2)});
    }
    const auto [v, w] = est.estimate();
    CHECK(near(v.x, 2.0, 1e-3) && near(v.z, -4.0, 1e-3) && near(v.y, 0.0, 1e-3) && near(w.y, 3.0, 1e-2));

    // ---- Presentation driver end to end ----------------------------------------------------------------
    aiverse::World w2;
    const Entity rig2 = w2.create(), ball = w2.create();
    w2.add<aiverse::Transform>(rig2);
    w2.add<aiverse::Transform>(ball).pos = v3(0.2f, 1.0f, -0.3f);
    w2.add<ax::XrGrabbable>(ball);
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    ei::XrInput xr(input);
    ax::XrGrabDriver driver(rig2,
        [&](ax::XrVec3 p, float r) { const auto& b = w2.get<aiverse::Transform>(ball).pos;
            const float dx = p.x - float(b.x.toDouble()), dy = p.y - float(b.y.toDouble()), dz = p.z - float(b.z.toDouble());
            return std::sqrt(dx * dx + dy * dy + dz * dz) <= r ? ball : aiverse::kNullEntity; },
        nullptr,
        [&](Entity e) { const auto& b = w2.get<aiverse::Transform>(e).pos;
            return ei::XrPose{{float(b.x.toDouble()), float(b.y.toDouble()), float(b.z.toDouble())}, {}, true}; });
    ei::XrFrame f;
    f.controllers[1].active = true;
    std::array<ei::XrPose, 2> hands{}, aims{};
    double time = 0;
    std::vector<ax::XrThrow> launched;
    for (int i = 0; i < 20; ++i) {
        const bool pressed = i < 15;
        f.controllers[1].button(ei::XrButton::Grip) = pressed ? 1.0f : 0.0f;
        f.controllers[1].axis(ei::XrAxis::Grip) = pressed ? 1.0f : 0.0f;
        xr.submit(f);
        input.update(1.0f / 90);
        hands[1] = {{0.2f + float(i > 4 ? (i - 4) * 0.03 : 0.0), 1.0f, -0.25f}, {}, true};  // swing +X at 2.7 m/s after frame 4
        const auto cmds = driver.update(input, hands, aims, time);
        if (i == 0) CHECK(driver.grabbedThisFrame(ei::XrHand::Right) && driver.held(ei::XrHand::Right) == ball);
        const auto out = ax::applyXrGrabCommands(w2, cmds);
        launched.insert(launched.end(), out.begin(), out.end());
        time += 1.0 / 90;
    }
    CHECK(!driver.held(ei::XrHand::Right).valid() && !w2.has<ax::XrHeld>(ball));
    CHECK(launched.size() == 1 && near(launched[0].velocity.x.toDouble(), 2.7, 0.05));
    std::cout << "XR grab: reach, ownership, holds, two hands, throws, persistence, physics bridge, estimator, driver passed\n";
    return 0;
}
