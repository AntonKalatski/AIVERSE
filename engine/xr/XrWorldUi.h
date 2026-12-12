// AIVERSE XR · in-world UI panels (roadmap xr-ar, stage X6).
//
//  * Scene (ECS): a panel is an Entity with Transform (centre, yaw) + XrWorldPanel (size in metres, pitch, pixel
//    size and density of its UI document, which interactions it accepts). Saved and edited like any component.
//  * Presentation (client): XrWorldUiDriver points at panels with each hand's aim ray (pinch or trigger through the
//    UiSelectLeft / UiSelectRight actions of the XR.UI context) or touches them with the index fingertip (poke),
//    and produces ordinary platform::Event pointer events in the panel's logical points. The game forwards them to
//    the panel's UiLayer::handleEvent(), so widgets, focus and text input behave exactly as on a screen; there is
//    no second UI system. The driver activates the XR.UI InputFlow context only while a ray is on a panel, keeps
//    a pressed pointer captured by its panel, and reports per hand whether it points at UI (so grab and teleport
//    can stand down), the hit point for drawing a laser and cursor, and hover/press edges for a vibration tick.
// Coordinates: AIVERSE right-handed, +Y up, metres. A panel's face looks along its local +Z (towards a viewer
// standing in front of it); pitch tilts the face upward, in turns.
//
// GPU-TWIN: exempt — a handful of panels × two hands of ray/plane tests per frame; control code.
#pragma once

#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"
#include "engine/sim/CommonComponents.h"

#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aiverse::xr {

using lib::gameplay::enhanced::XrVec3;

// ---- Scene component ------------------------------------------------------------------------------------
struct XrWorldPanel {
    Real width = Real::fromRatio(6, 10), height = Real::fromRatio(4, 10);  // metres
    Real pitch{};                       // turns, positive tilts the face upward
    std::int32_t pixelWidth = 1200, pixelHeight = 800;  // UI target size (UiLayer::setViewport)
    Real density = Real::fromInt(2);    // pixels per logical point (UiLayer::setViewport)
    bool ray = true, poke = true;       // accepted interactions
    std::string document;               // UI document shown on the panel (game content path)
    bool operator==(const XrWorldPanel&) const = default;
};

// Presentation snapshot of one panel in world space.
struct XrPanelFrame {
    Entity entity = kNullEntity;
    XrVec3 centre{}, right{1, 0, 0}, up{0, 1, 0}, normal{0, 0, 1};
    float halfWidth = 0.3f, halfHeight = 0.2f;
    float logicalWidth = 600, logicalHeight = 400;  // pixel size / density
    bool ray = true, poke = true;
};

