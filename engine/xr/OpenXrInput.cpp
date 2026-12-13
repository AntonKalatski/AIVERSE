#include "OpenXrInput.h"

#if defined(__GNUC__)
// OpenXR structs are initialised with their type tag only ({XR_TYPE_...}); the rest is zero by the language.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace aiverse::xr {
namespace ei = lib::gameplay::enhanced;
namespace {
void require(XrResult result, const char* what) {
    if (XR_FAILED(result))
        throw std::runtime_error(std::string("OpenXR input: ") + what + " failed (" + std::to_string(result) + ")");
}
XrPath path(XrInstance instance, std::string_view text) {
    XrPath out = XR_NULL_PATH;
    const std::string s(text);
    require(xrStringToPath(instance, s.c_str(), &out), "string to path");
    return out;
}
bool has(const std::vector<std::string>& list, std::string_view name) {
    return std::find(list.begin(), list.end(), name) != list.end();
}
template <std::size_t N> void copyName(char (&dst)[N], std::string_view src) {
    const std::size_t n = std::min(N - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = 0;
}
} // namespace

std::vector<std::string> OpenXrInput::availableExtensions() {
    uint32_t count = 0;
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) return {};
    std::vector<XrExtensionProperties> props(count, {XR_TYPE_EXTENSION_PROPERTIES});
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, props.data()))) return {};
    std::vector<std::string> out;
    for (const auto wanted : kOpenXrInputExtensions)
        for (const auto& p : props)
            if (wanted == p.extensionName) { out.emplace_back(wanted); break; }
    return out;
}

