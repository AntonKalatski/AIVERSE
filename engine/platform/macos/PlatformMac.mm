// macOS: Cocoa window + CAMetalLayer + Metal backend. Objective-C++ with ARC.
#include "../PlatformCommon.h"
#include "../../pulse/PlatformTiming.h"
#include "../WindowPresence.h"
#include "../../gfx/Gfx.h"

#include <cstring>
#include <cstdlib>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

using namespace aiverse;
using namespace aiverse::platform;
using aiverse::platform::detail::state;

static std::unique_ptr<gfx::Device> g_device;
static NSWindow* g_window = nil;
static NSCursor* g_gameCursor = nil;
static bool g_pointerLocked = false;
// Strong owner of the app delegate: NSApp.delegate is weak, and once the timer is invalidated
// nothing else retains it (a freed delegate crashed in -tick when the window closed).
static id g_delegate = nil;
static std::chrono::steady_clock::time_point g_last;

// Window presence (engine/platform/WindowPresence.h), for runs that must not disturb the person at the Mac:
// AIVERSE_NO_FOCUS=1 (agents, tests): the window opens on screen in front of other windows, but the app never
// activates itself or becomes key; no Dock icon, keyboard focus stays where the person types. A click on the window
// activates it as usual. Window modes (maximized / fullscreen) are not applied: they would take the screen or a Space.
// AIVERSE_BACKGROUND=1 (scripted captures, CI): no Dock icon, no activation, no key window; the window is ordered in
// behind every other window and placed beyond all screens, so it renders (and AIVERSE_SCREENSHOT works) without
// ever being seen. It gets no mouse or keyboard input. Unset, "0" or empty: the normal foreground window.
static WindowPresence presence() {
    static const WindowPresence p = windowPresenceFromEnv();
    return p;
}
static bool backgroundRun() { return presence() == WindowPresence::Background; }
static bool takesFocus() { return windowTakesFocus(presence()); }

// AppKit keeps titled windows on a screen (constrainFrameRect); a background run needs the frame it asked for.
@interface AiverseBackgroundWindow : NSWindow
@end
@implementation AiverseBackgroundWindow
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen*)screen { return frame; }
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

// Bottom-left corner for a window of the given size that lies outside every screen.
static NSPoint offscreenOrigin(NSSize size) {
    CGFloat minX = 0, minY = 0;
    for (NSScreen* s in NSScreen.screens) {
        minX = MIN(minX, NSMinX(s.frame));
        minY = MIN(minY, NSMinY(s.frame));
    }
    return NSMakePoint(minX - size.width - 4000, minY - size.height - 4000);
}

static uint8_t modsFrom(NSEventModifierFlags f) {
    uint8_t m = 0;
    if (f & NSEventModifierFlagShift) m |= kModShift;
    if (f & NSEventModifierFlagControl) m |= kModCtrl;
    if (f & NSEventModifierFlagOption) m |= kModAlt;
    if (f & NSEventModifierFlagCommand) m |= kModSuper;
    return m;
}

