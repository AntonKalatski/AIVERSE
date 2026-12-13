// AIVerse InputFlow · XR. Headset controllers and tracked hands become ordinary InputFlow controls.
//
// An XR runtime host (OpenXR, WebXR, the XrSimulator) samples devices once per frame and calls
// XrInput::submit(). Buttons and analog values land on Control{Device::XrButton|XrAxis, code, hand}
// (hand 0 = left, 1 = right), so actions, contexts, triggers, consumption and rebinding work exactly as for
// keys and gamepads. Poses (head, grip, aim, 26 hand joints) are tracking data, not actions: they stay
// readable through XrInput::tracking() for presentation (rig, hand meshes, pointers). Tracked hands without a
// controller are turned into the same controls by a gesture recogniser (pinch, grab, point), so one binding
// serves both. Presentation-only: authoritative ECS receives validated Commands built from Actions, never raw
// poses. Standard library only; all poses use AIVERSE's right-handed +Y-up, -Z-forward space in metres.
//
// GPU-TWIN: exempt — per-frame control code over 2 hands × 26 joints and ≤ 2 controllers; nothing to batch.
#pragma once

#include "EnhancedInputCore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace aiverse::lib::gameplay::enhanced {

enum class XrHand : std::uint8_t { Left = 0, Right = 1 };

// Canonical XR controls. Codes are stable and stored in input assets by name (see kXrButtonNames).
// Primary = A on the right / X on the left controller; Secondary = B / Y.
enum class XrButton : std::uint8_t {
    Trigger, Grip, Primary, Secondary, Menu, Thumbstick, Trackpad,
    TriggerTouch, ThumbstickTouch, PrimaryTouch, SecondaryTouch, ThumbrestTouch,
    Pinch, Grab, Point,  // from hand gestures (and from controllers: Trigger→Pinch, Grip→Grab)
    Count
};
enum class XrAxis : std::uint8_t {
    Trigger, Grip, ThumbstickX, ThumbstickY, TrackpadX, TrackpadY,
    PinchStrength, GrabStrength,
    Count
};

inline constexpr std::array<const char*, std::size_t(XrButton::Count)> kXrButtonNames{{
    "trigger", "grip", "primary", "secondary", "menu", "thumbstick", "trackpad",
    "triggerTouch", "thumbstickTouch", "primaryTouch", "secondaryTouch", "thumbrestTouch",
    "pinch", "grab", "point"}};
inline constexpr std::array<const char*, std::size_t(XrAxis::Count)> kXrAxisNames{{
    "trigger", "grip", "thumbstickX", "thumbstickY", "trackpadX", "trackpadY", "pinch", "grab"}};

inline Control xrButton(XrButton b, XrHand h) { return {Device::XrButton, int(b), int(h)}; }
inline Control xrAxis(XrAxis a, XrHand h) { return {Device::XrAxis, int(a), int(h)}; }

struct XrVec3 { float x = 0, y = 0, z = 0; };
struct XrQuat { float x = 0, y = 0, z = 0, w = 1; };
struct XrPose {
    XrVec3 position{};
    XrQuat orientation{};
    bool valid = false;
};

inline XrVec3 xrSub(XrVec3 a, XrVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float xrDistance(XrVec3 a, XrVec3 b) {
    const XrVec3 d = xrSub(a, b);
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}
// Rotates v by unit quaternion q.
inline XrVec3 xrRotate(XrQuat q, XrVec3 v) {
    const XrVec3 u{q.x, q.y, q.z};
    const XrVec3 t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y),
            v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
            v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}

// OpenXR XR_EXT_hand_tracking joint order (XrHandJointEXT), so hosts copy arrays without remapping.
enum class XrHandJoint : std::uint8_t {
    Palm, Wrist,
    ThumbMetacarpal, ThumbProximal, ThumbDistal, ThumbTip,
    IndexMetacarpal, IndexProximal, IndexIntermediate, IndexDistal, IndexTip,
    MiddleMetacarpal, MiddleProximal, MiddleIntermediate, MiddleDistal, MiddleTip,
    RingMetacarpal, RingProximal, RingIntermediate, RingDistal, RingTip,
    LittleMetacarpal, LittleProximal, LittleIntermediate, LittleDistal, LittleTip,
    Count
};
struct XrJoint { XrPose pose{}; float radius = 0; };
struct XrHandSkeleton {
    std::array<XrJoint, std::size_t(XrHandJoint::Count)> joints{};
    bool tracked = false;
    const XrJoint& operator[](XrHandJoint j) const { return joints[std::size_t(j)]; }
    XrJoint& operator[](XrHandJoint j) { return joints[std::size_t(j)]; }
};

