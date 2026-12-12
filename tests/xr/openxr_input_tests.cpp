// AIVERSE XR stage X2: OpenXR binding table checks (always) and a live run against an OpenXR runtime with
// XR_MND_headless (Monado on Linux CI/containers). Without such a runtime the live part exits 77 (CTest SKIP).
#include "engine/xr/OpenXrInput.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <utility>

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::enhanced;
#define CHECK(x) do { if (!(x)) { std::cerr << "OpenXR input failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)

static bool endsWith(std::string_view s, std::string_view tail) { return s.size() >= tail.size() && s.substr(s.size() - tail.size()) == tail; }

static void tableChecks() {
    std::set<std::string_view> names;
    for (const auto& a : ax::kOpenXrActions) {
        CHECK(!a.name.empty() && a.name.size() < 64 && names.insert(a.name).second);
        for (char c : a.name) CHECK((c >= 'a' && c <= 'z') || c == '_' );  // OpenXR well-formed action names
    }
    std::set<std::string_view> profiles;
    for (const auto& p : ax::kOpenXrProfiles) {
        CHECK(p.path.rfind("/interaction_profiles/", 0) == 0 && profiles.insert(p.path).second);
        std::set<std::pair<int, int>> seen;
        bool grip = false, aim = false, haptic = false;
        for (const auto& b : p.bindings) {
            CHECK(b.hands >= 1 && b.hands <= 3);
            CHECK(b.component.rfind("/input/", 0) == 0 || b.component.rfind("/output/", 0) == 0);
            for (int h = 0; h < 2; ++h)
                if (b.hands & (1 << h)) CHECK(seen.insert({int(b.action), h}).second);  // one source per action and hand
            const auto kind = ax::kOpenXrActions[std::size_t(b.action)].kind;
            switch (kind) {
            case ax::OpenXrActionKind::Pose: CHECK(endsWith(b.component, "/pose")); break;
            case ax::OpenXrActionKind::Haptic: CHECK(b.component == "/output/haptic"); break;
            case ax::OpenXrActionKind::Vector2: CHECK(!endsWith(b.component, "/x") && !endsWith(b.component, "/y") && !endsWith(b.component, "/click")); break;
            case ax::OpenXrActionKind::Boolean: CHECK(endsWith(b.component, "/click") || endsWith(b.component, "/touch")); break;
            case ax::OpenXrActionKind::Float: CHECK(endsWith(b.component, "/value") || endsWith(b.component, "/click")); break;
            }
            grip |= b.action == ax::OpenXrAction::GripPose && b.hands == ax::kBothHands;
            aim |= b.action == ax::OpenXrAction::AimPose && b.hands == ax::kBothHands;
            haptic |= b.action == ax::OpenXrAction::Haptic;
        }
        CHECK(grip && aim);
        CHECK(haptic == (p.extension != "XR_EXT_hand_interaction"));  // tracked hands cannot vibrate
        if (!p.extension.empty()) {
            bool listed = false;
            for (auto e : ax::kOpenXrInputExtensions) listed |= e == p.extension;
            CHECK(listed);
        }
    }
}