static Key mapKeyCode(unsigned short k) {
    // Carbon virtual key codes (kVK_*)
    static const struct { unsigned short code; Key key; } table[] = {
        {0x00, Key::A}, {0x0B, Key::B}, {0x08, Key::C}, {0x02, Key::D}, {0x0E, Key::E}, {0x03, Key::F}, {0x05, Key::G},
        {0x04, Key::H}, {0x22, Key::I}, {0x26, Key::J}, {0x28, Key::K}, {0x25, Key::L}, {0x2E, Key::M}, {0x2D, Key::N},
        {0x1F, Key::O}, {0x23, Key::P}, {0x0C, Key::Q}, {0x0F, Key::R}, {0x01, Key::S}, {0x11, Key::T}, {0x20, Key::U},
        {0x09, Key::V}, {0x0D, Key::W}, {0x07, Key::X}, {0x10, Key::Y}, {0x06, Key::Z},
        {0x1D, Key::Num0}, {0x12, Key::Num1}, {0x13, Key::Num2}, {0x14, Key::Num3}, {0x15, Key::Num4},
        {0x17, Key::Num5}, {0x16, Key::Num6}, {0x1A, Key::Num7}, {0x1C, Key::Num8}, {0x19, Key::Num9},
        {0x35, Key::Escape}, {0x24, Key::Enter}, {0x30, Key::Tab}, {0x33, Key::Backspace}, {0x75, Key::Delete},
        {0x31, Key::Space}, {0x7B, Key::Left}, {0x7C, Key::Right}, {0x7E, Key::Up}, {0x7D, Key::Down},
        {0x73, Key::Home}, {0x77, Key::End}, {0x74, Key::PageUp}, {0x79, Key::PageDown},
        {0x38, Key::LeftShift}, {0x3C, Key::RightShift}, {0x3B, Key::LeftCtrl}, {0x3E, Key::RightCtrl},
        {0x3A, Key::LeftAlt}, {0x3D, Key::RightAlt}, {0x37, Key::LeftSuper}, {0x36, Key::RightSuper},
        {0x7A, Key::F1}, {0x78, Key::F2}, {0x63, Key::F3}, {0x76, Key::F4}, {0x60, Key::F5}, {0x61, Key::F6},
        {0x62, Key::F7}, {0x64, Key::F8}, {0x65, Key::F9}, {0x6D, Key::F10}, {0x67, Key::F11}, {0x6F, Key::F12},
        {0x1B, Key::Minus}, {0x18, Key::Equal}, {0x21, Key::LeftBracket}, {0x1E, Key::RightBracket},
        {0x29, Key::Semicolon}, {0x27, Key::Apostrophe}, {0x2B, Key::Comma}, {0x2F, Key::Period},
        {0x2C, Key::Slash}, {0x2A, Key::Backslash}, {0x32, Key::GraveAccent},
    };
    for (auto& e : table) if (e.code == k) return e.key;
    return Key::Unknown;
}

static void updateSizes(NSView* view) {
    auto& S = state();
    NSRect b = view.bounds;
    CGFloat scale = view.window ? view.window.backingScaleFactor : 1.0;
    if (!S.cfg.highDpi) scale = 1.0;
    S.winW = float(b.size.width); S.winH = float(b.size.height);
    S.scale = float(scale);
    S.fbW = int(b.size.width * scale); S.fbH = int(b.size.height * scale);
    ((CAMetalLayer*)view.layer).contentsScale = scale;
}

@interface AiverseView : NSView
@end