// One controller as the runtime reports it this frame. Values are 0..1 (thumbstick/trackpad −1..1).
struct XrControllerSample {
    bool active = false;                 // connected and providing input this frame
    XrPose grip{}, aim{};                // grip = where the hand holds it; aim = pointing ray (−Z)
    std::array<float, std::size_t(XrButton::Count)> buttons{};
    std::array<float, std::size_t(XrAxis::Count)> axes{};
    std::string profile;                 // runtime interaction profile path, for display only
    float& button(XrButton b) { return buttons[std::size_t(b)]; }
    float& axis(XrAxis a) { return axes[std::size_t(a)]; }
};

struct XrFrame {
    double time = 0;                     // predicted display time, seconds
    XrPose head{};
    std::array<XrControllerSample, 2> controllers{};
    std::array<XrHandSkeleton, 2> hands{};
};

// ---- Hand gestures --------------------------------------------------------------------------------------
struct XrGestureConfig {
    float pinchClosed = 0.015f, pinchOpen = 0.045f;  // thumb tip ↔ index tip distance, metres
    float curlClosed = 0.8f, curlOpen = 1.5f;        // finger tip ↔ palm distance in units of palm size
    float onThreshold = 0.85f, offThreshold = 0.55f; // hysteresis for Pinch / Grab / Point booleans
};
struct XrGestureState {
    float pinchStrength = 0, grabStrength = 0;
    std::array<float, 5> curl{};  // thumb, index, middle, ring, little: 0 = straight, 1 = curled (thumb is approximate)
    bool pinch = false, grab = false, point = false;
};

namespace detail {
inline float xrClamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f; }
inline bool xrLatch(bool was, float strength, const XrGestureConfig& c) {
    return was ? strength >= c.offThreshold : strength >= c.onThreshold;
}
} // namespace detail

// Pure function of one skeleton and the previous state (hysteresis). Untracked hands return a released state.
inline XrGestureState evaluateHandGestures(const XrHandSkeleton& hand, const XrGestureConfig& c,
                                           const XrGestureState& previous = {}) {
    XrGestureState s;
    if (!hand.tracked) return s;
    using J = XrHandJoint;
    for (J j : {J::Palm, J::Wrist, J::ThumbTip, J::IndexTip, J::MiddleTip, J::RingTip, J::LittleTip,
                J::MiddleMetacarpal, J::IndexProximal})
        if (!hand[j].pose.valid) return s;
    const XrVec3 palm = hand[J::Palm].pose.position;
    // Palm size: wrist → middle metacarpal is stable across poses (does not bend with fingers).
    const float scale = std::max(0.02f, 2.0f * xrDistance(hand[J::Wrist].pose.position, palm));
    auto curl = [&](J tip) {
        const float d = xrDistance(hand[tip].pose.position, palm) / scale;
        return detail::xrClamp01((c.curlOpen - d) / std::max(1e-4f, c.curlOpen - c.curlClosed));
    };
    s.curl = {curl(J::ThumbTip), curl(J::IndexTip), curl(J::MiddleTip), curl(J::RingTip), curl(J::LittleTip)};
    const float pinchDistance = xrDistance(hand[J::ThumbTip].pose.position, hand[J::IndexTip].pose.position);
    s.pinchStrength = detail::xrClamp01((c.pinchOpen - pinchDistance) / std::max(1e-4f, c.pinchOpen - c.pinchClosed));
    s.grabStrength = (s.curl[2] + s.curl[3] + s.curl[4]) / 3.0f;
    const float pointStrength = std::min(1.0f - s.curl[1], s.grabStrength);
    // A closed fist brings the thumb onto the index too: grab wins over pinch.
    s.pinch = detail::xrLatch(previous.pinch, s.pinchStrength, c) && s.grabStrength < c.onThreshold;
    // An extended index with the other fingers curled is pointing, not grabbing.
    s.grab = detail::xrLatch(previous.grab, s.grabStrength, c) && s.curl[1] >= 0.5f;
    s.point = !s.pinch && detail::xrLatch(previous.point, pointStrength, c);
    return s;
}

// ---- Host bridge --------------------------------------------------------------------------------------
struct XrInputOptions {
    XrGestureConfig gestures{};
    // With no active controller, tracked-hand pinch also drives Trigger and grab drives Grip, so bindings
    // written for controllers work with bare hands (as OpenXR's hand_interaction profile does).
    bool handsDriveControllerControls = true;
};

