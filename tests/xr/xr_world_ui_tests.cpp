// AIVERSE XR stage X6: in-world UI panels — panel frames from ECS (yaw, pitch), ray and poke hit tests, the
// driver's pointer events (hover, press, capture, release, leave), XR.UI context activation, two-hand ownership,
// poke hysteresis, cancel and persistence.
#include "engine/xr/XrWorldUi.h"
#include "engine/xr/XrRigPersistence.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::Entity;
using aiverse::Real;
using aiverse::Vec3;
using ET = aiverse::platform::EventType;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR world UI failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }
static Real r(float v) { return Real::fromRatio(std::llround(v * 65536.0), 65536); }

// Aim pose at `p` looking along −Z, turned by `yaw` radians (positive = left) and pitched by `pitch` radians.
static ei::XrPose aim(ei::XrVec3 p, float yaw = 0, float pitch = 0) {
    const ei::XrQuat qy{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
    const ei::XrQuat qx{std::sin(pitch * 0.5f), 0, 0, std::cos(pitch * 0.5f)};
    return {p, {qy.w * qx.x, qy.y * qx.w, -qy.y * qx.x, qy.w * qx.w}, true};
}
static int count(const std::vector<ax::XrUiEvent>& ev, ET t) {
    int n = 0;
    for (const auto& e : ev) n += e.event.type == t;
    return n;
}

int main() {
    aiverse::World world;
    const Entity panel = world.create(), side = world.create();
    world.add<aiverse::Transform>(panel).pos = {Real{}, r(1.5f), r(-1.0f)};
    // 0.6 × 0.4 m, 1200 × 800 px at density 2 → 600 × 400 points
    world.add<ax::XrWorldPanel>(panel).document = "ui/menu.xml";
    // A second panel to the left, turned a quarter turn to face +X.
    {
        auto& ts = world.add<aiverse::Transform>(side);
        ts.pos = {r(-2.0f), r(1.5f), Real{}};
        ts.yaw = aiverse::Fixed::fromRatio(1, 4);
    }
    world.add<ax::XrWorldPanel>(side).poke = false;

    auto panels = ax::collectXrPanels(world);
    CHECK(panels.size() == 2);
    const auto& front = panels[0].entity == panel ? panels[0] : panels[1];
    const auto& left = panels[0].entity == panel ? panels[1] : panels[0];
    CHECK(near(front.normal.z, 1) && near(front.logicalWidth, 600) && near(front.logicalHeight, 400));
    CHECK(near(left.normal.x, 1, 1e-5) && near(left.right.z, -1, 1e-5));

    // ---- Hit tests ----
    auto h = ax::rayPanel(front, {0, 1.5f, 0}, {0, 0, -1}, 5);
    CHECK(h && h->inside && near(h->u, 0.5f) && near(h->v, 0.5f) && near(h->x, 300) && near(h->y, 200) && near(h->distance, 1));
    h = ax::rayPanel(front, {0.15f, 1.6f, 0}, {0, 0, -1}, 5);  // right and up of centre
    CHECK(h && near(h->u, 0.75f) && near(h->v, 0.25f));
    CHECK(!ax::rayPanel(front, {0, 1.5f, -2}, {0, 0, 1}, 5));        // from behind: back face
    CHECK(!ax::rayPanel(front, {0.5f, 1.5f, 0}, {0, 0, -1}, 5));     // misses the rectangle
    CHECK(ax::rayPanel(front, {0.5f, 1.5f, 0}, {0, 0, -1}, 5, true)->u == 1.0f);  // captured: clamped
    CHECK(!ax::rayPanel(front, {0, 1.5f, 0}, {0, 0, -1}, 0.5f));     // out of range
    h = ax::rayPanel(left, {0, 1.5f, 0.1f}, {-1, 0, 0}, 5);
    CHECK(h && h->inside && near(h->u, 0.5f - 0.1f / 0.6f, 1e-4));  // +Z is the panel's left side
    // Pitched panel: tilted up 1/8 turn, a level ray still hits the centre, the normal points up.
    {
        ax::XrWorldPanel tilted; tilted.pitch = Real::fromRatio(1, 8);
        aiverse::Transform t; t.pos = world.get<aiverse::Transform>(panel).pos;
        const auto f = ax::panelFrame(panel, t, tilted);
        CHECK(f.normal.y > 0.7f && near(f.up.z, -0.70710678f, 1e-4));
        h = ax::rayPanel(f, {0, 1.5f, 0}, {0, 0, -1}, 5);
        CHECK(h && near(h->u, 0.5f) && near(h->v, 0.5f));
    }
    const auto pk = ax::pokePanel(front, {0.15f, 1.5f, -0.99f});
    CHECK(near(pk.distance, 0.01f, 1e-4) && near(pk.u, 0.75f) && pk.inside);

    // ---- Driver: ray, pinch/trigger select through XR.UI ----
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    CHECK(!input.isContextActive("XR.UI"));
    ei::XrInput xr(input);
    ei::XrFrame f;
    f.controllers[1].active = true;
    ax::XrWorldUiDriver ui;
    std::array<ei::XrPose, 2> aims{}, tips{};
    auto frame = [&](float trigger) {
        f.controllers[1].button(ei::XrButton::Trigger) = trigger;
        f.controllers[1].axis(ei::XrAxis::Trigger) = trigger;
        xr.submit(f);
        input.update(1.0f / 72);
        return ui.update(input, aims, tips, panels);
    };
    aims[1] = aim({0, 1.5f, 0});
    auto ev = frame(0);
    CHECK(ev.size() == 1 && ev[0].panel == panel && ev[0].event.type == ET::MouseMove && near(ev[0].event.x, 300));
    CHECK(ui.pointing(ei::XrHand::Right) && ui.hoverEntered(ei::XrHand::Right) && ui.mode(ei::XrHand::Right) == ax::XrUiMode::Ray);
    CHECK(input.isContextActive("XR.UI"));
    ev = frame(1);  // press
    CHECK(count(ev, ET::MouseDown) == 1 && ui.pressedThisFrame(ei::XrHand::Right) && !ui.hoverEntered(ei::XrHand::Right));
    // Drag off the panel while pressed: stays captured, coordinates clamp; no MouseUp yet.
    aims[1] = aim({0, 1.5f, 0}, -0.6f);
    ev = frame(1);
    CHECK(ev.size() == 1 && ev[0].panel == panel && ev[0].event.type == ET::MouseMove && near(ev[0].event.x, 600));
    ev = frame(0);  // release while off the panel
    CHECK(count(ev, ET::MouseUp) == 1 && !ui.pressed(ei::XrHand::Right));
    ev = frame(0);  // released and outside: leave (hover cleared), context off
    CHECK(ev.size() == 1 && ev[0].event.x < 0 && !ui.pointing(ei::XrHand::Right) && !input.isContextActive("XR.UI"));
    // Turn left to the side panel.
    aims[1] = aim({0, 1.5f, 0.1f}, 1.5707963f);
    ev = frame(0);
    CHECK(ev.size() == 1 && ev[0].panel == side);
    aims[1] = {};
    ev = frame(0);
    CHECK(ev.size() == 1 && ev[0].panel == side && ev[0].event.x < 0);

    // ---- Poke with hysteresis (left fingertip), poke wins over the ray of the same hand ----
    aims[0] = aim({0, 1.5f, 0});
    tips[0] = {{0.1f, 1.5f, -0.97f}, {}, true};   // 3 cm in front: hover
    ev = frame(0);
    CHECK(ui.mode(ei::XrHand::Left) == ax::XrUiMode::Poke && count(ev, ET::MouseDown) == 0);
    tips[0].position.z = -1.001f;                 // touching
    ev = frame(0);
    CHECK(count(ev, ET::MouseDown) == 1 && ui.pressed(ei::XrHand::Left));
    tips[0].position.z = -0.995f;                 // 5 mm back: still pressed (release at 12 mm)
    ev = frame(0);
    CHECK(count(ev, ET::MouseUp) == 0 && ui.pressed(ei::XrHand::Left));
    // The right ray cannot take the panel the left finger owns.
    aims[1] = aim({0, 1.5f, 0});
    ev = frame(0);
    CHECK(!ui.pointing(ei::XrHand::Right));
    tips[0].position.z = -0.98f;                  // 2 cm back: release
    ev = frame(0);
    CHECK(count(ev, ET::MouseUp) == 1 && !ui.pressed(ei::XrHand::Left));
    // Cancel (focus lost): releases and clears hover on every panel, context off.
    tips[0].position.z = -1.0f;
    frame(0);
    CHECK(ui.pressed(ei::XrHand::Left));
    ev = ui.cancel(input);
    CHECK(count(ev, ET::MouseUp) == 1 && !ui.pointing(ei::XrHand::Left) && !input.isContextActive("XR.UI"));

    // ---- Persistence ----
    {
        ax::XrWorldPanel saved = world.get<ax::XrWorldPanel>(panel);
        saved.pitch = Real::fromRatio(1, 16);
        saved.ray = false;
        std::string bytes;
        { aiverse::Archive w(&bytes); ax::io(w, saved); }
        ax::XrWorldPanel loaded;
        { aiverse::Archive rd(bytes); ax::io(rd, loaded); }
        CHECK(loaded == saved && loaded.document == "ui/menu.xml");
    }
    std::cout << "XR world UI: panel frames, ray/poke hits, hover/press/capture/leave, XR.UI context, ownership, poke hysteresis, cancel, persistence passed\n";
    return 0;
}