namespace detail {
inline float dot(XrVec3 a, XrVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline XrVec3 sub(XrVec3 a, XrVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline XrVec3 madd(XrVec3 a, XrVec3 d, float t) { return {a.x + d.x * t, a.y + d.y * t, a.z + d.z * t}; }
} // namespace detail

inline XrPanelFrame panelFrame(Entity e, const Transform& t, const XrWorldPanel& p) {
    constexpr double kTau = 6.283185307179586;
    const float yaw = float(t.yaw.toDouble() * kTau), pitch = float(p.pitch.toDouble() * kTau);
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    XrPanelFrame f;
    f.entity = e;
    f.centre = {float(t.pos.x.toDouble()), float(t.pos.y.toDouble()), float(t.pos.z.toDouble())};
    // Yaw about +Y (positive = left), then pitch about the panel's right axis (positive = face up).
    f.right = {cy, 0, -sy};
    f.normal = {sy * cp, sp, cy * cp};
    f.up = {-sy * sp, cp, -cy * sp};
    f.halfWidth = std::max(0.001f, float(p.width.toDouble()) * 0.5f);
    f.halfHeight = std::max(0.001f, float(p.height.toDouble()) * 0.5f);
    const float density = std::max(0.01f, float(p.density.toDouble()));
    f.logicalWidth = float(std::max(1, p.pixelWidth)) / density;
    f.logicalHeight = float(std::max(1, p.pixelHeight)) / density;
    f.ray = p.ray;
    f.poke = p.poke;
    return f;
}

// All panels in the world, for this frame (call after interpolation if panels move).
inline std::vector<XrPanelFrame> collectXrPanels(World& world) {
    std::vector<XrPanelFrame> out;
    world.each<XrWorldPanel>([&](Entity e, XrWorldPanel& p) {
        if (const auto* t = world.tryGet<Transform>(e)) out.push_back(panelFrame(e, *t, p));
    });
    return out;
}

struct XrPanelHit {
    Entity panel = kNullEntity;
    float distance = 0;   // along the ray (ray hits) or signed depth in front of the face (poke)
    float u = 0, v = 0;   // 0..1 from the top-left corner
    float x = 0, y = 0;   // logical points for platform::Event
    XrVec3 point{};
    bool inside = false;
};

namespace detail {
inline XrPanelHit uvHit(const XrPanelFrame& f, XrVec3 point, float distance) {
    const XrVec3 d = sub(point, f.centre);
    const float lx = dot(d, f.right), ly = dot(d, f.up);
    XrPanelHit h;
    h.panel = f.entity;
    h.distance = distance;
    h.point = point;
    h.inside = std::abs(lx) <= f.halfWidth && std::abs(ly) <= f.halfHeight;
    h.u = std::clamp(0.5f + lx / (2 * f.halfWidth), 0.0f, 1.0f);
    h.v = std::clamp(0.5f - ly / (2 * f.halfHeight), 0.0f, 1.0f);
    h.x = h.u * f.logicalWidth;
    h.y = h.v * f.logicalHeight;
    return h;
}
} // namespace detail

// Ray against the panel plane, front face only. With `clampToPanel` (captured pointer) a hit outside the rectangle
// is still returned with inside = false and clamped coordinates.
inline std::optional<XrPanelHit> rayPanel(const XrPanelFrame& f, XrVec3 origin, XrVec3 dir, float maxDistance,
                                          bool clampToPanel = false) {
    const float denom = detail::dot(dir, f.normal);
    if (!(denom < -1e-6f)) return std::nullopt;
    const float t = detail::dot(detail::sub(f.centre, origin), f.normal) / denom;
    if (!(t >= 0) || t > maxDistance) return std::nullopt;
    auto h = detail::uvHit(f, detail::madd(origin, dir, t), t);
    if (!h.inside && !clampToPanel) return std::nullopt;
    return h;
}

// Fingertip against the panel: distance = signed depth in front of the face (negative = pushed through).
inline XrPanelHit pokePanel(const XrPanelFrame& f, XrVec3 tip) {
    const float depth = detail::dot(detail::sub(tip, f.centre), f.normal);
    return detail::uvHit(f, detail::madd(tip, f.normal, -depth), depth);
}

// ---- Presentation driver --------------------------------------------------------------------------------
struct XrUiEvent {
    Entity panel = kNullEntity;
    platform::Event event;
};

enum class XrUiMode : std::uint8_t { None, Ray, Poke };

struct XrWorldUiDriverOptions {
    std::string context = "XR.UI";
    int contextPriority = 10;
    std::array<std::string, 2> selectActions{"UiSelectLeft", "UiSelectRight"};
    float maxRayDistance = 5.0f;
    float pokeHover = 0.05f;      // fingertip closer than this in front of a panel → poke mode
    float pokePress = 0.0f;       // touching the face presses
    float pokeRelease = 0.012f;   // back out this far to release (hysteresis)
    float pokeBehind = 0.04f;     // deeper than this behind the face no longer counts as a touch
};

class XrWorldUiDriver {
public:
    explicit XrWorldUiDriver(XrWorldUiDriverOptions options = {}) : options_(std::move(options)) {}

    // Once per frame after InputFlow::update(). `aims` are world aim poses (XrRigDriver::worldPose), `tips` world
    // index fingertip poses (invalid when the hand is not tracked). The driver may activate/deactivate the XR.UI
    // context on `input`; the select action is read from the state InputFlow produced this frame.
    std::vector<XrUiEvent> update(lib::gameplay::enhanced::InputFlow& input,
                                  const std::array<lib::gameplay::enhanced::XrPose, 2>& aims,
                                  const std::array<lib::gameplay::enhanced::XrPose, 2>& tips,
                                  std::span<const XrPanelFrame> panels) {
        std::vector<XrUiEvent> out;
        bool anyRay = false;
        for (int h = 0; h < 2; ++h) {
            Hand& hs = hands_[std::size_t(h)];
            hs.hoverEdge = hs.pressEdge = false;
            const auto* sel = input.state(options_.selectActions[std::size_t(h)]);
            const bool select = sel && sel->active && input.isContextActive(options_.context);
            // 1. Find this frame's target: a pressed pointer stays captured by its panel.
            XrUiMode mode = XrUiMode::None;
            std::optional<XrPanelHit> hit;
            const XrPanelFrame* captured = hs.pressed ? find(panels, hs.panel) : nullptr;
            if (hs.pressed && captured) {
                mode = hs.mode;
                if (mode == XrUiMode::Poke && tips[std::size_t(h)].valid) hit = pokePanel(*captured, tips[std::size_t(h)].position);
                else if (mode == XrUiMode::Ray && aims[std::size_t(h)].valid)
                    hit = rayPanel(*captured, aims[std::size_t(h)].position, forward(aims[std::size_t(h)]), 1e6f, true);
                if (!hit) mode = XrUiMode::None;
            } else {
                if (tips[std::size_t(h)].valid) hit = bestPoke(panels, tips[std::size_t(h)].position, h);
                if (hit) mode = XrUiMode::Poke;
                else if (aims[std::size_t(h)].valid) {
                    hit = bestRay(panels, aims[std::size_t(h)].position, forward(aims[std::size_t(h)]), h);
                    if (hit) mode = XrUiMode::Ray;
                }
            }
            // 2. Leaving a panel (or losing the target): release and clear hover there.
            const Entity target = mode == XrUiMode::None ? kNullEntity : hit->panel;
            if (hs.panel.valid() && hs.panel != target) leave(hs, out);
            if (mode == XrUiMode::None) { hs.mode = XrUiMode::None; continue; }
            if (!hs.panel.valid()) { hs.panel = target; hs.hoverEdge = true; }
            hs.mode = mode;
            hs.hit = *hit;
            anyRay |= mode == XrUiMode::Ray;
            push(out, target, platform::EventType::MouseMove, hit->x, hit->y);
            // 3. Press and release.
            bool down = hs.pressed;
            if (mode == XrUiMode::Ray) down = select;
            else if (!hs.pressed && hit->distance <= options_.pokePress && hit->inside) down = true;
            else if (hs.pressed && hit->distance >= options_.pokeRelease) down = false;
            if (down && !hs.pressed) { push(out, target, platform::EventType::MouseDown, hit->x, hit->y); hs.pressEdge = true; }
            if (!down && hs.pressed) push(out, target, platform::EventType::MouseUp, hit->x, hit->y);
            hs.pressed = down;
        }
        const bool active = input.isContextActive(options_.context);
        if (anyRay && !active) input.activateContext(options_.context, options_.contextPriority);
        else if (!anyRay && active && !hands_[0].pressed && !hands_[1].pressed) input.deactivateContext(options_.context);
        return out;
    }

    // Focus or tracking lost, or the UI closed: release everything and clear hover.
    std::vector<XrUiEvent> cancel(lib::gameplay::enhanced::InputFlow& input) {
        std::vector<XrUiEvent> out;
        for (auto& hs : hands_) if (hs.panel.valid()) leave(hs, out);
        input.deactivateContext(options_.context);
        return out;
    }

    bool pointing(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].mode != XrUiMode::None; }
    XrUiMode mode(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].mode; }
    bool pressed(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].pressed; }
    const XrPanelHit& hit(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].hit; }  // laser end, cursor
    bool hoverEntered(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].hoverEdge; }
    bool pressedThisFrame(lib::gameplay::enhanced::XrHand h) const { return hands_[std::size_t(h)].pressEdge; }

