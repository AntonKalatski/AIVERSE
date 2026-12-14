// Windows, Linux and headless builds: no app-level camera permission (the OS privacy settings decide when the device
// opens). Web: the browser asks on the first getUserMedia; until then the state is Unknown and request() is a no-op
// (CameraCapture::open triggers the browser prompt, best from a user gesture).
#include "engine/platform/CameraPermission.h"

namespace aiverse::platform::camera {
#if defined(__EMSCRIPTEN__)
Permission permission() { return Permission::Unknown; }
#else
Permission permission() { return Permission::Granted; }
#endif
void request() {}
} // namespace aiverse::platform::camera
