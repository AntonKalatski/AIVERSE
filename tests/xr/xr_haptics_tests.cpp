// AIVERSE XR stage X2b: controller haptics through the shared haptics system — the bridge lists both XR
// controllers as gamepads in free slots next to a real pad, sends mixed motor levels to the hands as pulses
// (amplitude, motor -> frequency), stops them, respects player settings, and restores the platform backend.
#include "engine/xr/XrHaptics.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace hp = aiverse::platform::haptics;
namespace ax = aiverse::xr;
using Hand = aiverse::lib::gameplay::enhanced::XrHand;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR haptics failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

struct Pulse { Hand hand; float amplitude, seconds, hz; };
static std::vector<Pulse> g_pulses;
static std::vector<Hand> g_stops;
static int g_padMotors = 0, g_padStops = 0;

static int padDevices(hp::DeviceInfo* out, int max) {
    if (max < 1) return 0;
    out[0].index = 0; out[0].kind = hp::DeviceKind::Gamepad; out[0].name = "pad"; out[0].dualMotor = true;
    return 1;
}
static void padMotors(int device, float, float) { CHECK(device == 0); ++g_padMotors; }
static void padStop(int) { ++g_padStops; }
static const hp::Backend kPad{"pad", padDevices, padMotors, nullptr, padStop};

int main() {
    hp::detail::setBackend(&kPad);
    auto& sys = hp::system();
    {
        ax::XrHapticsBridge bridge({}, [](Hand h, float a, float s, float hz) { g_pulses.push_back({h, a, s, hz}); },
                                   [](Hand h) { g_stops.push_back(h); });
        CHECK(bridge.install() && bridge.installed());
        CHECK(&hp::detail::backend() != &kPad);
        // Controllers off: only the pad.
        CHECK(sys.devices().size() == 1);
        bridge.setControllers(true);
        const auto devs = sys.devices();
        CHECK(devs.size() == 3 && devs[1].name == "XR controller (left)" && devs[2].name == "XR controller (right)");
        CHECK(bridge.slot(Hand::Left) == 1 && bridge.slot(Hand::Right) == 2);   // slot 0 is the real pad

        // A heavy-only effect on gamepads: pad motors + one pulse per hand at the low frequency.
        hp::Effect heavy; heavy.duration = 0.3f; heavy.intensity = 0.8f; heavy.sharpness = 0.0f;
        sys.play(heavy, 1, hp::Target::Gamepad);
        sys.update(0.016f);
        CHECK(g_padMotors == 1 && g_pulses.size() == 2);
        CHECK(g_pulses[0].hand == Hand::Left && g_pulses[1].hand == Hand::Right);
        CHECK(near(g_pulses[0].amplitude, sys.stats().lastGamepad.low) && near(g_pulses[0].hz, 80));
        CHECK(g_pulses[0].seconds > hp::System::kKeepAlive);   // outlives the keep-alive gap
        // Held level: re-sent on the keep-alive, not every frame.
        const auto before = g_pulses.size();
        sys.update(0.016f);
        CHECK(g_pulses.size() == before);
        for (int i = 0; i < 6; ++i) sys.update(0.02f);
        CHECK(g_pulses.size() > before);
        // Effect over: the hands get a stop.
        for (int i = 0; i < 20; ++i) sys.update(0.03f);
        CHECK(sys.stats().lastGamepad.low == 0 && sys.stats().lastGamepad.high == 0);
        CHECK(g_stops.size() >= 2);

        // Light motor -> high frequency; mixed -> in between.
        CHECK(near(bridge.frequency(0, 1), 250) && near(bridge.frequency(1, 1), 165) && near(ax::XrHapticsBridge::amplitude(0.3f, 0.7f), 0.7f));

        // Direct pulses follow the player's settings.
        g_pulses.clear();
        bridge.pulse(Hand::Right, 0.5f, 0.05f);
        CHECK(g_pulses.size() == 1 && near(g_pulses[0].amplitude, 0.5f * sys.settings().strength));
        auto s = sys.settings(); s.enabled = false; sys.setSettings(s);
        bridge.pulse(Hand::Right, 0.5f, 0.05f);
        CHECK(g_pulses.size() == 1);
        s.enabled = true; sys.setSettings(s);

        // Controllers lost: stop both, back to the pad only.
        g_stops.clear();
        bridge.setControllers(false);
        CHECK(g_stops.size() == 2 && sys.devices().size() == 1 && bridge.slot(Hand::Left) == -1);
        bridge.pulse(Hand::Left, 1, 0.1f);
        CHECK(g_pulses.size() == 1);

        // A second bridge cannot stack on the first.
        ax::XrHapticsBridge other({}, nullptr, nullptr);
        CHECK(!other.install());
    }
    // Destruction uninstalls: the previous (test) backend is back.
    CHECK(&hp::detail::backend() == &kPad);
    hp::detail::setBackend(nullptr);
    std::cout << "xr haptics: controller slots, mixed pulses, keep-alive, stop, frequency, settings, uninstall passed\n";
    return 0;
}
