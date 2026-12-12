// Keyboard key names, one table for the engine (InputFlow action assets and rebind profiles, client hotkeys and
// script key events, top-down control buttons). Names follow platform::Key.
#pragma once
#include "Platform.h"
#include <array>
#include <cstddef>
#include <string_view>

namespace aiverse::platform {

inline constexpr std::array<const char*, static_cast<std::size_t>(Key::Count)> kKeyNames = {{
    "Unknown", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
    "U", "V", "W", "X", "Y", "Z", "Num0", "Num1", "Num2", "Num3", "Num4", "Num5", "Num6", "Num7", "Num8", "Num9",
    "Escape", "Enter", "Tab", "Backspace", "Delete", "Insert", "Space", "Left", "Right", "Up", "Down", "Home",
    "End", "PageUp", "PageDown", "LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt",
    "LeftSuper", "RightSuper", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Minus", "Equal", "LeftBracket", "RightBracket", "Semicolon", "Apostrophe", "Comma", "Period", "Slash",
    "Backslash", "GraveAccent"}};

inline const char* keyName(Key key) {
    return static_cast<std::size_t>(key) < kKeyNames.size() ? kKeyNames[static_cast<std::size_t>(key)] : "Unknown";
}

// Exact table names (case-sensitive), plus the short forms authors write: a lowercase letter, a digit 0-9, and
// Shift / Ctrl / Alt / Super for the left modifier. Key::Unknown when nothing matches.
inline Key keyFromName(std::string_view n) {
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') return Key(int(Key::A) + (n[0] - 'a'));
    for (std::size_t i = 1; i < kKeyNames.size(); ++i)
        if (n == kKeyNames[i]) return Key(i);
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return Key(int(Key::Num0) + (n[0] - '0'));
    if (n == "Shift") return Key::LeftShift;
    if (n == "Ctrl") return Key::LeftCtrl;
    if (n == "Alt") return Key::LeftAlt;
    if (n == "Super") return Key::LeftSuper;
    return Key::Unknown;
}

} // namespace aiverse::platform
