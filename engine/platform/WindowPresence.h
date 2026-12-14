#pragma once
// How a desktop window enters the screen: as the active app (a person launched it), shown without taking focus
// (agent / CI / test runs on a computer someone is working at) or fully in the background (macOS: off every screen).
//
//   AIVERSE_NO_FOCUS=1    the window opens and stays visible, but the app never activates itself: keyboard focus
//                         stays in the app the person is typing in. A click on the window activates it as usual.
//   AIVERSE_BACKGROUND=1  stricter: no focus and no activation even on click; macOS also places the window off
//                         every screen and hides the Dock icon (Windows / Linux: the same as AIVERSE_NO_FOCUS
//                         plus a window that never activates).
//
// Unset or empty: the normal foreground window, except for runs started by a coding agent or CI (agentRunFromEnv),
// which default to AIVERSE_NO_FOCUS; "0" always asks for the normal foreground window. Studio also accepts --no-focus / --background, which set the
// variables for itself and every game it starts. Pure header: platform layers (PlatformMac.mm, PlatformWin32.cpp,
// PlatformLinux.cpp), Studio shells and launchers share the parsing; no OS calls here.
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace aiverse::platform {

enum class WindowPresence : uint8_t {
    Foreground,   // activate, key window, window modes (maximized / fullscreen) applied
    NoFocus,      // visible, never activates itself, keeps the asked windowed size
    Background,   // no focus, never activates (even on click); macOS: off screen, no Dock icon
};

inline constexpr const char* kNoFocusEnv = "AIVERSE_NO_FOCUS";
inline constexpr const char* kBackgroundEnv = "AIVERSE_BACKGROUND";

inline bool windowFlagOn(const char* value) { return value && *value && std::strcmp(value, "0") != 0; }

// Background wins over NoFocus. agentRun: the process was started by a coding agent or CI (see agentRunFromEnv);
// such runs default to NoFocus unless AIVERSE_NO_FOCUS is set explicitly ("0" asks for the normal foreground window).
inline WindowPresence windowPresenceFrom(const char* background, const char* noFocus, bool agentRun = false) {
    if (windowFlagOn(background)) return WindowPresence::Background;
    if (windowFlagOn(noFocus)) return WindowPresence::NoFocus;
    if (noFocus && *noFocus) return WindowPresence::Foreground;   // explicit "0"
    return agentRun ? WindowPresence::NoFocus : WindowPresence::Foreground;
}

// Variables that agent shells and CI set for every command they run: Claude Code (CLAUDECODE), Codex (CODEX_SANDBOX),
// CI services (CI, GITHUB_ACTIONS) and AIVERSE_AGENT for other tools. A game or Studio started from such a shell
// opens without focus even when the agent forgot AIVERSE_NO_FOCUS. Not inherited through `open` (Launch Services
// starts apps with a fresh environment): agents start the executable inside the bundle, or `open -g --env ...`.
inline constexpr const char* kAgentRunEnv[] = {"CLAUDECODE", "CODEX_SANDBOX", "CI", "GITHUB_ACTIONS", "AIVERSE_AGENT"};

template <class Getenv>
bool agentRunFrom(Getenv&& get) {
    for (const char* name : kAgentRunEnv)
        if (windowFlagOn(get(name)) && std::strcmp(get(name), "false") != 0) return true;
    return false;
}

inline bool agentRunFromEnv() { return agentRunFrom([](const char* n) { return std::getenv(n); }); }

inline WindowPresence windowPresenceFromEnv() {
    return windowPresenceFrom(std::getenv(kBackgroundEnv), std::getenv(kNoFocusEnv), agentRunFromEnv());
}

// True when the app may activate itself, become key or take a Space / the whole monitor.
inline bool windowTakesFocus(WindowPresence p) { return p == WindowPresence::Foreground; }

// Command-line form for apps that parse their own arguments (Studio): "--no-focus" / "--background".
// Returns the presence the argument asks for, or Foreground when it is not one of them.
inline WindowPresence windowPresenceArgument(const char* arg) {
    if (!arg) return WindowPresence::Foreground;
    if (std::strcmp(arg, "--no-focus") == 0) return WindowPresence::NoFocus;
    if (std::strcmp(arg, "--background") == 0) return WindowPresence::Background;
    return WindowPresence::Foreground;
}

// Environment variable and value that select a presence for this process and its children (Foreground: none).
inline const char* windowPresenceEnvName(WindowPresence p) {
    return p == WindowPresence::Background ? kBackgroundEnv : p == WindowPresence::NoFocus ? kNoFocusEnv : nullptr;
}

} // namespace aiverse::platform
