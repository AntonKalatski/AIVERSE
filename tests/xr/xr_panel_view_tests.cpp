// AIVERSE XR stage X6b: drawing in-world panels — the panel quad matrix, laser and cursor from the world UI driver
// (ray beam, pressed state, poke cursor, idle beam) and the beam box matrix. The GPU half (UiLayer into a render
// target, quad through Renderer3D) runs in demos/xr-room (check.cjs).
#include "engine/xr/XrPanelView.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::Entity;
using aiverse::Real;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR panel view failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-4) { return std::abs(a - b) <= eps; }
static Real r(float v) { return Real::fromRatio(std::llround(v * 65536.0), 65536); }

static aiverse::render::float3 apply(const aiverse::render::mat4& m, aiverse::render::float3 p) {
    return {m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3),
            m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3),
            m.at(2, 0) * p.x + m.at(2, 1) * p.y + m.at(2, 2) * p.z + m.at(2, 3)};
}

int main() {
    // ---- Panel quad: unit quad corners land on the panel rectangle ----
    aiverse::World world;
    const Entity panel = world.create();
    {
        auto& t = world.add<aiverse::Transform>(panel);
        t.pos = {r(0.5f), r(1.4f), r(-1.2f)};
        t.yaw = aiverse::Fixed::fromRatio(1, 8);  // turned 45° left
    }
    world.add<ax::XrWorldPanel>(panel).pitch = Real::fromRatio(1, 24);  // tilted 15° up
    const auto panels = ax::collectXrPanels(world);
    CHECK(panels.size() == 1);
    const auto& f = panels[0];
    const auto m = ax::panelWorldMatrix(f);
    const auto c = apply(m, {0, 0, 0});
    CHECK(near(c.x, f.centre.x) && near(c.y, f.centre.y) && near(c.z, f.centre.z));
    const auto tr = apply(m, {0.5f, 0.5f, 0});   // top-right corner
    CHECK(near(tr.x, f.centre.x + f.right.x * f.halfWidth + f.up.x * f.halfHeight));
    CHECK(near(tr.y, f.centre.y + f.right.y * f.halfWidth + f.up.y * f.halfHeight));
    CHECK(near(tr.z, f.centre.z + f.right.z * f.halfWidth + f.up.z * f.halfHeight));
    const auto front = apply(m, {0, 0, 1});      // +Z of the quad is the panel normal
    CHECK(near(front.x - c.x, f.normal.x) && near(front.y - c.y, f.normal.y) && near(front.z - c.z, f.normal.z));
    // The point a ray hits at uv (0.25, 0.75) is the quad point (-0.25, -0.25): texture and hit agree.
    {
        const auto q = apply(m, {-0.25f, -0.25f, 0});
        const ax::XrVec3 origin{q.x + f.normal.x, q.y + f.normal.y, q.z + f.normal.z};
        const auto h = ax::rayPanel(f, origin, {-f.normal.x, -f.normal.y, -f.normal.z}, 5);
        CHECK(h && near(h->u, 0.25f, 1e-3) && near(h->v, 0.75f, 1e-3));
    }

    // ---- Laser from the driver ----
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    ei::XrInput xr(input);
    ei::XrFrame fr;
    fr.controllers[1].active = true;
    ax::XrWorldUiDriver ui;
    std::array<ei::XrPose, 2> aims{}, tips{};
    auto frame = [&](float trigger) {
        fr.controllers[1].button(ei::XrButton::Trigger) = trigger;
        fr.controllers[1].axis(ei::XrAxis::Trigger) = trigger;
        xr.submit(fr);
        input.update(1.0f / 72);
        return ui.update(input, aims, tips, panels);
    };
    // Aim from 1 m in front of the panel centre, straight at it.
    const ax::XrVec3 eye{f.centre.x + f.normal.x, f.centre.y + f.normal.y, f.centre.z + f.normal.z};
    {
        // Orientation whose −Z is −normal: yaw 45° left, pitch 15° down (looking at the up-tilted face).
        const float yaw = 3.14159265f / 4, pitch = -3.14159265f / 12;
        const ei::XrQuat qy{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
        const ei::XrQuat qx{std::sin(pitch * 0.5f), 0, 0, std::cos(pitch * 0.5f)};
        aims[1] = {eye, {qy.w * qx.x, qy.y * qx.w, -qy.y * qx.x, qy.w * qx.w}, true};
    }
    frame(0);
    CHECK(ui.mode(ei::XrHand::Right) == ax::XrUiMode::Ray);
    auto l = ax::xrLaser(ui, ei::XrHand::Right, aims[1], panels);
    CHECK(l.beam && l.cursor && !l.pressed && l.panel == panel);
    CHECK(near(l.start.x, eye.x) && near(l.end.x, f.centre.x, 2e-3) && near(l.end.y, f.centre.y, 2e-3));
    // Cursor sits just in front of the face, along the normal.
    CHECK(near(l.cursorPoint.x - l.end.x, f.normal.x * 0.002f, 1e-5) && near(l.cursorPoint.y - l.end.y, f.normal.y * 0.002f, 1e-5));
    frame(1);
    l = ax::xrLaser(ui, ei::XrHand::Right, aims[1], panels);
    CHECK(l.pressed && l.beam);
    frame(0);
    // Beam box: unit z from start to end with the requested thickness.
    {
        const auto b = ax::laserWorldMatrix(l.start, l.end, 0.004f);
        const auto s = apply(b, {0, 0, 0}), e = apply(b, {0, 0, 1}), side = apply(b, {1, 0, 0.5f});
        CHECK(near(s.x, l.start.x) && near(s.y, l.start.y) && near(s.z, l.start.z));
        CHECK(near(e.x, l.end.x) && near(e.y, l.end.y) && near(e.z, l.end.z));
        const auto mid = apply(b, {0, 0, 0.5f});
        const float dx = side.x - mid.x, dy = side.y - mid.y, dz = side.z - mid.z;
        CHECK(near(std::sqrt(dx * dx + dy * dy + dz * dz), 0.004f, 1e-6));
        CHECK(near(dx * f.normal.x + dy * f.normal.y + dz * f.normal.z, 0, 1e-4));  // across the beam
        const auto zero = ax::laserWorldMatrix(l.start, l.start, 0.004f);
        const auto z = apply(zero, {1, 1, 1});
        CHECK(near(z.x, l.start.x) && near(z.y, l.start.y));   // degenerate beam collapses to a point
    }

    // ---- Pointing away: no beam unless an idle length is asked for ----
    aims[1].orientation = {0, 1, 0, 0};  // turned around
    frame(0);
    CHECK(ui.mode(ei::XrHand::Right) == ax::XrUiMode::None);
    l = ax::xrLaser(ui, ei::XrHand::Right, aims[1], panels);
    CHECK(!l.beam && !l.cursor && !l.panel.valid());
    l = ax::xrLaser(ui, ei::XrHand::Right, aims[1], panels, 0.3f);
    CHECK(l.beam && !l.cursor);
    const float dx = l.end.x - l.start.x, dy = l.end.y - l.start.y, dz = l.end.z - l.start.z;
    CHECK(near(std::sqrt(dx * dx + dy * dy + dz * dz), 0.3f) && near(dz, 0.3f));  // forward of a half-turn is +Z

    // ---- Poke: cursor only ----
    aims[1] = {};
    fr.controllers[1].active = false;
    tips[0] = {{f.centre.x + f.normal.x * 0.02f, f.centre.y + f.normal.y * 0.02f, f.centre.z + f.normal.z * 0.02f}, {}, true};
    frame(0);
    CHECK(ui.mode(ei::XrHand::Left) == ax::XrUiMode::Poke);
    l = ax::xrLaser(ui, ei::XrHand::Left, aims[0], panels, 0.3f);
    CHECK(!l.beam && l.cursor && l.panel == panel && !l.pressed);

    std::cout << "xr panel view: quad matrix, uv agreement, ray laser + cursor, pressed, beam box, idle beam, poke cursor passed\n";
    return 0;
}
