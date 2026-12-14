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

// Without focus Studio's windows are non-activating panels: a click (a person's, or an agent's background click)
// reaches the page and may make the window key for typing, but never activates Studio over the frontmost app.
// With focus they are ordinary windows.
@interface StudioNoFocusPanel : NSPanel
@end
@implementation StudioNoFocusPanel
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

inline NSWindow* studioNewWindow(NSRect rect, NSWindowStyleMask style) {
    if (studioTakesFocus())
        return [[NSWindow alloc] initWithContentRect:rect styleMask:style backing:NSBackingStoreBuffered defer:NO];
    NSPanel* panel=[[StudioNoFocusPanel alloc] initWithContentRect:rect styleMask:style|NSWindowStyleMaskNonactivatingPanel
                                                            backing:NSBackingStoreBuffered defer:NO];
    panel.hidesOnDeactivate=NO;   // panels hide when their app deactivates by default
    panel.floatingPanel=NO;       // ordinary window level, not above other apps
    panel.becomesKeyOnlyIfNeeded=NO;
    return panel;
}
