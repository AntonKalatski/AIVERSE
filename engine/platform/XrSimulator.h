// AIVerse InputFlow · XR simulator. Keyboard and mouse drive a virtual headset, two controllers or two tracked
// hands, so XR games, Studio and agents run and test without a headset (InputFlow Stage 68).
//
// The simulator owns its own InputFlow and "XR.Simulator" context (rebindable like any asset); the host forwards
// raw keyboard/mouse into simulator.input() through the usual InputFlowAdapter. step() reads the simulator's
// actions and returns an XrFrame that the host submits to the game's XrInput exactly as an OpenXR or WebXR host
// would. Hand mode builds full 26-joint skeletons, so the gesture recogniser is exercised end to end.
// Presentation-only; nothing here touches ECS.
//
// GPU-TWIN: exempt — builds at most 2 × 26 joint poses per frame for testing; control code.
#pragma once

#include "Platform.h"
#include "input/InputFlowCore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>

namespace aiverse::platform {

struct XrSimulatorOptions {
    float eyeHeight = 1.6f;          // metres above the tracking origin
    float moveSpeed = 1.5f;          // head translation, m/s
    float handSpeed = 0.6f;          // hand translation relative to the head, m/s
    float lookRadiansPerPixel = 0.003f;
};

class XrSimulator {
public:
    enum class ActiveHand : std::uint8_t { Left, Right, Both };

    explicit XrSimulator(XrSimulatorOptions options = {}) : options_(options) {
        namespace fl = lib::gameplay::inputflow;
        using fl::ValueType;
        for (const auto& [name, type] : std::initializer_list<std::pair<const char*, ValueType>>{
                 {"SimMove", ValueType::Axis3D}, {"SimLook", ValueType::Axis2D}, {"SimLookHold", ValueType::Boolean},
                 {"SimHandMove", ValueType::Axis3D}, {"SimNextHand", ValueType::Boolean},
                 {"SimToggleHands", ValueType::Boolean}, {"SimTrigger", ValueType::Boolean},
                 {"SimGrip", ValueType::Boolean}, {"SimPrimary", ValueType::Boolean},
                 {"SimSecondary", ValueType::Boolean}, {"SimMenu", ValueType::Boolean},
                 {"SimPoint", ValueType::Boolean}, {"SimStick", ValueType::Axis2D}})
            flow_.defineAction({name, type});
        flow_.registerContext(defaultContext());
        flow_.activateContext("XR.Simulator", 0);
    }

    // The default, rebindable layout. WASD/QE move the head, right mouse + drag looks, IJKL/UO move the active
    // hand, Tab switches left → right → both, H toggles controllers ↔ tracked hands, left mouse = trigger /
    // pinch, middle mouse or G = grip / grab, P = point, Z/X = primary/secondary, M = menu, arrows = thumbstick.
    static lib::gameplay::inputflow::MappingContext defaultContext() {
        namespace fl = lib::gameplay::inputflow;
        using fl::Control; using fl::Device; using fl::Modifier; using fl::Trigger;
        auto key = [](Key k) { return Control{Device::Keyboard, int(k), 0}; };
        fl::MappingContext c{"XR.Simulator"};
        const auto swapYX = Modifier::swapXY();
        Modifier toZ; toZ.kind = fl::ModifierKind::Swizzle; toZ.swizzle = {1, 2, 0};  // x → z
        // SimMove / SimHandMove: x = right, y = up, z = back (AIVERSE −Z forward).
        c.bind("SimMove", key(Key::D)); c.bind("SimMove", key(Key::A), {Modifier::negate()});
        c.bind("SimMove", key(Key::E), {swapYX}); c.bind("SimMove", key(Key::Q), {swapYX, Modifier::negate()});
        c.bind("SimMove", key(Key::S), {toZ}); c.bind("SimMove", key(Key::W), {toZ, Modifier::negate()});
        c.bind("SimHandMove", key(Key::L)); c.bind("SimHandMove", key(Key::J), {Modifier::negate()});
        c.bind("SimHandMove", key(Key::O), {swapYX}); c.bind("SimHandMove", key(Key::U), {swapYX, Modifier::negate()});
        c.bind("SimHandMove", key(Key::K), {toZ}); c.bind("SimHandMove", key(Key::I), {toZ, Modifier::negate()});
        c.bind("SimLook", {Device::MouseAxis, 0, 0}, {}, {}, false);
        c.bind("SimLook", {Device::MouseAxis, 1, 0}, {swapYX}, {}, false);
        c.bind("SimLookHold", {Device::MouseButton, 1, 0});
        c.bind("SimNextHand", key(Key::Tab), {}, {Trigger::pressed()});
        c.bind("SimToggleHands", key(Key::H), {}, {Trigger::pressed()});
        c.bind("SimTrigger", {Device::MouseButton, 0, 0});
        c.bind("SimGrip", {Device::MouseButton, 2, 0}); c.bind("SimGrip", key(Key::G));
        c.bind("SimPoint", key(Key::P));
        c.bind("SimPrimary", key(Key::Z)); c.bind("SimSecondary", key(Key::X)); c.bind("SimMenu", key(Key::M));
        c.bind("SimStick", key(Key::Right)); c.bind("SimStick", key(Key::Left), {Modifier::negate()});
        c.bind("SimStick", key(Key::Up), {swapYX}); c.bind("SimStick", key(Key::Down), {swapYX, Modifier::negate()});
        std::uint64_t id = 1;
        for (auto& m : c.mappings) m.id = id++;
        return c;
    }

