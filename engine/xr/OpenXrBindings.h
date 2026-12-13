// AIVERSE XR · OpenXR suggested bindings (roadmap xr-ar, stage X2).
//
// One table maps every supported OpenXR interaction profile onto the canonical InputFlow XR controls
// (engine/platform/input/XrInput.h). The OpenXR host creates one action per OpenXrAction with /user/hand/left
// and /user/hand/right subaction paths and suggests these bindings; profiles whose extension is not enabled,
// or that the runtime rejects, are skipped one by one. Data only: no OpenXR headers, testable anywhere.
// Paths follow the OpenXR 1.0 specification, section "Interaction Profile Paths".
//
// GPU-TWIN: exempt — static data table read once per session.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace aiverse::xr {

enum class OpenXrActionKind : std::uint8_t { Float, Boolean, Vector2, Pose, Haptic };

// One OpenXR action per canonical control family. Float actions also accept boolean inputs (0/1) per the spec.
enum class OpenXrAction : std::uint8_t {
    Trigger, Grip, Thumbstick, Trackpad,
    Primary, Secondary, Menu, ThumbstickClick, TrackpadClick,
    TriggerTouch, ThumbstickTouch, PrimaryTouch, SecondaryTouch, ThumbrestTouch, TrackpadTouch,
    Pinch, Grasp,  // XR_EXT_hand_interaction analog values
    GripPose, AimPose, Haptic,
    Count
};

struct OpenXrActionInfo { std::string_view name, localized; OpenXrActionKind kind; };
inline constexpr std::array<OpenXrActionInfo, std::size_t(OpenXrAction::Count)> kOpenXrActions{{
    {"trigger", "Trigger", OpenXrActionKind::Float},
    {"grip", "Grip", OpenXrActionKind::Float},
    {"thumbstick", "Thumbstick", OpenXrActionKind::Vector2},
    {"trackpad", "Trackpad", OpenXrActionKind::Vector2},
    {"primary", "Primary button", OpenXrActionKind::Boolean},
    {"secondary", "Secondary button", OpenXrActionKind::Boolean},
    {"menu", "Menu", OpenXrActionKind::Boolean},
    {"thumbstick_click", "Thumbstick click", OpenXrActionKind::Boolean},
    {"trackpad_click", "Trackpad click", OpenXrActionKind::Boolean},
    {"trigger_touch", "Trigger touch", OpenXrActionKind::Boolean},
    {"thumbstick_touch", "Thumbstick touch", OpenXrActionKind::Boolean},
    {"primary_touch", "Primary touch", OpenXrActionKind::Boolean},
    {"secondary_touch", "Secondary touch", OpenXrActionKind::Boolean},
    {"thumbrest_touch", "Thumbrest touch", OpenXrActionKind::Boolean},
    {"trackpad_touch", "Trackpad touch", OpenXrActionKind::Boolean},
    {"pinch", "Pinch", OpenXrActionKind::Float},
    {"grasp", "Grasp", OpenXrActionKind::Float},
    {"grip_pose", "Grip pose", OpenXrActionKind::Pose},
    {"aim_pose", "Aim pose", OpenXrActionKind::Pose},
    {"haptic", "Vibration", OpenXrActionKind::Haptic},
}};

enum OpenXrHandMask : std::uint8_t { kLeftHand = 1, kRightHand = 2, kBothHands = 3 };

struct OpenXrBinding {
    OpenXrAction action;
    std::uint8_t hands;          // OpenXrHandMask
    std::string_view component;  // appended to /user/hand/<left|right>
};

struct OpenXrProfile {
    std::string_view path;       // /interaction_profiles/...
    std::string_view extension;  // empty = core OpenXR 1.0
    std::span<const OpenXrBinding> bindings;
};

