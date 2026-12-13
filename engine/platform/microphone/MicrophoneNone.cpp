// Windows, Linux and headless builds: no app-level microphone permission (the OS privacy settings decide when the
// device opens). Web: the browser asks on the first capture; until then the state is Unknown and request() is a no-op
// (AudioCapture::open triggers the browser prompt from a user gesture).
#include "engine/platform/Microphone.h"

namespace aiverse::platform::microphone {
#if defined(__EMSCRIPTEN__)
Permission permission() { return Permission::Unknown; }
#else
Permission permission() { return Permission::Granted; }
#endif
void request() {}
} // namespace aiverse::platform::microphone
