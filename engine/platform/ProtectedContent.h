// Protected build: the resource key of this process (docs/protected-build.md).
// "derived" builds reconstruct it from the binary; "server" builds activate once per process — a grant
// cached on this device (userDataDir()/protected/), else the project's key server — before the first
// pack is mounted, then publishes it as pack::activatedContentKey() for ContentReader. Thread-safe; false in an ordinary build, when activation failed or (anti-debug) a debugger is attached (see
// platform::protectionStatus()).
#pragma once
#include "engine/pack/PackCrypto.h"

namespace aiverse::platform {
bool protectedContentKey(pack::Key& out);   // wipe `out` (pack::wipeBytes) when done
}