namespace detail {
using A = OpenXrAction;
inline constexpr OpenXrBinding kSimple[] = {
    {A::Trigger, kBothHands, "/input/select/click"}, {A::Menu, kBothHands, "/input/menu/click"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kTouch[] = {
    {A::Trigger, kBothHands, "/input/trigger/value"}, {A::TriggerTouch, kBothHands, "/input/trigger/touch"},
    {A::Grip, kBothHands, "/input/squeeze/value"},
    {A::Thumbstick, kBothHands, "/input/thumbstick"}, {A::ThumbstickClick, kBothHands, "/input/thumbstick/click"},
    {A::ThumbstickTouch, kBothHands, "/input/thumbstick/touch"}, {A::ThumbrestTouch, kBothHands, "/input/thumbrest/touch"},
    {A::Primary, kLeftHand, "/input/x/click"}, {A::PrimaryTouch, kLeftHand, "/input/x/touch"},
    {A::Secondary, kLeftHand, "/input/y/click"}, {A::SecondaryTouch, kLeftHand, "/input/y/touch"},
    {A::Primary, kRightHand, "/input/a/click"}, {A::PrimaryTouch, kRightHand, "/input/a/touch"},
    {A::Secondary, kRightHand, "/input/b/click"}, {A::SecondaryTouch, kRightHand, "/input/b/touch"},
    {A::Menu, kLeftHand, "/input/menu/click"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kIndex[] = {
    {A::Trigger, kBothHands, "/input/trigger/value"}, {A::TriggerTouch, kBothHands, "/input/trigger/touch"},
    {A::Grip, kBothHands, "/input/squeeze/value"},
    {A::Thumbstick, kBothHands, "/input/thumbstick"}, {A::ThumbstickClick, kBothHands, "/input/thumbstick/click"},
    {A::ThumbstickTouch, kBothHands, "/input/thumbstick/touch"},
    {A::Trackpad, kBothHands, "/input/trackpad"}, {A::TrackpadTouch, kBothHands, "/input/trackpad/touch"},
    {A::Primary, kBothHands, "/input/a/click"}, {A::PrimaryTouch, kBothHands, "/input/a/touch"},
    {A::Secondary, kBothHands, "/input/b/click"}, {A::SecondaryTouch, kBothHands, "/input/b/touch"},
    {A::Menu, kBothHands, "/input/system/click"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kVive[] = {
    {A::Trigger, kBothHands, "/input/trigger/value"}, {A::Grip, kBothHands, "/input/squeeze/click"},
    {A::Menu, kBothHands, "/input/menu/click"},
    {A::Trackpad, kBothHands, "/input/trackpad"}, {A::TrackpadClick, kBothHands, "/input/trackpad/click"},
    {A::TrackpadTouch, kBothHands, "/input/trackpad/touch"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kMicrosoft[] = {
    {A::Trigger, kBothHands, "/input/trigger/value"}, {A::Grip, kBothHands, "/input/squeeze/click"},
    {A::Menu, kBothHands, "/input/menu/click"},
    {A::Thumbstick, kBothHands, "/input/thumbstick"}, {A::ThumbstickClick, kBothHands, "/input/thumbstick/click"},
    {A::Trackpad, kBothHands, "/input/trackpad"}, {A::TrackpadClick, kBothHands, "/input/trackpad/click"},
    {A::TrackpadTouch, kBothHands, "/input/trackpad/touch"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kPico4[] = {
    {A::Trigger, kBothHands, "/input/trigger/value"}, {A::TriggerTouch, kBothHands, "/input/trigger/touch"},
    {A::Grip, kBothHands, "/input/squeeze/value"},
    {A::Thumbstick, kBothHands, "/input/thumbstick"}, {A::ThumbstickClick, kBothHands, "/input/thumbstick/click"},
    {A::ThumbstickTouch, kBothHands, "/input/thumbstick/touch"},
    {A::Primary, kLeftHand, "/input/x/click"}, {A::PrimaryTouch, kLeftHand, "/input/x/touch"},
    {A::Secondary, kLeftHand, "/input/y/click"}, {A::SecondaryTouch, kLeftHand, "/input/y/touch"},
    {A::Primary, kRightHand, "/input/a/click"}, {A::PrimaryTouch, kRightHand, "/input/a/touch"},
    {A::Secondary, kRightHand, "/input/b/click"}, {A::SecondaryTouch, kRightHand, "/input/b/touch"},
    {A::Menu, kLeftHand, "/input/menu/click"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"},
    {A::Haptic, kBothHands, "/output/haptic"}};
inline constexpr OpenXrBinding kHandInteraction[] = {
    {A::Pinch, kBothHands, "/input/pinch_ext/value"}, {A::Grasp, kBothHands, "/input/grasp_ext/value"},
    {A::Trigger, kBothHands, "/input/aim_activate_ext/value"},
    {A::GripPose, kBothHands, "/input/grip/pose"}, {A::AimPose, kBothHands, "/input/aim/pose"}};
} // namespace detail

// Order matters only for readability; the runtime picks the profile that matches the connected device.
inline constexpr std::array<OpenXrProfile, 7> kOpenXrProfiles{{
    {"/interaction_profiles/khr/simple_controller", "", detail::kSimple},
    {"/interaction_profiles/oculus/touch_controller", "", detail::kTouch},
    {"/interaction_profiles/valve/index_controller", "", detail::kIndex},
    {"/interaction_profiles/htc/vive_controller", "", detail::kVive},
    {"/interaction_profiles/microsoft/motion_controller", "", detail::kMicrosoft},
    {"/interaction_profiles/bytedance/pico4_controller", "XR_BD_controller_interaction", detail::kPico4},
    {"/interaction_profiles/ext/hand_interaction_ext", "XR_EXT_hand_interaction", detail::kHandInteraction},
}};

// Extensions the host enables when the runtime offers them (all optional).
inline constexpr std::array<std::string_view, 3> kOpenXrInputExtensions{{
    "XR_EXT_hand_tracking", "XR_EXT_hand_interaction", "XR_BD_controller_interaction"}};

} // namespace aiverse::xr