class XrInput {
public:
    explicit XrInput(InputFlow& input, XrInputOptions options = {}) : input_(input), options_(options) {}

    // Call once per frame before InputFlow::update(). Writes every XR control of both hands, so a released
    // or disconnected device reads 0 and emits Completed through the normal trigger path.
    void submit(const XrFrame& frame) {
        frame_ = frame;
        for (int h = 0; h < 2; ++h) {
            auto& pad = frame_.controllers[std::size_t(h)];
            if (!pad.active) { pad.buttons.fill(0); pad.axes.fill(0); }
            gestures_[std::size_t(h)] = evaluateHandGestures(frame_.hands[std::size_t(h)], options_.gestures,
                                                             gestures_[std::size_t(h)]);
            std::array<float, std::size_t(XrButton::Count)> b = pad.buttons;
            std::array<float, std::size_t(XrAxis::Count)> a = pad.axes;
            const auto& g = gestures_[std::size_t(h)];
            if (pad.active) {
                // Controllers report Pinch/Grab as their trigger and grip, so hand bindings work with pads.
                b[std::size_t(XrButton::Pinch)] = std::max(b[std::size_t(XrButton::Pinch)], b[std::size_t(XrButton::Trigger)]);
                b[std::size_t(XrButton::Grab)] = std::max(b[std::size_t(XrButton::Grab)], b[std::size_t(XrButton::Grip)]);
                a[std::size_t(XrAxis::PinchStrength)] = std::max(a[std::size_t(XrAxis::PinchStrength)], a[std::size_t(XrAxis::Trigger)]);
                a[std::size_t(XrAxis::GrabStrength)] = std::max(a[std::size_t(XrAxis::GrabStrength)], a[std::size_t(XrAxis::Grip)]);
            } else if (frame_.hands[std::size_t(h)].tracked) {
                b[std::size_t(XrButton::Pinch)] = g.pinch ? 1.0f : 0.0f;
                b[std::size_t(XrButton::Grab)] = g.grab ? 1.0f : 0.0f;
                b[std::size_t(XrButton::Point)] = g.point ? 1.0f : 0.0f;
                a[std::size_t(XrAxis::PinchStrength)] = g.pinchStrength;
                a[std::size_t(XrAxis::GrabStrength)] = g.grabStrength;
                if (options_.handsDriveControllerControls) {
                    b[std::size_t(XrButton::Trigger)] = b[std::size_t(XrButton::Pinch)];
                    b[std::size_t(XrButton::Grip)] = b[std::size_t(XrButton::Grab)];
                    a[std::size_t(XrAxis::Trigger)] = g.pinchStrength;
                    a[std::size_t(XrAxis::Grip)] = g.grabStrength;
                }
            }
            for (std::size_t i = 0; i < b.size(); ++i)
                input_.setControl({Device::XrButton, int(i), h}, b[i] >= 0.5f ? 1.0f : 0.0f);
            for (std::size_t i = 0; i < a.size(); ++i)
                input_.setControl({Device::XrAxis, int(i), h}, a[i]);
        }
    }

    // Headset removed, app lost XR focus or session stopping: release every XR control (Canceled phases).
    void focusLost() {
        input_.cancelDevices({Device::XrButton, Device::XrAxis});
        gestures_ = {};
        for (auto& pad : frame_.controllers) { pad.active = false; pad.buttons.fill(0); pad.axes.fill(0); }
        for (auto& hand : frame_.hands) hand.tracked = false;
    }

    const XrFrame& tracking() const { return frame_; }
    const XrGestureState& gesture(XrHand h) const { return gestures_[std::size_t(h)]; }
    // Pointer pose for UI and teleport: controller aim if active, otherwise a hand ray from palm through index.
    XrPose pointer(XrHand h) const {
        const auto& pad = frame_.controllers[std::size_t(h)];
        if (pad.active && pad.aim.valid) return pad.aim;
        const auto& hand = frame_.hands[std::size_t(h)];
        if (hand.tracked && hand[XrHandJoint::IndexProximal].pose.valid)
            return {hand[XrHandJoint::IndexProximal].pose.position, hand[XrHandJoint::Palm].pose.orientation, true};
        return {};
    }
    const XrInputOptions& options() const { return options_; }

private:
    InputFlow& input_;
    XrInputOptions options_;
    XrFrame frame_{};
    std::array<XrGestureState, 2> gestures_{};
};

} // namespace aiverse::lib::gameplay::enhanced