@implementation AiverseView
- (void)resetCursorRects {
    [super resetCursorRects];
    if (g_gameCursor) [self addCursorRect:self.bounds cursor:g_gameCursor];
}
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)wantsUpdateLayer { return YES; }
- (CALayer*)makeBackingLayer { return [CAMetalLayer layer]; }
- (instancetype)initWithFrame:(NSRect)r {
    if ((self = [super initWithFrame:r])) {
        self.wantsLayer = YES;
        self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
        NSTrackingArea* ta = [[NSTrackingArea alloc] initWithRect:NSZeroRect
            options:NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil];
        [self addTrackingArea:ta];
    }
    return self;
}
- (void)viewDidChangeBackingProperties { updateSizes(self); }
- (void)setFrameSize:(NSSize)s {
    [super setFrameSize:s];
    updateSizes(self);
    Event e; e.type = EventType::Resized; detail::dispatch(e);
}
- (void)mouse:(NSEvent*)ev type:(EventType)t button:(int)b {
    NSPoint p = [self convertPoint:ev.locationInWindow fromView:nil];
    Event e; e.type = t; e.x = float(p.x); e.y = float(p.y); e.button = b; e.mods = modsFrom(ev.modifierFlags);
    e.deltaX = float(ev.deltaX); e.deltaY = float(ev.deltaY);
    detail::dispatch(e);
}
- (void)mouseDown:(NSEvent*)e { [self mouse:e type:EventType::MouseDown button:0]; }
- (void)mouseUp:(NSEvent*)e { [self mouse:e type:EventType::MouseUp button:0]; }
- (void)rightMouseDown:(NSEvent*)e { [self mouse:e type:EventType::MouseDown button:1]; }
- (void)rightMouseUp:(NSEvent*)e { [self mouse:e type:EventType::MouseUp button:1]; }
- (void)otherMouseDown:(NSEvent*)e { [self mouse:e type:EventType::MouseDown button:2]; }
- (void)otherMouseUp:(NSEvent*)e { [self mouse:e type:EventType::MouseUp button:2]; }
- (void)mouseMoved:(NSEvent*)e { [self mouse:e type:EventType::MouseMove button:0]; }
- (void)mouseDragged:(NSEvent*)e { [self mouse:e type:EventType::MouseMove button:0]; }
- (void)rightMouseDragged:(NSEvent*)e { [self mouse:e type:EventType::MouseMove button:1]; }
- (void)otherMouseDragged:(NSEvent*)e { [self mouse:e type:EventType::MouseMove button:2]; }
- (void)scrollWheel:(NSEvent*)ev {
    NSPoint p = [self convertPoint:ev.locationInWindow fromView:nil];
    Event e; e.type = EventType::MouseWheel; e.x = float(p.x); e.y = float(p.y);
    float k = ev.hasPreciseScrollingDeltas ? 0.1f : 1.0f;
    e.wheelX = float(ev.scrollingDeltaX) * k; e.wheelY = float(ev.scrollingDeltaY) * k;
    e.mods = modsFrom(ev.modifierFlags);
    detail::dispatch(e);
}
- (void)magnifyWithEvent:(NSEvent*)ev { // trackpad pinch -> wheel zoom
    NSPoint p = [self convertPoint:ev.locationInWindow fromView:nil];
    Event e; e.type = EventType::MouseWheel; e.x = float(p.x); e.y = float(p.y); e.wheelY = float(ev.magnification) * 10.0f;
    detail::dispatch(e);
}
- (void)keyDown:(NSEvent*)ev {
    Event e; e.type = EventType::KeyDown; e.key = mapKeyCode(ev.keyCode); e.mods = modsFrom(ev.modifierFlags); e.repeat = ev.isARepeat;
    detail::dispatch(e);
    if (ev.modifierFlags & NSEventModifierFlagCommand) return;
    NSString* chars = ev.characters;
    for (NSUInteger i = 0; i < chars.length; ++i) {
        unichar c = [chars characterAtIndex:i];
        if (c < 32 || c == 127 || (c >= 0xF700 && c <= 0xF8FF)) continue; // control / function keys
        Event ce; ce.type = EventType::Char; ce.codepoint = c; detail::dispatch(ce);
    }
}
- (void)keyUp:(NSEvent*)ev {
    Event e; e.type = EventType::KeyUp; e.key = mapKeyCode(ev.keyCode); e.mods = modsFrom(ev.modifierFlags);
    detail::dispatch(e);
}
- (void)flagsChanged:(NSEvent*)ev {
    Key k = mapKeyCode(ev.keyCode);
    if (k == Key::Unknown) return;
    NSEventModifierFlags f = ev.modifierFlags;
    bool down = false;
    switch (k) {
        case Key::LeftShift: case Key::RightShift: down = f & NSEventModifierFlagShift; break;
        case Key::LeftCtrl: case Key::RightCtrl: down = f & NSEventModifierFlagControl; break;
        case Key::LeftAlt: case Key::RightAlt: down = f & NSEventModifierFlagOption; break;
        case Key::LeftSuper: case Key::RightSuper: down = f & NSEventModifierFlagCommand; break;
        default: return;
    }
    Event e; e.type = down ? EventType::KeyDown : EventType::KeyUp; e.key = k; e.mods = modsFrom(f);
    detail::dispatch(e);
}
@end

@interface AiverseAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(strong) AiverseView* view;
@property(strong) NSTimer* timer;
@property(strong) id benchmarkActivity;
@end