    lib::gameplay::inputflow::InputFlow& input() { return flow_; }
    void setHandMode(bool trackedHands) { handMode_ = trackedHands; }
    bool handMode() const { return handMode_; }
    void setActiveHand(ActiveHand h) { active_ = h; }
    ActiveHand activeHand() const { return active_; }
    void setHead(lib::gameplay::inputflow::XrVec3 position, float yaw, float pitch) { head_ = position; yaw_ = yaw; pitch_ = pitch; }
    // Focus loss on the simulator's window: release everything it holds.
    void focusLost() { flow_.cancelAll(); }

    lib::gameplay::inputflow::XrFrame step(float dt) {
        namespace fl = lib::gameplay::inputflow;
        if (!(dt >= 0) || !std::isfinite(dt)) dt = 0;
        for (const auto& e : flow_.update(dt)) {
            if (e.phase != fl::Phase::Triggered) continue;
            if (e.action == "SimNextHand") active_ = ActiveHand((int(active_) + 1) % 3);
            if (e.action == "SimToggleHands") handMode_ = !handMode_;
        }
        const auto value = [&](const char* name) { const auto* s = flow_.state(name); return s ? s->value : fl::Value{}; };
        const auto down = [&](const char* name) { const auto* s = flow_.state(name); return s && s->active; };
        time_ += dt;
        if (down("SimLookHold")) {
            const auto look = value("SimLook");
            yaw_ -= look.x * options_.lookRadiansPerPixel;
            pitch_ = std::clamp(pitch_ - look.y * options_.lookRadiansPerPixel, -1.5f, 1.5f);
        }
        const fl::XrQuat yawOnly = axisAngle(0, 1, 0, yaw_);
        const auto mv = value("SimMove");
        const fl::XrVec3 step = fl::xrRotate(yawOnly, {mv.x, mv.y, mv.z});
        head_ = {head_.x + step.x * options_.moveSpeed * dt, head_.y + step.y * options_.moveSpeed * dt,
                 head_.z + step.z * options_.moveSpeed * dt};
        const auto hm = value("SimHandMove");
        for (int h = 0; h < 2; ++h)
            if (active_ == ActiveHand::Both || int(active_) == h) {
                auto& o = handOffset_[std::size_t(h)];
                o = {o.x + hm.x * options_.handSpeed * dt, o.y + hm.y * options_.handSpeed * dt,
                     o.z + hm.z * options_.handSpeed * dt};
            }

        fl::XrFrame frame;
        frame.time = time_;
        const fl::XrQuat look = mul(yawOnly, axisAngle(1, 0, 0, pitch_));
        frame.head = {{head_.x, head_.y + options_.eyeHeight, head_.z}, look, true};
        for (int h = 0; h < 2; ++h) {
            const bool driven = active_ == ActiveHand::Both || int(active_) == h;
            const auto& o = handOffset_[std::size_t(h)];
            const fl::XrVec3 local{(h ? 0.2f : -0.2f) + o.x, -0.3f + o.y, -0.35f + o.z};
            const fl::XrVec3 r = fl::xrRotate(yawOnly, local);
            const fl::XrPose grip{{frame.head.position.x + r.x, frame.head.position.y + r.y, frame.head.position.z + r.z},
                                  yawOnly, true};
            const float trigger = driven && down("SimTrigger") ? 1.0f : 0.0f;
            const float gripValue = driven && down("SimGrip") ? 1.0f : 0.0f;
            if (!handMode_) {
                auto& pad = frame.controllers[std::size_t(h)];
                pad.active = true;
                pad.profile = "/interaction_profiles/aiverse/simulator";
                pad.grip = grip;
                pad.aim = {grip.position, look, true};
                pad.button(fl::XrButton::Trigger) = trigger;
                pad.axis(fl::XrAxis::Trigger) = trigger;
                pad.button(fl::XrButton::Grip) = gripValue;
                pad.axis(fl::XrAxis::Grip) = gripValue;
                if (driven) {
                    pad.button(fl::XrButton::Primary) = down("SimPrimary") ? 1.0f : 0.0f;
                    pad.button(fl::XrButton::Secondary) = down("SimSecondary") ? 1.0f : 0.0f;
                    pad.button(fl::XrButton::Menu) = down("SimMenu") ? 1.0f : 0.0f;
                    const auto stick = value("SimStick");
                    pad.axis(fl::XrAxis::ThumbstickX) = stick.x;
                    pad.axis(fl::XrAxis::ThumbstickY) = stick.y;
                }
            } else {
                const float point = driven && down("SimPoint") ? 1.0f : 0.0f;
                frame.hands[std::size_t(h)] = syntheticHand(grip, h == 1, trigger, gripValue, point);
            }
        }
        return frame;
    }

