#pragma once
#include <array>
#include <chrono>
#include <cstddef>
#include <string_view>

namespace aiverse::pulse {
// Owner-thread start-to-start samples. beginFrame N+1 belongs to interval N.
// GPU-TWIN: exempt — optional clock reads, no simulation or rendering work.
enum class Phase : size_t { Begin, End, Content, Plugins, FrameSlot, Drawable, Present, Count };
struct PlatformTiming {
    static constexpr std::array<std::string_view, size_t(Phase::Count)> names{
        "platform.begin", "platform.end", "platform.content", "platform.plugins",
        "platform.frameSlot", "platform.drawable", "platform.present"};
    std::array<double, names.size()> ms{};
    std::array<bool, names.size()> observed{};
    bool enabled = false;

    template<class Frame> void flush(Frame& f) noexcept {
        for (size_t i = 0; i < ms.size(); ++i)
            if (observed[i]) f.addScope(names[i], ms[i]);
        ms = {};
        observed = {};
    }
};
inline thread_local PlatformTiming platformTiming;

template<class Fn> decltype(auto) timed(Phase phase, Fn&& fn) {
    if (!platformTiming.enabled) return fn();
    using Clock = std::chrono::steady_clock;
    struct Timer {
        size_t i;
        Clock::time_point start;
        ~Timer() {
            platformTiming.ms[i] += std::chrono::duration<double, std::milli>(Clock::now()-start).count();
            platformTiming.observed[i] = true;
        }
    } timer{size_t(phase), Clock::now()};
    return fn();
}
} // namespace aiverse::pulse
