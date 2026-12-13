// Platform layer: window/surface, main loop, input, file access.
// One implementation per OS lives next to this file; the game/editor only sees this API.
//
// Entry point: the application defines   int aiverseMain(int argc, char** argv);
// and calls platform::run() from it. Each platform provides the real main()/android_main/WinMain.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace aiverse::gfx { class Device; }

namespace aiverse::platform {

enum class Key : uint16_t {
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Escape, Enter, Tab, Backspace, Delete, Insert, Space,
    Left, Right, Up, Down, Home, End, PageUp, PageDown,
    LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt, LeftSuper, RightSuper,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Minus, Equal, LeftBracket, RightBracket, Semicolon, Apostrophe, Comma, Period, Slash, Backslash, GraveAccent,
    Count
};

enum Mod : uint8_t { kModShift = 1, kModCtrl = 2, kModAlt = 4, kModSuper = 8 };

enum class EventType : uint8_t {
    MouseDown, MouseUp, MouseMove, MouseWheel,
    KeyDown, KeyUp, Char,
    TouchBegin, TouchMove, TouchEnd, TouchCancel,
    Resized, FocusGained, FocusLost, QuitRequested,
    TextInputEnded,   // the user closed the on-screen keyboard (Done, Back, hide key): blur the field
    KeyboardChanged,  // on-screen keyboard shown/hidden/resized: see softKeyboardHeight()
    OpenFile,         // the OS asks the app to open a document (double-click, Open With, Dock drop): Event::path
};

struct Event {
    EventType type{};
    float x = 0, y = 0;          // logical points, origin top-left
    float wheelX = 0, wheelY = 0;
    float deltaX = 0, deltaY = 0; // relative mouse motion when pointerLocked()
    int button = 0;              // 0 left, 1 right, 2 middle
    Key key = Key::Unknown;
    uint32_t codepoint = 0;      // Char
    int64_t touchId = 0;
    uint8_t mods = 0;
    bool repeat = false;
    std::string path;            // OpenFile: absolute path (UTF-8); delivered after init, between frames
};

struct AppConfig {
    std::string title = "AIVERSE";
    int width = 1280, height = 720;  // logical size of the initial window (desktop)
    bool highDpi = true;
    float clearColor[3] = {0.08f, 0.09f, 0.11f};  // window background until the first frame (Windows, macOS)
    // "landscape" | "portrait" | "any". Locks the screen when the web build goes fullscreen; native
    // mobile apps get it from game.json through aiversebuild (Info.plist / AndroidManifest).
    std::string orientation = "landscape";
    // Desktop window (macOS, Windows, Linux; mobile and web ignore these). Games set them from
    // game.json "window" (engine/platform/WindowSettings.h) in AppCallbacks::configure.
    enum class WindowMode { Windowed, Maximized, Fullscreen };
    WindowMode windowMode = WindowMode::Windowed; // Fullscreen: macOS native (Spaces), Windows / Linux borderless over the monitor
    bool resizable = true;          // false: fixed size (no resize border, no maximize / zoom)
    int minWidth = 0, minHeight = 0; // logical points; 0 = no limit
    bool keepAspect = false;        // resizing keeps width : height of the initial size
    bool allowFullscreen = true;    // F11, Alt+Enter (Windows) and the green button (macOS) switch fullscreen
    // RHI backend on Windows, Linux, Android: "" / "gl" or "vulkan" (GraphicsSettings.h; AIVERSE_GFX wins).
    std::string graphics;
};

struct AppCallbacks {
    std::function<void(gfx::Device&)> init;          // device ready (after window creation)
    std::function<void(gfx::Device&, double dt)> frame;  // called inside the platform-owned beginFrame/endFrame pair
    // Optional device-owner completion hook after endFrame submits work,
    // outside an RHI frame and any render encoder. Suitable for fence
    // collection / resource retirement; never schedules gameplay updates.
    std::function<void(gfx::Device&)> afterFrame;
    std::function<void(const Event&)> event;
    std::function<void()> shutdown;
    // Optional: called by run() once the content root is known (readContentFile works) and before the
    // window is created, to adjust the window from game data (size, mode). Desktop platforms only.
    std::function<void(AppConfig&)> configure;
};

// Runs the main loop. Returns the exit code (on iOS/web it may never return).
int run(const AppConfig& cfg, AppCallbacks cb);

// --- queries valid while running ---
float windowWidth();      // logical points
float windowHeight();
int framebufferWidth();   // pixels
int framebufferHeight();
float dpiScale();         // framebuffer pixels per logical point
bool isTouchDevice();
// Desktop mouse-look input; web requests must originate from a user gesture. Mobile returns false.
bool setPointerLock(bool enabled);
bool pointerLocked();
// Top-down straight RGBA8. Passing nullptr restores the window's default cursor.
bool setCursorImage(const uint8_t* rgba, int width, int height, int hotX, int hotY);
const char* name();       // "macos", "ios", "android", "web", "windows", "linux"
void requestQuit();        // Android's Back button arrives as Key::Escape; quit from your own menu
void setTitle(const std::string& title);
// Render resolution at run time, relative to this device's default (1 = default: 720 lines, 540 on a weak mobile
// GPU; 0.5 .. 1). Fewer pixels to shade; the display scales the frame up, UI and touch keep logical points.
// Applied between frames, a Resized event follows. Android only (window buffers / Vulkan swapchain); false
// elsewhere and when AIVERSE_RENDER_SCALE fixes the scale. Used by render::QualityGovernor's resolution steps.
bool setRenderScaleFactor(float factor);
float renderScaleFactor();

// --- screen ---
// Parts of the window covered by hardware or system UI: notch / Dynamic Island, rounded corners,
// home indicator, display cutouts, system bars. Logical points from each edge; 0 on desktop.
// Keep buttons and text inside, let backgrounds extend under them. Changes arrive as Resized.
struct Insets { float left = 0, top = 0, right = 0, bottom = 0; };
Insets safeAreaInsets();
// Desktop: borderless fullscreen window. Web: browser fullscreen + orientation lock (call it from
// an input event handler — browsers require a user gesture). Mobile apps are always fullscreen.
// The user can leave fullscreen on their own (Esc in a browser): isFullscreen() follows that.
// Built-in toggles: F11 (Windows, Linux, web), Alt+Enter (Windows), the green button (macOS).
void setFullscreen(bool on);
bool isFullscreen();

// --- text input / on-screen keyboard ---
// Call startTextInput when a text field gets focus and stopTextInput when it loses it. Phones and
// tablets (iOS, Android, mobile browsers) show the on-screen keyboard; on desktops it is a no-op,
// the physical keyboard already sends KeyDown/Char. Typed text arrives as Char events in any
// language (after IME composition), Backspace and Enter as KeyDown + KeyUp.
// `area` is the focused field in logical points; it keeps the field where the user expects it
// (web places its hidden input there, so the browser doesn't scroll or zoom).
// Web: call it while handling the touch/mouse event that focused the field — mobile browsers open
// the keyboard only inside a user gesture.
struct TextInputArea { float x = 0, y = 0, w = 0, h = 0; };
void startTextInput(const TextInputArea& area = {});
void stopTextInput();
bool textInputActive();
// Height of the bottom part of the window covered by the on-screen keyboard, in logical points
// (0 when hidden or on desktop). Move the focused field above it. Changes: EventType::KeyboardChanged.
float softKeyboardHeight();

// --- files ---
// Content (rules, maps, textures) shipped with the app: bundle Resources on Apple, APK assets on
// Android, preloaded virtual FS on web, folder next to the executable elsewhere.
std::string contentRoot();
bool readContentFile(const std::string& relativePath, std::string& out);
// Folder with the engine's assets (the repository's engine/assets or a package's content/engine). Content
// paths "engine/x" that the content root does not hold resolve to <dir>/x, so the engine's own art (the
// default loading screen, fonts, UI) is found when a client runs straight on a project folder.
void setEngineAssetsDir(const std::string& dir);
const std::string& engineAssetsDir();
// Resource packs: `<content>/content.rpak` is mounted automatically; files in packs win over
// loose files. mountPack adds another pack on top (patch, DLC); path is relative to the content
// root or absolute. Returns false (and logs why) if the pack can't be opened.
bool mountPack(const std::string& path);
// Content hash of the mounted packs (0 when running from loose files) — identifies the data set.
uint64_t contentPacksHash();
// Content overlay (player mods, engine/mods/Mods.h, docs/mods.md): readContentFile asks it first. It returns true
// with the bytes when it provides `rel` (a mod's file, or the game's file with mod patches applied); `base` reads the
// game's own content. In a protected build a file of the game's encrypted pack never reaches the overlay: mods can add
// files there, never replace or patch the game's own. Pass {} to remove it. Set before content is loaded.
using ContentBaseReader = std::function<bool(const std::string& rel, std::string& out)>;
using ContentOverlay = std::function<bool(const std::string& rel, const ContentBaseReader& base, std::string& out)>;
void setContentOverlay(ContentOverlay overlay);
bool hasContentOverlay();

// Split builds (aiversebuild --split): content not shipped with the app lives in pack chunks that are
// downloaded on demand from the sources in game.json `packaging.sources` (mirrors tried in order),
// sources set here, or $AIVERSE_CONTENT_SOURCES (';'-separated). Chunks are verified (SHA-256) and
// cached in userDataDir()/content-cache. readContentFile on a file that isn't downloaded yet
// returns false and queues its chunk; a loading screen polls contentProgress() until it's ready.
enum class ContentState { Missing, Ready, NotDownloaded };
ContentState contentState(const std::string& relativePath);
void requestContent(const std::vector<std::string>& relativePaths);   // chunks holding these files
void requestAllContent();
struct ContentProgress {
    size_t chunks = 0, ready = 0, active = 0, failed = 0;
    uint64_t bytesTotal = 0, bytesReady = 0;   // over requested and ready chunks
    bool busy = false;
    std::string error;                         // last failure (after all sources were tried)
};
ContentProgress contentProgress();             // also drives downloads
void pollContent();                            // drives downloads; called once per frame by the platform loop
void setContentSources(const std::vector<std::string>& urls);
// Protected build (aiversebuild --protect / game.json "protection", docs/protected-build.md): whether the
// mounted content is encrypted, whether its key comes from a key server, and why activation failed.
// A game shows `error` to the player instead of a generic "content missing" message.
struct ProtectionStatus {
    bool encrypted = false;   // the mounted content.rpak is encrypted
    bool online = false;      // key source "server" (activation on first run)
    bool unlocked = false;    // a key is available for the content
    std::string error;        // activation failure, empty otherwise
};
ProtectionStatus protectionStatus();
// Writable per-user directory (settings, saved replays).
std::string userDataDir();
// Makes recent writes to userDataDir() durable. Native platforms write through (no-op); the web
// keeps the folder in IndexedDB and also syncs by itself every few seconds and when the page hides.
void syncUserData();
// Text clipboard (copy/paste). Web: setClipboardText writes the system clipboard; reading the
// system clipboard silently is not allowed by browsers, so clipboardText() returns what the user
// pasted last (Ctrl/Cmd+V is delivered after the browser handed over the pasted text).
std::string clipboardText();
void setClipboardText(const std::string& s);
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
// Development image clipboard. PNG is encoded by the caller; unsupported
// hosts return false without replacing existing clipboard content.
#if defined(__APPLE__) || defined(_WIN32) || defined(__ANDROID__)
bool setClipboardPng(const std::vector<uint8_t>& png);
#else
inline bool setClipboardPng(const std::vector<uint8_t>&) { return false; }
#endif
#endif
// Opens an http(s) / mailto link in the system browser / mail app (terms of use, privacy policy, store pages).
// Other schemes are refused (false). Web: a new tab (call it from a click handler or the popup blocker may stop it).
bool openUrl(const std::string& url);
namespace detail { bool urlAllowed(const std::string& url); }

// --- hosted view ---
// A game view hosted inside another app's window (the editor's Game window runs the game client in
// an offscreen target). While set, the window / framebuffer size, scale, touch, safe area and content
// root queries answer for the hosted view; requestQuit / fullscreen are recorded instead of applied.
// The host sets it around every call into the hosted code and clears it afterwards.
struct HostedView {
    float width = 0, height = 0;   // logical points
    int fbWidth = 0, fbHeight = 0; // pixels of the target
    float scale = 1;               // fbWidth / width
    bool touch = false;
    Insets safe;
    std::string contentRoot;       // "" = the app's own
    std::string engineAssets;      // "engine/x" content paths also resolve to <engineAssets>/x
    bool quitRequested = false;    // set by requestQuit()
};
void setHostedView(HostedView* view);   // nullptr: back to the real window
HostedView* hostedView();

} // namespace aiverse::platform

int aiverseMain(int argc, char** argv);
