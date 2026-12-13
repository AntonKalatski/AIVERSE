// VOCE S5: screen reader shortcuts through InputFlow (apps/client/ScreenReaderInput.h).
#include "apps/client/ScreenReaderInput.h"
#include <cstdio>

using namespace aiverse;
static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static std::vector<std::string> key(client::ScreenReaderInput& in, platform::Key k, bool down) {
    platform::Event e;
    e.type = down ? platform::EventType::KeyDown : platform::EventType::KeyUp;
    e.key = k;
    return in.onEvent(e);
}

int main() {
    client::ScreenReaderInput in;
    using K = platform::Key;
    CHECK(key(in, K::R, true).empty());                        // R alone does nothing
    key(in, K::R, false);
    key(in, K::LeftCtrl, true);
    CHECK(key(in, K::R, true).empty());                        // Ctrl+R is not the shortcut
    key(in, K::R, false);
    key(in, K::LeftAlt, true);
    auto a = key(in, K::R, true);
    CHECK(a.size() == 1 && a[0] == "Accessibility.ToggleReader");
    CHECK(key(in, K::R, true).empty());                        // key repeat does not toggle again
    key(in, K::R, false);
    a = key(in, K::Space, true);
    CHECK(a.size() == 1 && a[0] == "Accessibility.ReadAgain");
    key(in, K::Space, false);
    a = key(in, K::A, true);
    CHECK(a.size() == 1 && a[0] == "Accessibility.ReadScreen");
    key(in, K::A, false);
    platform::Event lost; lost.type = platform::EventType::FocusLost;
    in.onEvent(lost);                                           // modifiers released by focus loss
    CHECK(key(in, K::R, true).empty());
    key(in, K::R, false);
    key(in, K::RightCtrl, true); key(in, K::RightAlt, true);
    a = key(in, K::R, true);
    CHECK(a.size() == 1);
    std::printf("screen reader input tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
