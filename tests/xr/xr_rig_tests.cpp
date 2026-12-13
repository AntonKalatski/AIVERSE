// AIVERSE XR stage X3: XR rig — validated, quantised rig commands in the ECS tick; presentation driver
// (head-relative move, snap/smooth turn with hysteresis, recentering, world poses, comfort vignette).
#include "engine/xr/XrRig.h"
#include "engine/xr/XrRigPersistence.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::Real;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR rig failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }
static constexpr float kHalfPi = 1.57079632679489662f;   // no M_PI: MSVC needs _USE_MATH_DEFINES
static ei::XrQuat yawQ(float a) { return {0, std::sin(a / 2), 0, std::cos(a / 2)}; }

int main() {
    // ---- Simulation: commands -----------------------------------------------------------------------
    aiverse::World world;
    const aiverse::Entity rig = world.create();
    world.add<aiverse::Transform>(rig);
    world.add<ax::XrRig>(rig);
    const Real tick = Real::fromRatio(1, 50);
    ax::XrRigCommand c{rig, {ax::xrReal(0.02f), Real{}, ax::xrReal(-0.03f)}, Real{}};
    ax::applyXrRigCommands(world, std::span(&c, 1), tick);
    auto &t = world.get<aiverse::Transform>(rig);
    CHECK(near(t.pos.x.toDouble(), 0.02) && near(t.pos.z.toDouble(), -0.03) && t.pos.y == Real{});
    // Speed limit: 2 m/s × 0.02 s × 1.05 = 0.042 m.
    c.move = {ax::xrReal(1.0f), Real{}, Real{}};
    ax::applyXrRigCommands(world, std::span(&c, 1), tick);
    CHECK(near(t.pos.x.toDouble(), 0.02 + 0.042, 1e-4));
    // Turn: snap 30° allowed, more is clamped; yaw wraps into [0,1).
    c.move = {};
    c.turn = Real::fromRatio(-1, 2);
    ax::applyXrRigCommands(world, std::span(&c, 1), tick);
    CHECK(near(t.yaw.toDouble(), 1.0 - 30.0 / 360.0, 1e-4));
    world.get<ax::XrRig>(rig).turnMode = ax::XrTurnMode::Off;
    c.turn = Real::fromRatio(1, 12);
    ax::applyXrRigCommands(world, std::span(&c, 1), tick);
    CHECK(near(t.yaw.toDouble(), 1.0 - 30.0 / 360.0, 1e-4));
    // Foreign / dead entities and non-finite input are ignored.
    ax::XrRigCommand bad{world.create(), {ax::xrReal(1), Real{}, Real{}}, Real{}};
    ax::applyXrRigCommands(world, std::span(&bad, 1), tick);
    CHECK(ax::xrReal(std::nanf("")) == Real{} && ax::xrReal(INFINITY) == Real{});
    // Quantisation is a pure function of the float: same input → same bits.
    CHECK(ax::xrReal(0.123456f).bits() == ax::xrReal(0.123456f).bits());

    // Persistence: the rig tuning round-trips through the save archive.
    {
        ax::XrRig saved;
        saved.moveSpeed = Real::fromRatio(3, 2);
        saved.turnMode = ax::XrTurnMode::Smooth;
        saved.localUser = 2;
        std::string bytes;
        { aiverse::Archive w(&bytes); ax::io(w, saved); }
        ax::XrRig loaded;
        { aiverse::Archive r(bytes); ax::io(r, loaded); }
        CHECK(loaded == saved);
    }

    // ---- Presentation: driver --------------------------------------------------------------------------
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    ei::XrInput xr(input);
    ax::XrRig tuning;
    ax::XrRigDriver driver(rig);
    ei::XrFrame f;
    f.head = {{0.3f, 1.7f, -0.2f}, yawQ(kHalfPi), true};  // looking left (−X)
    f.controllers[0].active = f.controllers[1].active = true;
    f.controllers[0].grip = {{-0.2f, 1.2f, -0.4f}, {}, true};
    f.controllers[0].axis(ei::XrAxis::ThumbstickY) = 1;            // push forward
    xr.submit(f);
    input.update(0.016f);
    auto cmd = driver.update(input, xr, tuning, 0.0f, 0.5f);
    // Forward = where the head looks (−X), 2 m/s × 0.5 s = 1 m.
    CHECK(near(cmd.move.x.toDouble(), -1.0, 2e-3) && near(cmd.move.z.toDouble(), 0.0, 2e-3) && cmd.turn == Real{});
    CHECK(driver.vignette() > 0.3f);
    CHECK(driver.pose(ax::XrNode::LeftGrip).valid && !driver.pose(ax::XrNode::RightGrip).valid);
    // Snap turn: right stick right → one snap right (negative), then nothing until the stick returns.
    f.controllers[0].axis(ei::XrAxis::ThumbstickY) = 0;
    f.controllers[1].axis(ei::XrAxis::ThumbstickX) = 1;
    xr.submit(f); input.update(0.016f);
    cmd = driver.update(input, xr, tuning, 0.0f, 0.016f);
    CHECK(cmd.turn == -tuning.snapTurn);
    xr.submit(f); input.update(0.016f);
    CHECK(driver.update(input, xr, tuning, 0.0f, 0.016f).turn == Real{});
    f.controllers[1].axis(ei::XrAxis::ThumbstickX) = 0;
    xr.submit(f); input.update(0.016f);
    driver.update(input, xr, tuning, 0.0f, 0.016f);
    f.controllers[1].axis(ei::XrAxis::ThumbstickX) = -1;
    xr.submit(f); input.update(0.016f);
    CHECK(driver.update(input, xr, tuning, 0.0f, 0.016f).turn == tuning.snapTurn);
    // Smooth turn: proportional to stick and dt; vignette follows.
    tuning.turnMode = ax::XrTurnMode::Smooth;
    cmd = driver.update(input, xr, tuning, 0.0f, 0.1f);
    CHECK(near(cmd.turn.toDouble(), 0.25 * 0.1, 1e-4));
    // Vignette fades out when still.
    f.controllers[1].axis(ei::XrAxis::ThumbstickX) = 0;
    xr.submit(f); input.update(0.016f);
    for (int i = 0; i < 120; ++i) driver.update(input, xr, tuning, 0.0f, 0.016f);
    CHECK(driver.vignette() < 0.01f);
    // Recenter: the head becomes the rig origin, looking along −Z.
    driver.recenter(xr);
    driver.update(input, xr, tuning, 0.0f, 0.016f);
    const auto head = driver.pose(ax::XrNode::Head);
    CHECK(near(head.position.x, 0) && near(head.position.z, 0) && near(head.position.y, 1.7f));
    CHECK(near(ax::XrRigDriver::yawOf(head), 0));
    // World pose: rig at (5,0,5) turned a quarter left; a hand 0.5 m in front of the head ends up at −X of the rig.
    f.controllers[0].grip = {{0.3f - 0.5f, 1.2f, -0.2f}, yawQ(kHalfPi), true};  // 0.5 m along the recentered forward (−X in raw space)
    xr.submit(f); input.update(0.016f);
    driver.update(input, xr, tuning, 0.25f, 0.016f);
    const auto w = driver.worldPose(ax::XrNode::LeftGrip, {5, 0, 5}, 0.25f);
    CHECK(w.valid && near(w.position.x, 4.5f) && near(w.position.z, 5.0f) && near(w.position.y, 1.2f));
    std::cout << "XR rig: commands, limits, wrap, quantisation, head-relative move, snap/smooth turn, vignette, recenter, world poses passed\n";
    return 0;
}