    // A plausible 26-joint hand at `grip` (palm), for tests and the simulator. pinch/grab/point in 0..1.
    static lib::gameplay::inputflow::XrHandSkeleton syntheticHand(const lib::gameplay::inputflow::XrPose& palm,
                                                                  bool right, float pinch, float grab, float point) {
        namespace fl = lib::gameplay::inputflow;
        using J = fl::XrHandJoint;
        fl::XrHandSkeleton s;
        s.tracked = palm.valid;
        const float side = right ? 1.0f : -1.0f;
        std::array<fl::XrVec3, std::size_t(J::Count)> local{};
        local[std::size_t(J::Palm)] = {0, 0, 0};
        local[std::size_t(J::Wrist)] = {0, 0, 0.05f};
        // Fingers: metacarpal base, then proximal, intermediate, distal, tip along −Z, curling down (−Y) and back.
        const float baseX[4] = {-0.025f, -0.008f, 0.009f, 0.025f};  // index, middle, ring, little (right hand)
        const float lengths[4] = {0.05f, 0.03f, 0.022f, 0.018f};
        for (int f = 0; f < 4; ++f) {
            float curl = grab;
            if (f == 0) curl = point > 0 ? 0.0f : std::max(grab, 0.45f * pinch);
            else if (point > 0) curl = std::max(curl, point);
            const std::size_t first = std::size_t(J::IndexMetacarpal) + std::size_t(f) * 5;
            fl::XrVec3 p{side * baseX[f], 0, 0.02f};
            local[first] = p;
            p.z -= 0.065f;  // metacarpal → proximal knuckle
            float angle = 0;
            for (int seg = 0; seg < 4; ++seg) {
                local[first + 1 + std::size_t(seg)] = p;
                if (seg == 3) break;
                angle += curl * 1.4f;
                p = {p.x, p.y - lengths[seg] * std::sin(angle), p.z - lengths[seg] * std::cos(angle)};
            }
            // Tip after the last segment.
            angle += curl * 1.4f;
            const fl::XrVec3 distal = local[first + 3];
            local[first + 4] = {distal.x, distal.y - lengths[3] * std::sin(angle), distal.z - lengths[3] * std::cos(angle)};
        }
        // Thumb: off the palm's inner side, pointing forward-inwards; pinch brings the tip onto the index tip.
        const fl::XrVec3 thumbBase{side * -0.035f, -0.01f, 0.03f};
        const float thumbCurl = std::max(grab, point);
        local[std::size_t(J::ThumbMetacarpal)] = thumbBase;
        local[std::size_t(J::ThumbProximal)] = {thumbBase.x - side * 0.02f, thumbBase.y - 0.005f, thumbBase.z - 0.03f};
        local[std::size_t(J::ThumbDistal)] = {thumbBase.x - side * 0.03f + side * 0.02f * thumbCurl, thumbBase.y - 0.01f - 0.02f * thumbCurl, thumbBase.z - 0.06f + 0.02f * thumbCurl};
        fl::XrVec3 tipOpen{thumbBase.x - side * 0.035f + side * 0.035f * thumbCurl, thumbBase.y - 0.012f - 0.03f * thumbCurl, thumbBase.z - 0.09f + 0.04f * thumbCurl};
        const fl::XrVec3 indexTip = local[std::size_t(J::IndexTip)];
        const float p = std::clamp(pinch, 0.0f, 1.0f);
        local[std::size_t(J::ThumbTip)] = {tipOpen.x + (indexTip.x - tipOpen.x) * p, tipOpen.y + (indexTip.y - tipOpen.y) * p,
                                           tipOpen.z + (indexTip.z - tipOpen.z) * p};
        for (std::size_t j = 0; j < local.size(); ++j) {
            const fl::XrVec3 w = fl::xrRotate(palm.orientation, local[j]);
            s.joints[j].pose = {{palm.position.x + w.x, palm.position.y + w.y, palm.position.z + w.z}, palm.orientation, palm.valid};
            s.joints[j].radius = j == std::size_t(J::Palm) || j == std::size_t(J::Wrist) ? 0.02f : 0.008f;
        }
        return s;
    }

private:
    static lib::gameplay::inputflow::XrQuat axisAngle(float x, float y, float z, float radians) {
        const float s = std::sin(radians * 0.5f);
        return {x * s, y * s, z * s, std::cos(radians * 0.5f)};
    }
    static lib::gameplay::inputflow::XrQuat mul(lib::gameplay::inputflow::XrQuat a, lib::gameplay::inputflow::XrQuat b) {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }

    XrSimulatorOptions options_;
    lib::gameplay::inputflow::InputFlow flow_;
    lib::gameplay::inputflow::XrVec3 head_{};
    std::array<lib::gameplay::inputflow::XrVec3, 2> handOffset_{};
    float yaw_ = 0, pitch_ = 0;
    double time_ = 0;
    bool handMode_ = false;
    ActiveHand active_ = ActiveHand::Right;
};

} // namespace aiverse::platform
