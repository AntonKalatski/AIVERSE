// AR device probe in the game client (roadmap xr-ar X8b). Compiled only with CMake AIVERSE_AR_PROBE=ON (together with
// AIVERSE_ARKIT on iOS or AIVERSE_ARCORE on Android): starts engine/xr/ArProbe.h on the first frame and logs its
// summary to the device console. A device check, not a game feature: the game itself keeps running as usual.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArProbe.h"

#include <cstdio>
#include <memory>
#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace aiverse::client {

void clientArProbeFrame(double dt) {
    static std::unique_ptr<xr::ArProbe> probe;
    if (!probe) {
        std::string why;
        auto backend = xr::makeNativeArBackend(&why);
        probe = std::make_unique<xr::ArProbe>(std::move(backend), [](const std::string& line) {
#if defined(__ANDROID__)
            __android_log_print(ANDROID_LOG_INFO, "aiverse-ar", "%s", line.c_str());
#else
            std::fprintf(stderr, "%s\n", line.c_str());
            std::fflush(stderr);
#endif
        }, why);
    }
    probe->frame(dt);
}

} // namespace aiverse::client
