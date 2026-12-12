// AIVERSE XR · OpenXR input (roadmap xr-ar, stage X2).
//
// Owns the OpenXR action set, suggests bindings for every profile in OpenXrBindings.h, locates grip/aim poses
// and XR_EXT_hand_tracking joints, and fills an InputFlow XrFrame. The host (OpenXrStereo or another session
// owner) creates it after xrCreateSession, forwards session state changes, calls sync() once per frame after
// xrWaitFrame and hands the result to XrInput::submit(). Losing focus reports false once so the host calls
// XrInput::focusLost(). Graphics-API independent: only core OpenXR and optional input extensions are used.
// Poses are already in AIVERSE's convention (right-handed, +Y up, −Z forward, metres): no conversion.
//
// GPU-TWIN: exempt — per-frame runtime queries (≤ 2 controllers, 2 × 26 joints); no computation to batch.
#pragma once

#include "engine/platform/input/XrInput.h"
#include "engine/xr/OpenXrBindings.h"

#include <openxr/openxr.h>

#include <array>
#include <string>
#include <vector>

namespace aiverse::xr {

class OpenXrInput {
public:
    // Extensions from kOpenXrInputExtensions that the runtime offers; append them to xrCreateInstance.
    static std::vector<std::string> availableExtensions();

    // enabledExtensions: the names actually passed to xrCreateInstance. Throws std::runtime_error when the
    // action set cannot be created or attached; individual profiles the runtime rejects are skipped.
    OpenXrInput(XrInstance instance, XrSystemId system, XrSession session,
                const std::vector<std::string>& enabledExtensions);
    ~OpenXrInput();
    OpenXrInput(const OpenXrInput&) = delete;
    OpenXrInput& operator=(const OpenXrInput&) = delete;

    // Forward every XrEventDataSessionStateChanged / XrEventDataInteractionProfileChanged of this session.
    void sessionStateChanged(XrSessionState state);
    void interactionProfileChanged();

    // Locate everything at `time` in `base`. Returns true and fills `out` while the session is focused;
    // returns false (and leaves `out` released) otherwise.
    bool sync(XrSpace base, XrTime time, lib::gameplay::enhanced::XrFrame& out);

    // amplitude 0..1; seconds ≤ 0 = runtime minimum pulse; frequencyHz 0 = runtime default.
    bool vibrate(lib::gameplay::enhanced::XrHand hand, float amplitude, float seconds, float frequencyHz = 0);
    void stopVibration(lib::gameplay::enhanced::XrHand hand);

    // Names of profiles the runtime accepted, and the profile currently bound to each hand ("" = none).
    const std::vector<std::string>& acceptedProfiles() const { return accepted_; }
    const std::string& currentProfile(lib::gameplay::enhanced::XrHand hand) const { return current_[std::size_t(hand)]; }
    bool handTracking() const { return handTrackers_[0] != XR_NULL_HANDLE; }
    bool focused() const { return focused_; }

private:
    void release();
    void refreshProfiles();
    void locatePose(XrSpace space, XrSpace base, XrTime time, lib::gameplay::enhanced::XrPose& out) const;

    XrInstance instance_ = XR_NULL_HANDLE;
    XrSession session_ = XR_NULL_HANDLE;
    XrActionSet set_ = XR_NULL_HANDLE;
    std::array<XrAction, std::size_t(OpenXrAction::Count)> actions_{};
    std::array<XrPath, 2> hands_{};
    std::array<XrSpace, 2> gripSpaces_{}, aimSpaces_{};
    std::array<XrHandTrackerEXT, 2> handTrackers_{};
    PFN_xrLocateHandJointsEXT locateJoints_ = nullptr;
    PFN_xrDestroyHandTrackerEXT destroyTracker_ = nullptr;
    std::vector<std::string> accepted_;
    std::array<std::string, 2> current_{};
    bool focused_ = false, profilesDirty_ = true;
};

} // namespace aiverse::xr