@implementation AiverseAppDelegate
- (void)applicationDidFinishLaunching:(NSNotification*)n {
    auto& S = state();
    if (S.cb.configure) S.cb.configure(S.cfg);   // game data: window size and mode (content root is known: run() set it)
    const AppConfig& cfg = S.cfg;
    NSRect frame = NSMakeRect(0, 0, cfg.width, cfg.height);
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;
    if (cfg.resizable || cfg.windowMode == AppConfig::WindowMode::Fullscreen) style |= NSWindowStyleMaskResizable;   // AppKit fullscreen needs a resizable window
    Class windowClass = backgroundRun() ? [AiverseBackgroundWindow class] : [NSWindow class];
    g_window = [[windowClass alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];
    // game.json "window": minimum size, aspect lock, whether the green button / Ctrl+Cmd+F go fullscreen
    if (cfg.minWidth > 0 || cfg.minHeight > 0) g_window.contentMinSize = NSMakeSize(MAX(cfg.minWidth, 1), MAX(cfg.minHeight, 1));
    if (cfg.keepAspect && cfg.resizable) g_window.contentAspectRatio = NSMakeSize(cfg.width, cfg.height);
    const bool fullscreenAllowed = cfg.allowFullscreen || cfg.windowMode == AppConfig::WindowMode::Fullscreen;
    g_window.collectionBehavior = fullscreenAllowed ? NSWindowCollectionBehaviorFullScreenPrimary : NSWindowCollectionBehaviorFullScreenNone;
    g_window.title = [NSString stringWithUTF8String:S.cfg.title.c_str()];
    g_window.delegate = self;
    g_window.releasedWhenClosed = NO; // we keep using it until terminate (no ARC here)
    g_window.acceptsMouseMovedEvents = YES;
    // shown until the first frame is presented (games: the splash background, see AppConfig::clearColor)
    g_window.backgroundColor = [NSColor colorWithSRGBRed:S.cfg.clearColor[0] green:S.cfg.clearColor[1] blue:S.cfg.clearColor[2] alpha:1];
    self.view = [[AiverseView alloc] initWithFrame:frame];
    g_window.contentView = self.view;
    if (backgroundRun()) [g_window setFrameOrigin:offscreenOrigin(g_window.frame.size)];
    else [g_window center];
    updateSizes(self.view);
    g_device = gfx::createMetalDevice((__bridge void*)self.view.layer);
    if (S.cb.init) S.cb.init(*g_device);   // before the window becomes key: no events reach an uninitialised app
    if (backgroundRun()) {
        // the asked size, behind everything, off every screen; window modes (maximized / fullscreen) are not applied
        [g_window orderBack:nil];
        [g_window makeFirstResponder:self.view];
    } else if (!takesFocus()) {
        // no focus: visible in front at the asked size, the app stays inactive and the window is not key
        [g_window orderFrontRegardless];
        [g_window makeFirstResponder:self.view];
        if (NSApp.isActive) [NSApp deactivate];   // `open` (Launch Services) may have activated us at launch
    } else {
        if (cfg.windowMode == AppConfig::WindowMode::Maximized && cfg.resizable && g_window.screen)
            [g_window setFrame:g_window.screen.visibleFrame display:NO];   // "maximized": the whole visible screen, still a window
        [g_window makeKeyAndOrderFront:nil];
        [g_window makeFirstResponder:self.view];
        [NSApp activateIgnoringOtherApps:YES];
        if (cfg.windowMode == AppConfig::WindowMode::Fullscreen) [g_window toggleFullScreen:nil];   // native fullscreen (own Space)
    }
    updateSizes(self.view);
    g_last = std::chrono::steady_clock::now();
    const char* benchmark=std::getenv("AIVERSE_BENCH_UNCAPPED");
    const bool uncapped=benchmark&&std::strcmp(benchmark,"1")==0;
    if(uncapped){
        ((CAMetalLayer*)self.view.layer).displaySyncEnabled=NO;
        self.benchmarkActivity=[[NSProcessInfo processInfo] beginActivityWithOptions:NSActivityUserInitiated|NSActivityLatencyCritical reason:@"AIVERSE render benchmark"];
    }
    // NSTimer schedules opportunities to render; the display/GPU can still limit FPS.
    // A configurable cadence makes frame pacing regressions reproducible.
    double timerHz = 120.0;
    if (const char* rate = std::getenv("AIVERSE_MAC_FRAME_HZ"); rate && *rate) {
        char* end = nullptr;
        const double requested = std::strtod(rate, &end);
        if (end != rate && *end == '\0' && std::isfinite(requested) && requested >= 15.0 && requested <= 240.0)
            timerHz = requested;
    }
    if (std::getenv("AIVERSE_FRAME_TRACE"))
        std::fprintf(stderr, "[mac-frame] timer=%.1f Hz, uncapped=%d, displaySync=%d (not an FPS guarantee)\n",
                     uncapped ? 1000.0 : timerHz, int(uncapped), int(!uncapped));
    self.timer = [NSTimer timerWithTimeInterval:uncapped?0.001:1.0/timerHz target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
}
- (void)tick {
    auto& S = state();
    if (S.quit || !g_window) { [self.timer invalidate]; [NSApp terminate:nil]; return; }
    if (S.fbW <= 0 || S.fbH <= 0 || g_window.isMiniaturized || !g_window.visible) return;
    @autoreleasepool {
        // AIVERSE_SCREENSHOT / AIVERSE_EXIT_AFTER_FRAMES (same hooks as Linux/Win32): fixed 1/60 s steps,
        // capture frame N through the device, write it and quit once the GPU delivered it.
        static const detail::CaptureRequest capture = detail::captureRequestFromEnv();
        static long frameNo = 0;
        static bool armed = false;
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - g_last).count();
        if (dt > aiverse::platform::detail::FrameClock::kMaxDt) dt = aiverse::platform::detail::FrameClock::kMaxDt; // after sleep/background
        const bool traceFrame = std::getenv("AIVERSE_FRAME_TRACE") != nullptr;
        const auto frameStart = std::chrono::steady_clock::now();
        aiverse::pulse::timed(aiverse::pulse::Phase::Content, [&] { aiverse::platform::pollContent(); }); // pack chunk downloads
        aiverse::pulse::timed(aiverse::pulse::Phase::Plugins, [&] { aiverse::platform::detail::pluginFrame(); }); // plugin replies and events
        const auto afterEvents = std::chrono::steady_clock::now();
        if (capture.active()) dt = 1.0 / 60.0;
        g_last = now;
        if (capture.active() && !armed && ++frameNo >= capture.frames) {
            armed = true;
            std::string path = capture.path;
            g_device->captureNextFrame([path](int w, int h, std::vector<uint8_t> px) {
                if (!path.empty() && w > 0 && !px.empty()) {
                    std::vector<uint8_t> flipped(px.size()); // capture is top-down, writePPM wants bottom-up
                    size_t row = size_t(w) * 4;
                    for (int y = 0; y < h; ++y) std::memcpy(&flipped[size_t(h - 1 - y) * row], &px[size_t(y) * row], row);
                    detail::writePPM(path, w, h, flipped.data());
                }
                state().quit = true;
            });
        }
        const auto beforeBegin = std::chrono::steady_clock::now();
        aiverse::pulse::timed(aiverse::pulse::Phase::Begin, [&] { g_device->beginFrame(S.fbW, S.fbH); });
        const auto afterBegin = std::chrono::steady_clock::now();
        if (S.cb.frame) S.cb.frame(*g_device, dt);
        const auto afterCallback = std::chrono::steady_clock::now();
        aiverse::pulse::timed(aiverse::pulse::Phase::End, [&] { g_device->endFrame(); });
        if (S.cb.afterFrame) S.cb.afterFrame(*g_device);
        const auto afterEnd = std::chrono::steady_clock::now();
        if (traceFrame) {
            // Report once per 120 frames, not on every frame (console I/O
            // would otherwise distort the very timings being measured).
            static unsigned samples = 0;
            static double totals[5] = {};
            const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b-a).count(); };
            totals[0] += ms(frameStart, afterEvents);
            totals[1] += ms(afterEvents, beforeBegin);
            totals[2] += ms(beforeBegin, afterBegin);
            totals[3] += ms(afterBegin, afterCallback);
            totals[4] += ms(afterCallback, afterEnd);
            if (++samples == 120) {
                std::fprintf(stderr,
                    "[mac-frame] avg/120 events=%.3f ms prep=%.3f ms begin=%.3f ms editor=%.3f ms end=%.3f ms gpu=%.3f ms\n",
                    totals[0]/samples, totals[1]/samples, totals[2]/samples,
                    totals[3]/samples, totals[4]/samples, g_device->gpuFrameMs());
                samples = 0;
                for (double& v : totals) v = 0;
            }
        }
    }
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { return YES; }
// Documents from Finder (double-click, Open With, a drop on the Dock icon) and `open -a App file`:
// at launch they arrive before applicationDidFinishLaunching, so they are queued and delivered as
// EventType::OpenFile after init (PlatformCommon pluginFrame).
- (void)application:(NSApplication*)app openURLs:(NSArray<NSURL*>*)urls {
    for (NSURL* u in urls)
        if (u.isFileURL && u.path) detail::requestOpenFile(u.path.UTF8String);
    if (g_window && takesFocus()) [NSApp activateIgnoringOtherApps:YES];
}
- (BOOL)windowShouldClose:(NSWindow*)w {
    Event e; e.type = EventType::QuitRequested; detail::dispatch(e);
    return YES;
}
- (void)windowWillClose:(NSNotification*)n {
    // Stop rendering before the layer goes away; terminate follows (last window closed).
    [self.timer invalidate];
    state().quit = true;
}
// Fullscreen on notched MacBooks: the menu-bar strip around the camera is not usable.
static void updateMacSafeArea() {
    NSEdgeInsets in = g_window.contentView.safeAreaInsets;
    detail::setSafeArea({float(in.left), float(in.top), float(in.right), float(in.bottom)});
}
- (void)windowDidEnterFullScreen:(NSNotification*)n { state().fullscreen = true; updateMacSafeArea(); }
- (void)windowDidExitFullScreen:(NSNotification*)n { state().fullscreen = false; updateMacSafeArea(); }
- (void)windowDidBecomeKey:(NSNotification*)n { Event e; e.type = EventType::FocusGained; detail::dispatch(e); }
- (void)windowDidResignKey:(NSNotification*)n { setPointerLock(false); Event e; e.type = EventType::FocusLost; detail::dispatch(e); }
- (void)applicationWillTerminate:(NSNotification*)n {
    if(self.benchmarkActivity){[[NSProcessInfo processInfo] endActivity:self.benchmarkActivity];self.benchmarkActivity=nil;}
    [self.timer invalidate];
    static bool done = false; // terminate may arrive twice (window close + menu)
    if (done) return;
    done = true;
    setPointerLock(false);
    if (state().cb.shutdown) state().cb.shutdown();
    g_device.reset();
}
@end

