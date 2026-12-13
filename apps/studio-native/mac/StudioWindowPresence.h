// Showing a Studio window without stealing focus (engine/platform/WindowPresence.h, --no-focus / AIVERSE_NO_FOCUS).
// Studio is a Regular app: makeKeyAndOrderFront on a window restored or opened while the person works in another app
// (a floating panel from the saved layout, an agent call over MCP) activates Studio. Without focus the window is only
// ordered in front; once the person has activated Studio themselves, windows become key as usual.
#pragma once
#import <AppKit/AppKit.h>
#include "engine/platform/WindowPresence.h"

inline bool studioTakesFocus() {
    static const bool takes = aiverse::platform::windowTakesFocus(aiverse::platform::windowPresenceFromEnv());
    return takes;
}

inline void studioPresentWindow(NSWindow* window) {
    if (studioTakesFocus() || NSApp.isActive) [window makeKeyAndOrderFront:nil];
    else [window orderFrontRegardless];
}
