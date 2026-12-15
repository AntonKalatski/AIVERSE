#pragma once
#include <optional>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN   // no rpcndr.h: its `small` macro breaks `bool small` in GameClientMatch.cpp (MSVC)
#endif
// Keep the Win16 distance macros and rpcndr.h `small` out of client and renderer headers.
#pragma push_macro("near")
#pragma push_macro("far")
#pragma push_macro("small")
#include <windows.h>
#pragma pop_macro("small")
#pragma pop_macro("far")
#pragma pop_macro("near")
#elif !defined(__EMSCRIPTEN__)
#include <time.h>
#endif

namespace aiverse::platform {
// GPU-TWIN: exempt — current host thread accounting, independent of simulation dt.
// CPU time excludes sleep and preemption. The difference from wall time cannot
// distinguish between them or identify a lock holder.
inline std::optional<double> threadCpuMilliseconds() noexcept {
#if defined(_WIN32)
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
        const auto ticks = [](FILETIME t) {
            return double(t.dwHighDateTime) * 4294967296.0 + double(t.dwLowDateTime);
        };
        return (ticks(kernel) + ticks(user)) / 10000.0;
    }
#elif defined(CLOCK_THREAD_CPUTIME_ID) && !defined(__EMSCRIPTEN__)
    timespec stamp{};
    if (::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &stamp) == 0)
        return double(stamp.tv_sec) * 1000.0 + double(stamp.tv_nsec) * 1e-6;
#endif
    return {};
}
} // namespace aiverse::platform