static int liveRun() {
    std::vector<std::string> enabled = ax::OpenXrInput::availableExtensions();
    uint32_t count = 0;
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) { std::cout << "SKIP: no OpenXR runtime\n"; return 77; }
    std::vector<XrExtensionProperties> props(count, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, count, &count, props.data());
    bool headless = false;
    for (const auto& p : props) headless |= std::strcmp(p.extensionName, "XR_MND_headless") == 0;
    if (!headless) { std::cout << "SKIP: runtime has no XR_MND_headless\n"; return 77; }
    std::vector<const char*> names{"XR_MND_headless"};
    for (const auto& e : enabled) names.push_back(e.c_str());
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strcpy(ci.applicationInfo.applicationName, "aiverse_openxr_input_tests");
    std::strcpy(ci.applicationInfo.engineName, "AIVERSE");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ci.enabledExtensionCount = uint32_t(names.size());
    ci.enabledExtensionNames = names.data();
    XrInstance instance = XR_NULL_HANDLE;
    if (XR_FAILED(xrCreateInstance(&ci, &instance))) { std::cout << "SKIP: runtime refused an instance (service not running?)\n"; return 77; }
    XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};
    si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    CHECK(XR_SUCCEEDED(xrGetSystem(instance, &si, &system)));
    XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};
    sc.systemId = system;
    XrSession session = XR_NULL_HANDLE;
    CHECK(XR_SUCCEEDED(xrCreateSession(instance, &sc, &session)));
    XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    ref.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    ref.poseInReferenceSpace.orientation.w = 1;
    XrSpace local = XR_NULL_HANDLE;
    CHECK(XR_SUCCEEDED(xrCreateReferenceSpace(session, &ref, &local)));
    {
        ax::OpenXrInput input(instance, system, session, enabled);
        // The runtime validated every suggested path of the core profiles it knows.
        std::cout << "accepted profiles:";
        for (const auto& p : input.acceptedProfiles()) std::cout << ' ' << p;
        std::cout << "\nhand tracking: " << (input.handTracking() ? "yes" : "no") << '\n';
        CHECK(!input.acceptedProfiles().empty());
        bool simple = false;
        for (const auto& p : input.acceptedProfiles()) simple |= p == "/interaction_profiles/khr/simple_controller";
        CHECK(simple);
        // Not focused yet: sync reports false and a released frame; vibration is refused.
        ei::XrFrame frame;
        frame.controllers[0].active = true;
        CHECK(!input.sync(local, 1, frame) && !frame.controllers[0].active);
        CHECK(!input.vibrate(ei::XrHand::Right, 0.5f, 0.05f));
        // Drive the session lifecycle and forward states as a host does.
        bool begun = false, focused = false;
        for (int i = 0; i < 400 && !focused; ++i) {
            XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
            const XrResult r = xrPollEvent(instance, &ev);
            if (r == XR_EVENT_UNAVAILABLE) continue;  // headless sessions take no part in the frame loop
            CHECK(XR_SUCCEEDED(r));
            if (ev.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) input.interactionProfileChanged();
            if (ev.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
            const auto state = reinterpret_cast<const XrEventDataSessionStateChanged&>(ev).state;
            input.sessionStateChanged(state);
            std::cout << "session state " << int(state) << '\n';
            if (state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo b{XR_TYPE_SESSION_BEGIN_INFO};
                b.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                CHECK(XR_SUCCEEDED(xrBeginSession(session, &b)));
                begun = true;
            }
            focused = state == XR_SESSION_STATE_FOCUSED;
        }
        std::cout << "session began: " << begun << ", focused: " << focused << '\n';
        CHECK(begun);
        if (focused) {
            XrTime now = 1;
            XrFrameWaitInfo w{XR_TYPE_FRAME_WAIT_INFO};
            XrFrameState fs{XR_TYPE_FRAME_STATE};
            if (XR_SUCCEEDED(xrWaitFrame(session, &w, &fs))) now = fs.predictedDisplayTime;
            CHECK(input.sync(local, now, frame));
            // Feed InputFlow exactly like the host does; whatever the runtime reports must stay well-formed.
            ei::InputFlow flow;
            ei::XrInput xr(flow);
            xr.submit(frame);
            flow.update(0.016f);
            for (int h = 0; h < 2; ++h) {
                const auto& pad = frame.controllers[std::size_t(h)];
                std::cout << "hand " << h << ": profile '" << input.currentProfile(ei::XrHand(h)) << "' active " << pad.active
                          << " grip valid " << pad.grip.valid << '\n';
                for (float v : pad.axes) CHECK(v >= -1.0f && v <= 1.0f);
            }
            input.vibrate(ei::XrHand::Left, 0.3f, 0.02f);
            input.stopVibration(ei::XrHand::Left);
        }
    }
    xrDestroySpace(local);
    xrDestroySession(session);
    xrDestroyInstance(instance);
    return 0;
}

int main() {
    tableChecks();
    std::cout << "OpenXR binding table: " << ax::kOpenXrProfiles.size() << " profiles checked\n";
    const int live = liveRun();
    if (live == 0) std::cout << "OpenXR input live run passed\n";
    return live;
}
