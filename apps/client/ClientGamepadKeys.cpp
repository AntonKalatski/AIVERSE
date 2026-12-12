// Keyboard key names (hotkeys, script commands, UI): compiled with or without the gamepad module; the table is
// engine/platform/KeyNames.h, shared with InputFlow assets.
#include "ClientGamepad.h"
#include "engine/platform/KeyNames.h"

namespace aiverse::client {

using platform::Key;

const char* ClientGamepad::keyName(Key key) { return platform::keyName(key); }

Key ClientGamepad::keyFromName(const std::string& n) { return platform::keyFromName(n); }

} // namespace aiverse::client