namespace aiverse::platform {
bool setCursorImage(const uint8_t* pixels, int w, int h, int x, int y) {
    if (!g_window) return false;
    NSCursor* next = nil;
    if (pixels) {
        if (w < 1 || h < 1 || w > 256 || h > 256 || x < 0 || y < 0 || x >= w || y >= h) return false;
        NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:w pixelsHigh:h
            bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
            bitmapFormat:NSBitmapFormatAlphaNonpremultiplied bytesPerRow:4*w bitsPerPixel:32];
        if (!rep.bitmapData) return false;
        std::memcpy(rep.bitmapData, pixels, size_t(w)*h*4);
        NSImage* image = [[NSImage alloc] initWithSize:NSMakeSize(w,h)];
        [image addRepresentation:rep];
        next = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(x,y)];
    }
    g_gameCursor = next;
    [g_window invalidateCursorRectsForView:g_window.contentView];
    [(next ?: [NSCursor arrowCursor]) set];
    return true;
}
bool pointerLocked() { return g_pointerLocked; }
bool setPointerLock(bool enabled) {
    if (enabled == g_pointerLocked) return true;
    if (CGAssociateMouseAndMouseCursorPosition(!enabled) != kCGErrorSuccess) return false;
    if (enabled) [NSCursor hide]; else [NSCursor unhide];
    g_pointerLocked = enabled; return true;
}