private:
    struct Hand {
        Entity panel = kNullEntity;
        XrUiMode mode = XrUiMode::None;
        bool pressed = false, hoverEdge = false, pressEdge = false;
        XrPanelHit hit{};
    };

    static XrVec3 forward(const lib::gameplay::enhanced::XrPose& p) { return lib::gameplay::enhanced::xrRotate(p.orientation, {0, 0, -1}); }
    static const XrPanelFrame* find(std::span<const XrPanelFrame> panels, Entity e) {
        for (const auto& f : panels) if (f.entity == e) return &f;
        return nullptr;
    }
    // A panel is owned by one hand at a time: the other hand skips it while the owner points at it.
    bool ownedByOther(Entity e, int h) const {
        const Hand& o = hands_[std::size_t(1 - h)];
        return o.mode != XrUiMode::None && o.panel == e;
    }
    std::optional<XrPanelHit> bestPoke(std::span<const XrPanelFrame> panels, XrVec3 tip, int h) const {
        std::optional<XrPanelHit> best;
        for (const auto& f : panels) {
            if (!f.poke || ownedByOther(f.entity, h)) continue;
            const auto p = pokePanel(f, tip);
            if (!p.inside || p.distance > options_.pokeHover || p.distance < -options_.pokeBehind) continue;
            if (!best || std::abs(p.distance) < std::abs(best->distance)) best = p;
        }
        return best;
    }
    std::optional<XrPanelHit> bestRay(std::span<const XrPanelFrame> panels, XrVec3 o, XrVec3 d, int h) const {
        std::optional<XrPanelHit> best;
        for (const auto& f : panels) {
            if (!f.ray || ownedByOther(f.entity, h)) continue;
            if (auto r = rayPanel(f, o, d, options_.maxRayDistance); r && (!best || r->distance < best->distance)) best = r;
        }
        return best;
    }
    static void push(std::vector<XrUiEvent>& out, Entity panel, platform::EventType type, float x, float y) {
        XrUiEvent e;
        e.panel = panel;
        e.event.type = type;
        e.event.x = x;
        e.event.y = y;
        out.push_back(std::move(e));
    }
    static void leave(Hand& hs, std::vector<XrUiEvent>& out) {
        if (hs.pressed) push(out, hs.panel, platform::EventType::MouseUp, hs.hit.x, hs.hit.y);
        push(out, hs.panel, platform::EventType::MouseMove, -1, -1);  // outside every element: hover clears
        hs = Hand{};
    }

    XrWorldUiDriverOptions options_;
    std::array<Hand, 2> hands_{};
};

} // namespace aiverse::xr
