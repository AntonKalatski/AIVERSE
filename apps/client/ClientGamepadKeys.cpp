// Keyboard key names (hotkeys, script commands, UI): compiled with or without the gamepad module.
#include "ClientGamepad.h"

namespace aiverse::client {

using platform::Key;

const char* ClientGamepad::keyName(Key key) {
    static const char* kNames[] = {"Unknown", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
                                   "U", "V", "W", "X", "Y", "Z", "Num0", "Num1", "Num2", "Num3", "Num4", "Num5", "Num6", "Num7", "Num8", "Num9",
                                   "Escape", "Enter", "Tab", "Backspace", "Delete", "Insert", "Space", "Left", "Right", "Up", "Down", "Home",
                                   "End", "PageUp", "PageDown", "LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt",
                                   "LeftSuper", "RightSuper", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
                                   "Minus", "Equal", "LeftBracket", "RightBracket", "Semicolon", "Apostrophe", "Comma", "Period", "Slash",
                                   "Backslash", "GraveAccent"};
    static_assert(sizeof kNames / sizeof kNames[0] == size_t(Key::Count), "key names follow platform::Key");
    return size_t(key) < size_t(Key::Count) ? kNames[size_t(key)] : "Unknown";
}

Key ClientGamepad::keyFromName(const std::string& n) {
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') return Key(int(Key::A) + n[0] - 'a');
    for (size_t i = 1; i < size_t(Key::Count); i++) if (n == keyName(Key(i))) return Key(i);
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return Key(int(Key::Num0) + (n[0] - '0'));
    return Key::Unknown;
}

} // namespace aiverse::client