namespace detail {
void applyFullscreen(bool on) {
    if (!g_window || backgroundRun()) return;   // a background run never takes a Space (no-focus: only when the person asks, F11 / green button)
    bool now = (g_window.styleMask & NSWindowStyleMaskFullScreen) != 0;
    if (on != now) [g_window toggleFullScreen:nil]; // native Spaces fullscreen; delegate updates state
}
} // namespace detail

const char* name() { return "macos"; }
void setTitle(const std::string& t) { if (g_window) g_window.title = [NSString stringWithUTF8String:t.c_str()]; }
std::string clipboardText() {
    NSString* s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    return s ? std::string(s.UTF8String) : std::string();
}
bool openUrl(const std::string& url) {
    if (!detail::urlAllowed(url)) return false;
    NSURL* u = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
    return u && [[NSWorkspace sharedWorkspace] openURL:u];
}
void setClipboardText(const std::string& s) {
    NSPasteboard* pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    [pb setString:[NSString stringWithUTF8String:s.c_str()] forType:NSPasteboardTypeString];
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
bool setClipboardPng(const std::vector<uint8_t>& png) {
    if (png.empty() || png.size()>32u*1024u*1024u) return false;
    NSData* data=[NSData dataWithBytes:png.data() length:png.size()];
    NSPasteboard* pb=[NSPasteboard generalPasteboard];
    [pb clearContents];
    return [pb setData:data forType:NSPasteboardTypePNG];
}
#endif

int run(const AppConfig& cfg, AppCallbacks cb) {
    auto& S = state();
    S.cfg = cfg; S.cb = std::move(cb);
    @autoreleasepool {
        // content: env override -> app bundle Resources/content -> ./content
        NSString* res = [[NSBundle mainBundle] resourcePath];
        NSString* bundled = [res stringByAppendingPathComponent:@"content"];
        if (const char* env = getenv("AIVERSE_CONTENT")) S.contentRoot = env;
        else if ([[NSFileManager defaultManager] fileExistsAtPath:bundled]) S.contentRoot = bundled.UTF8String;
        else S.contentRoot = "content";
        NSArray* dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
        if (dirs.count) S.userDir = std::string([dirs[0] UTF8String]) + "/" + cfg.title;

        // argv is the app's own business (aiverseMain parses it): AppKit must not turn bare arguments into
        // openURLs requests as well
        [[NSUserDefaults standardUserDefaults] registerDefaults:@{@"NSTreatUnknownArgumentsAsOpen": @"NO"}];
        [NSApplication sharedApplication];
        // no-focus / background run: no Dock icon, no menu bar, never activates itself
        [NSApp setActivationPolicy:takesFocus() ? NSApplicationActivationPolicyRegular : NSApplicationActivationPolicyAccessory];
        // Minimal menu so Cmd+Q works.
        NSMenu* bar = [NSMenu new];
        NSMenuItem* appItem = [NSMenuItem new];
        [bar addItem:appItem];
        NSMenu* appMenu = [NSMenu new];
        [appMenu addItem:[[NSMenuItem alloc] initWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"]];
        appItem.submenu = appMenu;
        NSApp.mainMenu = bar;
        AiverseAppDelegate* del = [AiverseAppDelegate new];
        g_delegate = del;
        NSApp.delegate = del;
        [NSApp run];
    }
    return 0;
}

} // namespace aiverse::platform

int main(int argc, char** argv) { return aiverseMain(argc, argv); }
