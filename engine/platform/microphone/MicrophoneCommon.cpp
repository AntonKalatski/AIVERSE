#include "engine/platform/Microphone.h"

namespace aiverse::platform::microphone {
const char* permissionName(Permission p) {
    switch (p) {
    case Permission::Unknown: return "unknown";
    case Permission::Asking: return "asking";
    case Permission::Granted: return "granted";
    case Permission::Denied: return "denied";
    }
    return "unknown";
}
} // namespace aiverse::platform::microphone
