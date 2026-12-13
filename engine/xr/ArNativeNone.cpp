// AIVERSE XR · no native AR backend in this build (stage X8). ARCore: engine/xr/ArCoreBackend.cpp (AIVERSE_ARCORE),
// ARKit: engine/xr/ArKitBackend.mm (AIVERSE_ARKIT).
// GPU-TWIN: exempt — stub, no computation.
#include "engine/xr/ArNativeBackend.h"

namespace aiverse::xr {

std::unique_ptr<ArBackend> makeNativeArBackend(std::string* why) {
    if (why) *why = "this build has no native AR backend (Android: AIVERSE_ARCORE, iOS: AIVERSE_ARKIT; web: WebXR host)";
    return nullptr;
}

void nativeArSetDisplay(ArBackend&, int, int, int) {}

} // namespace aiverse::xr