OpenXrInput::OpenXrInput(XrInstance instance, XrSystemId system, XrSession session,
                         const std::vector<std::string>& enabled)
    : instance_(instance), session_(session) {
    try {
        hands_ = {path(instance, "/user/hand/left"), path(instance, "/user/hand/right")};
        XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
        copyName(setInfo.actionSetName, "aiverse_inputflow");
        copyName(setInfo.localizedActionSetName, "AIVERSE InputFlow");
        require(xrCreateActionSet(instance, &setInfo, &set_), "create action set");
        for (std::size_t i = 0; i < kOpenXrActions.size(); ++i) {
            const auto& info = kOpenXrActions[i];
            XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO};
            copyName(a.actionName, info.name);
            copyName(a.localizedActionName, info.localized);
            switch (info.kind) {
            case OpenXrActionKind::Float: a.actionType = XR_ACTION_TYPE_FLOAT_INPUT; break;
            case OpenXrActionKind::Boolean: a.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT; break;
            case OpenXrActionKind::Vector2: a.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT; break;
            case OpenXrActionKind::Pose: a.actionType = XR_ACTION_TYPE_POSE_INPUT; break;
            case OpenXrActionKind::Haptic: a.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT; break;
            }
            a.countSubactionPaths = 2;
            a.subactionPaths = hands_.data();
            require(xrCreateAction(set_, &a, &actions_[i]), "create action");
        }
        // Suggest per profile: one rejected profile (unknown to an older runtime) must not drop the others.
        for (const auto& profile : kOpenXrProfiles) {
            if (!profile.extension.empty() && !has(enabled, profile.extension)) continue;
            std::vector<XrActionSuggestedBinding> suggested;
            for (const auto& b : profile.bindings)
                for (int h = 0; h < 2; ++h)
                    if (b.hands & (1u << h)) {
                        const std::string full = std::string(h ? "/user/hand/right" : "/user/hand/left") + std::string(b.component);
                        suggested.push_back({actions_[std::size_t(b.action)], path(instance, full)});
                    }
            XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            s.interactionProfile = path(instance, profile.path);
            s.countSuggestedBindings = uint32_t(suggested.size());
            s.suggestedBindings = suggested.data();
            if (XR_SUCCEEDED(xrSuggestInteractionProfileBindings(instance, &s))) accepted_.emplace_back(profile.path);
        }
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets = 1;
        attach.actionSets = &set_;
        require(xrAttachSessionActionSets(session, &attach), "attach action set");
        for (int h = 0; h < 2; ++h) {
            XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            space.subactionPath = hands_[std::size_t(h)];
            space.poseInActionSpace.orientation.w = 1;
            space.action = actions_[std::size_t(OpenXrAction::GripPose)];
            require(xrCreateActionSpace(session, &space, &gripSpaces_[std::size_t(h)]), "grip space");
            space.action = actions_[std::size_t(OpenXrAction::AimPose)];
            require(xrCreateActionSpace(session, &space, &aimSpaces_[std::size_t(h)]), "aim space");
        }
        if (has(enabled, "XR_EXT_hand_tracking")) {
            XrSystemHandTrackingPropertiesEXT handProps{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
            XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
            props.next = &handProps;
            PFN_xrCreateHandTrackerEXT create = nullptr;
            if (XR_SUCCEEDED(xrGetSystemProperties(instance, system, &props)) && handProps.supportsHandTracking &&
                XR_SUCCEEDED(xrGetInstanceProcAddr(instance, "xrCreateHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&create))) &&
                XR_SUCCEEDED(xrGetInstanceProcAddr(instance, "xrLocateHandJointsEXT", reinterpret_cast<PFN_xrVoidFunction*>(&locateJoints_))) &&
                XR_SUCCEEDED(xrGetInstanceProcAddr(instance, "xrDestroyHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&destroyTracker_))) &&
                create && locateJoints_ && destroyTracker_) {
                for (int h = 0; h < 2; ++h) {
                    XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
                    info.hand = h ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
                    info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
                    if (XR_FAILED(create(session, &info, &handTrackers_[std::size_t(h)]))) {
                        handTrackers_[std::size_t(h)] = XR_NULL_HANDLE;
                    }
                }
                if (!handTrackers_[0] || !handTrackers_[1]) {
                    for (auto& t : handTrackers_) if (t) { destroyTracker_(t); t = XR_NULL_HANDLE; }
                }
            }
        }
    } catch (...) {
        release();
        throw;
    }
}

OpenXrInput::~OpenXrInput() { release(); }

void OpenXrInput::release() {
    for (auto& t : handTrackers_) if (t && destroyTracker_) { destroyTracker_(t); t = XR_NULL_HANDLE; }
    for (auto* spaces : {&gripSpaces_, &aimSpaces_})
        for (auto& s : *spaces) if (s) { xrDestroySpace(s); s = XR_NULL_HANDLE; }
    if (set_) { xrDestroyActionSet(set_); set_ = XR_NULL_HANDLE; }  // destroys its actions too
}

void OpenXrInput::sessionStateChanged(XrSessionState state) {
    focused_ = state == XR_SESSION_STATE_FOCUSED;
    if (focused_) profilesDirty_ = true;
}
void OpenXrInput::interactionProfileChanged() { profilesDirty_ = true; }

void OpenXrInput::refreshProfiles() {
    profilesDirty_ = false;
    for (int h = 0; h < 2; ++h) {
        XrInteractionProfileState state{XR_TYPE_INTERACTION_PROFILE_STATE};
        current_[std::size_t(h)].clear();
        if (XR_FAILED(xrGetCurrentInteractionProfile(session_, hands_[std::size_t(h)], &state)) ||
            state.interactionProfile == XR_NULL_PATH)
            continue;
        char buffer[XR_MAX_PATH_LENGTH];
        uint32_t n = 0;
        if (XR_SUCCEEDED(xrPathToString(instance_, state.interactionProfile, sizeof buffer, &n, buffer)))
            current_[std::size_t(h)] = buffer;
    }
}

void OpenXrInput::locatePose(XrSpace space, XrSpace base, XrTime time, ei::XrPose& out) const {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    out = {};
    if (XR_FAILED(xrLocateSpace(space, base, time, &loc))) return;
    constexpr XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((loc.locationFlags & need) != need) return;
    out.position = {loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
    out.orientation = {loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z, loc.pose.orientation.w};
    out.valid = true;
}

bool OpenXrInput::sync(XrSpace base, XrTime time, ei::XrFrame& out) {
    out.controllers = {};
    out.hands = {};
    out.time = double(time) * 1e-9;
    if (!focused_) return false;
    XrActiveActionSet active{set_, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    const XrResult synced = xrSyncActions(session_, &sync);
    if (XR_FAILED(synced) || synced == XR_SESSION_NOT_FOCUSED) return false;
    if (profilesDirty_) refreshProfiles();
    using B = ei::XrButton;
    using X = ei::XrAxis;
    for (int h = 0; h < 2; ++h) {
        auto& pad = out.controllers[std::size_t(h)];
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
        get.subactionPath = hands_[std::size_t(h)];
        bool anyActive = false;
        auto floatOf = [&](OpenXrAction a) {
            get.action = actions_[std::size_t(a)];
            XrActionStateFloat s{XR_TYPE_ACTION_STATE_FLOAT};
            if (XR_FAILED(xrGetActionStateFloat(session_, &get, &s)) || !s.isActive) return 0.0f;
            anyActive = true;
            return s.currentState;
        };
        auto boolOf = [&](OpenXrAction a) {
            get.action = actions_[std::size_t(a)];
            XrActionStateBoolean s{XR_TYPE_ACTION_STATE_BOOLEAN};
            if (XR_FAILED(xrGetActionStateBoolean(session_, &get, &s)) || !s.isActive) return 0.0f;
            anyActive = true;
            return s.currentState ? 1.0f : 0.0f;
        };
        auto vecOf = [&](OpenXrAction a, float& x, float& y) {
            get.action = actions_[std::size_t(a)];
            XrActionStateVector2f s{XR_TYPE_ACTION_STATE_VECTOR2F};
            if (XR_FAILED(xrGetActionStateVector2f(session_, &get, &s)) || !s.isActive) return;
            anyActive = true;
            x = s.currentState.x; y = s.currentState.y;
        };
        const float trigger = floatOf(OpenXrAction::Trigger), grip = floatOf(OpenXrAction::Grip);
        pad.axis(X::Trigger) = trigger; pad.button(B::Trigger) = trigger;
        pad.axis(X::Grip) = grip; pad.button(B::Grip) = grip;
        vecOf(OpenXrAction::Thumbstick, pad.axis(X::ThumbstickX), pad.axis(X::ThumbstickY));
        vecOf(OpenXrAction::Trackpad, pad.axis(X::TrackpadX), pad.axis(X::TrackpadY));
        pad.button(B::Primary) = boolOf(OpenXrAction::Primary);
        pad.button(B::Secondary) = boolOf(OpenXrAction::Secondary);
        pad.button(B::Menu) = boolOf(OpenXrAction::Menu);
        pad.button(B::Thumbstick) = boolOf(OpenXrAction::ThumbstickClick);
        pad.button(B::Trackpad) = boolOf(OpenXrAction::TrackpadClick);
        pad.button(B::TriggerTouch) = boolOf(OpenXrAction::TriggerTouch);
        pad.button(B::ThumbstickTouch) = std::max(boolOf(OpenXrAction::ThumbstickTouch), boolOf(OpenXrAction::TrackpadTouch));
        pad.button(B::PrimaryTouch) = boolOf(OpenXrAction::PrimaryTouch);
        pad.button(B::SecondaryTouch) = boolOf(OpenXrAction::SecondaryTouch);
        pad.button(B::ThumbrestTouch) = boolOf(OpenXrAction::ThumbrestTouch);
        const float pinch = floatOf(OpenXrAction::Pinch), grasp = floatOf(OpenXrAction::Grasp);
        pad.axis(X::PinchStrength) = pinch; pad.button(B::Pinch) = pinch;
        pad.axis(X::GrabStrength) = grasp; pad.button(B::Grab) = grasp;
        locatePose(gripSpaces_[std::size_t(h)], base, time, pad.grip);
        locatePose(aimSpaces_[std::size_t(h)], base, time, pad.aim);
        // A hand_interaction profile is a tracked hand, not a controller: let the gesture path own it.
        const bool handProfile = current_[std::size_t(h)].find("hand_interaction") != std::string::npos;
        pad.active = anyActive && !handProfile && !current_[std::size_t(h)].empty();
        pad.profile = current_[std::size_t(h)];
        if (handTrackers_[std::size_t(h)] && locateJoints_) {
            std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> joints{};
            XrHandJointLocationsEXT locations{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
            locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
            locations.jointLocations = joints.data();
            XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
            info.baseSpace = base;
            info.time = time;
            auto& hand = out.hands[std::size_t(h)];
            if (XR_SUCCEEDED(locateJoints_(handTrackers_[std::size_t(h)], &info, &locations)) && locations.isActive) {
                static_assert(XR_HAND_JOINT_COUNT_EXT == std::size_t(ei::XrHandJoint::Count));
                constexpr XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
                for (std::size_t j = 0; j < joints.size(); ++j) {
                    const auto& src = joints[j];
                    auto& dst = hand.joints[j];
                    dst.pose.position = {src.pose.position.x, src.pose.position.y, src.pose.position.z};
                    dst.pose.orientation = {src.pose.orientation.x, src.pose.orientation.y, src.pose.orientation.z, src.pose.orientation.w};
                    dst.pose.valid = (src.locationFlags & need) == need;
                    dst.radius = src.radius;
                }
                hand.tracked = true;
            }
        }
    }
    return true;
}

bool OpenXrInput::vibrate(ei::XrHand hand, float amplitude, float seconds, float frequencyHz) {
    if (!focused_) return false;
    XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = actions_[std::size_t(OpenXrAction::Haptic)];
    info.subactionPath = hands_[std::size_t(hand)];
    XrHapticVibration v{XR_TYPE_HAPTIC_VIBRATION};
    v.amplitude = std::clamp(std::isfinite(amplitude) ? amplitude : 0.0f, 0.0f, 1.0f);
    v.duration = seconds > 0 && std::isfinite(seconds) ? XrDuration(double(seconds) * 1e9) : XR_MIN_HAPTIC_DURATION;
    v.frequency = frequencyHz > 0 && std::isfinite(frequencyHz) ? frequencyHz : XR_FREQUENCY_UNSPECIFIED;
    return XR_SUCCEEDED(xrApplyHapticFeedback(session_, &info, reinterpret_cast<const XrHapticBaseHeader*>(&v)));
}

void OpenXrInput::stopVibration(ei::XrHand hand) {
    XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = actions_[std::size_t(OpenXrAction::Haptic)];
    info.subactionPath = hands_[std::size_t(hand)];
    xrStopHapticFeedback(session_, &info);
}

} // namespace aiverse::xr
