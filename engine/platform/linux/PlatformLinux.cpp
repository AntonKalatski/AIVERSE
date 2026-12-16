// Linux: X11 window + EGL + OpenGL ES 3, or Vulkan on request (GraphicsSettings.h). Used for development and CI
// (works under Xvfb with Mesa: llvmpipe for GL, lavapipe for Vulkan).
// Debug hooks (env):  AIVERSE_SCREENSHOT=out.ppm  AIVERSE_EXIT_AFTER_FRAMES=N  -> capture frame N and exit.
#include "LinuxKey.h"
#include "../PlatformCommon.h"
#include "../../pulse/PlatformTiming.h"
#include "../GraphicsSettings.h"
#include "../WindowPresence.h"
#include "../../gfx/Gfx.h"
#if defined(AIVERSE_WITH_VULKAN)
#include "../../gfx/vulkan/Vulkan.h"
#endif

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#if defined(AIVERSE_WITH_XCURSOR)
#include <X11/Xcursor/Xcursor.h>
#endif
#include <vector>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <algorithm>
#include <memory>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace aiverse::platform {
using detail::state;

namespace {
Display* g_dpy = nullptr;
Window g_win = 0;
bool g_pointerLocked = false;
Atom g_wmDelete = 0;

uint8_t mods(unsigned s) {
    uint8_t m = 0;
    if (s & ShiftMask) m |= kModShift;
    if (s & ControlMask) m |= kModCtrl;
    if (s & Mod1Mask) m |= kModAlt;
    if (s & Mod4Mask) m |= kModSuper;
    return m;
}


void saveScreenshot(const std::string& path, int w, int h) {
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (!detail::writePPM(path, w, h, px.data())) std::fprintf(stderr, "screenshot: cannot write %s\n", path.c_str());
}
} // namespace

const char* name() { return "linux"; }
void setTitle(const std::string& t) { if (g_dpy && g_win) XStoreName(g_dpy, g_win, t.c_str()); }

namespace detail {
// EWMH: ask the window manager to toggle _NET_WM_STATE_FULLSCREEN (works on every modern WM).
void applyFullscreen(bool on) {
    if (!g_dpy || !g_win) return;
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = g_win;
    ev.xclient.message_type = XInternAtom(g_dpy, "_NET_WM_STATE", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = on ? 1 : 0; // _NET_WM_STATE_ADD / _REMOVE
    ev.xclient.data.l[1] = long(XInternAtom(g_dpy, "_NET_WM_STATE_FULLSCREEN", False));
    ev.xclient.data.l[2] = 1;          // source: application
    XSendEvent(g_dpy, DefaultRootWindow(g_dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(g_dpy);
    state().fullscreen = on;
}
} // namespace detail

// EWMH maximize (both axes) — after the window is mapped.
static void sendMaximize() {
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = g_win;
    ev.xclient.message_type = XInternAtom(g_dpy, "_NET_WM_STATE", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 1;   // _NET_WM_STATE_ADD
    ev.xclient.data.l[1] = long(XInternAtom(g_dpy, "_NET_WM_STATE_MAXIMIZED_VERT", False));
    ev.xclient.data.l[2] = long(XInternAtom(g_dpy, "_NET_WM_STATE_MAXIMIZED_HORZ", False));
    ev.xclient.data.l[3] = 1;   // source: application
    XSendEvent(g_dpy, DefaultRootWindow(g_dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(g_dpy);
}

// Size hints for the window manager: fixed size (min = max), minimum size, aspect lock.
static void applySizeHints(const AppConfig& c) {
    XSizeHints* h = XAllocSizeHints();
    if (!h) return;
    if (!c.resizable) {
        h->flags |= PMinSize | PMaxSize;
        h->min_width = h->max_width = c.width;
        h->min_height = h->max_height = c.height;
    } else if (c.minWidth > 0 || c.minHeight > 0) {
        h->flags |= PMinSize;
        h->min_width = std::max(1, c.minWidth);
        h->min_height = std::max(1, c.minHeight);
    }
    if (c.keepAspect && c.resizable) {
        h->flags |= PAspect;
        h->min_aspect.x = h->max_aspect.x = c.width;
        h->min_aspect.y = h->max_aspect.y = c.height;
    }
    if (h->flags) XSetWMNormalHints(g_dpy, g_win, h);
    XFree(h);
}

int run(const AppConfig& cfgIn, AppCallbacks cb) {
    auto& S = state();
    S.cfg = cfgIn; S.cb = std::move(cb);
    const AppConfig& cfg = S.cfg;   // configure (below) may change it
    if (const char* c = std::getenv("AIVERSE_CONTENT")) S.contentRoot = c;
    else {
        char exe[4096] = {};
        ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
        std::string dir = n > 0 ? std::string(exe, size_t(n)) : std::string();
        dir = dir.substr(0, dir.find_last_of('/'));
        S.contentRoot = access((dir + "/content").c_str(), F_OK) == 0 ? dir + "/content" : "content";
    }
    if (const char* h = std::getenv("HOME")) S.userDir = std::string(h) + "/.local/share/aiverse";
    // AIVERSE_TOUCH_EMULATE=1 (tests): the left button is a finger (TouchBegin / Move / End, no hover) on a touch device,
    // so the mobile input paths can be driven by XTEST on a desktop / Xvfb
    // With Ctrl held at the press, the left button is two fingers (pinch, as the iOS Simulator's Option key): finger 1
    // at the pointer, finger 2 mirrored around the window centre.
    const char* touchEnv = std::getenv("AIVERSE_TOUCH_EMULATE");
    const bool touchEmu = touchEnv && touchEnv[0] == '1';
    bool touchPinch = false;
    auto pinchTwin = [&](float x, float y, Event& t) { t.touchId = 2; t.x = S.winW - x; t.y = S.winH - y; };
    if (touchEmu) S.touch = true;
    if (S.cb.configure) S.cb.configure(S.cfg);   // game data: window size and mode

    g_dpy = XOpenDisplay(nullptr);
    if (!g_dpy) { std::fprintf(stderr, "cannot open X display\n"); return 1; }
    int scr = DefaultScreen(g_dpy);
    XSetWindowAttributes swa{};
    swa.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | StructureNotifyMask | FocusChangeMask;
    g_win = XCreateWindow(g_dpy, RootWindow(g_dpy, scr), 0, 0, unsigned(cfg.width), unsigned(cfg.height), 0,
                          CopyFromParent, InputOutput, CopyFromParent, CWEventMask, &swa);
    XStoreName(g_dpy, g_win, cfg.title.c_str());
    g_wmDelete = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(g_dpy, g_win, &g_wmDelete, 1);
    applySizeHints(cfg);
    // AIVERSE_NO_FOCUS / AIVERSE_BACKGROUND (WindowPresence.h): agent and test runs map the window without focus.
    // EWMH _NET_WM_USER_TIME 0 asks the window manager not to focus it on map; background windows also refuse
    // keyboard focus (WM_HINTS input = False). Window modes are not applied: they would cover the screen.
    const WindowPresence presence = windowPresenceFromEnv();
    if (!windowTakesFocus(presence)) {
        const long zero = 0;
        XChangeProperty(g_dpy, g_win, XInternAtom(g_dpy, "_NET_WM_USER_TIME", False), XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&zero), 1);
        if (presence == WindowPresence::Background) {
            XWMHints hints{};
            hints.flags = InputHint;
            hints.input = False;
            XSetWMHints(g_dpy, g_win, &hints);
        }
    }
    XMapWindow(g_dpy, g_win);
    if (windowTakesFocus(presence)) {
        if (cfg.windowMode == AppConfig::WindowMode::Maximized) sendMaximize();
        else if (cfg.windowMode == AppConfig::WindowMode::Fullscreen) detail::applyFullscreen(true);
    }
    XIM xim = XOpenIM(g_dpy, nullptr, nullptr, nullptr);
    XIC xic = xim ? XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, g_win, nullptr) : nullptr;

    S.winW = float(cfg.width); S.winH = float(cfg.height);
    S.fbW = cfg.width; S.fbH = cfg.height; S.scale = 1.0f;

    std::unique_ptr<gfx::Device> device;
#if defined(AIVERSE_WITH_VULKAN)
    if (wantVulkan(cfg)) {   // GraphicsSettings.h; GL when the machine has no Vulkan
        gfx::VulkanWindow vw;
        vw.kind = gfx::VulkanWindow::Kind::Xlib;
        vw.display = g_dpy;
        vw.window = uint64_t(g_win);
        std::string err;
        device = gfx::createVulkanDevice(vw, &err);
        if (!device) std::fprintf(stderr, "[gfx] %s, using OpenGL\n", err.c_str());
    }
#endif
    const bool vulkan = device != nullptr;
    EGLDisplay ed = EGL_NO_DISPLAY;
    EGLSurface surf = EGL_NO_SURFACE;
    EGLContext ctx = EGL_NO_CONTEXT;
    if (!vulkan) {
        ed = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(g_dpy));
        eglInitialize(ed, nullptr, nullptr);
        // AIVERSE_GL=desktop: desktop GL 3.3 core through EGL (the GL33 backend used on Windows) - for Mesa
        // builds without GLES (dev VMs, CI images); the default stays GLES3 like Android/web.
        const char* glEnv = std::getenv("AIVERSE_GL");
        const bool desktopGL = glEnv && std::strcmp(glEnv, "desktop") == 0;
        eglBindAPI(desktopGL ? EGL_OPENGL_API : EGL_OPENGL_ES_API);
        const EGLint attrs[] = {EGL_RENDERABLE_TYPE, desktopGL ? EGL_OPENGL_BIT : EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
        EGLConfig ec; EGLint n = 0;
        if (!eglChooseConfig(ed, attrs, &ec, 1, &n) || n == 0) { std::fprintf(stderr, "no EGL config\n"); return 1; }
        const EGLint ctxAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        const EGLint glAttrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                  EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        ctx = eglCreateContext(ed, ec, EGL_NO_CONTEXT, desktopGL ? glAttrs : ctxAttrs);
        surf = eglCreateWindowSurface(ed, ec, static_cast<EGLNativeWindowType>(g_win), nullptr);
        eglMakeCurrent(ed, surf, surf, ctx);
        eglSwapInterval(ed, 1);
        device = gfx::createGLDevice(desktopGL ? gfx::Backend::GL33 : gfx::Backend::GLES3);
    }
    if (vulkan) std::fprintf(stderr, "[gfx] %s\n", device->info().name.c_str());
    if (S.cb.init) S.cb.init(*device);

    const detail::CaptureRequest capture = detail::captureRequestFromEnv();
    detail::FrameClock clock(capture.active());
    long frameNo = 0;

    while (!S.quit) {
        while (XPending(g_dpy)) {
            XEvent xe; XNextEvent(g_dpy, &xe);
            if (xic && XFilterEvent(&xe, None)) continue;
            Event e;
            switch (xe.type) {
            case ClientMessage:
                if (Atom(xe.xclient.data.l[0]) == g_wmDelete) { e.type = EventType::QuitRequested; detail::dispatch(e); S.quit = true; }
                break;
            case ConfigureNotify:
                if (xe.xconfigure.width != S.fbW || xe.xconfigure.height != S.fbH) {
                    S.fbW = xe.xconfigure.width; S.fbH = xe.xconfigure.height;
                    S.winW = float(S.fbW); S.winH = float(S.fbH);
                    e.type = EventType::Resized; detail::dispatch(e);
                }
                break;
            case MotionNotify:
                if (touchEmu) {
                    if (!(xe.xmotion.state & Button1Mask)) break;
                    e.type = EventType::TouchMove; e.touchId = 1; e.x = float(xe.xmotion.x); e.y = float(xe.xmotion.y);
                    detail::dispatch(e);
                    if (touchPinch) { Event t = e; pinchTwin(e.x, e.y, t); detail::dispatch(t); }
                    break;
                }
                e.type = EventType::MouseMove; e.x = float(xe.xmotion.x); e.y = float(xe.xmotion.y); e.mods = mods(xe.xmotion.state);
                if (g_pointerLocked) {
                    int cx=int(S.winW)/2, cy=int(S.winH)/2;
                    e.deltaX=float(xe.xmotion.x-cx); e.deltaY=float(xe.xmotion.y-cy);
                    if (e.deltaX==0 && e.deltaY==0) break;
                    XWarpPointer(g_dpy,None,g_win,0,0,0,0,cx,cy);
                }
                detail::dispatch(e); break;
            case ButtonPress: case ButtonRelease: {
                e.x = float(xe.xbutton.x); e.y = float(xe.xbutton.y); e.mods = mods(xe.xbutton.state);
                unsigned b = xe.xbutton.button;
                if (b >= 4 && b <= 7) {
                    if (xe.type == ButtonPress) {
                        e.type = EventType::MouseWheel;
                        e.wheelY = b == 4 ? 1.f : b == 5 ? -1.f : 0.f;
                        e.wheelX = b == 6 ? 1.f : b == 7 ? -1.f : 0.f;
                        detail::dispatch(e);
                    }
                    break;
                }
                if (touchEmu && b == 1) {
                    e.type = xe.type == ButtonPress ? EventType::TouchBegin : EventType::TouchEnd; e.touchId = 1;
                    if (xe.type == ButtonPress) touchPinch = (xe.xbutton.state & ControlMask) != 0;
                    detail::dispatch(e);
                    if (touchPinch) { Event t = e; pinchTwin(e.x, e.y, t); detail::dispatch(t); }
                    if (xe.type == ButtonRelease) touchPinch = false;
                    break;
                }
                e.type = xe.type == ButtonPress ? EventType::MouseDown : EventType::MouseUp;
                e.button = b == 1 ? 0 : b == 3 ? 1 : 2;
                detail::dispatch(e); break;
            }
            case KeyPress: case KeyRelease: {
                KeySym ks = XLookupKeysym(&xe.xkey, 0);
                e.type = xe.type == KeyPress ? EventType::KeyDown : EventType::KeyUp;
                e.key = linuxKeyFromKeysym(ks); e.mods = mods(xe.xkey.state);
                detail::dispatch(e);
                if (xe.type == KeyPress && e.key == Key::F11 && state().cfg.allowFullscreen) detail::applyFullscreen(!state().fullscreen);
                if (xe.type == KeyPress) {
                    char buf[16] = {}; KeySym sym; Status st;
                    int len = xic ? Xutf8LookupString(xic, &xe.xkey, buf, sizeof buf - 1, &sym, &st)
                                  : XLookupString(&xe.xkey, buf, sizeof buf - 1, &sym, nullptr);
                    if (len > 0 && static_cast<unsigned char>(buf[0]) >= 32 && buf[0] != 127) {
                        // decode UTF-8 (1..4 bytes)
                        const unsigned char* p = reinterpret_cast<unsigned char*>(buf);
                        uint32_t cp = p[0];
                        if (cp >= 0xF0 && len >= 4) cp = ((cp & 7) << 18) | ((p[1] & 63) << 12) | ((p[2] & 63) << 6) | (p[3] & 63);
                        else if (cp >= 0xE0 && len >= 3) cp = ((cp & 15) << 12) | ((p[1] & 63) << 6) | (p[2] & 63);
                        else if (cp >= 0xC0 && len >= 2) cp = ((cp & 31) << 6) | (p[1] & 63);
                        Event c; c.type = EventType::Char; c.codepoint = cp; detail::dispatch(c);
                    }
                }
                break;
            }
            case FocusIn: e.type = EventType::FocusGained; detail::dispatch(e); break;
            case FocusOut: setPointerLock(false); e.type = EventType::FocusLost; detail::dispatch(e); break;
            default: break;
            }
        }
        double dt = clock.tick(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());

        if (vulkan && capture.active() && frameNo + 1 >= capture.frames && !capture.path.empty()) {
            const std::string path = capture.path;   // Vulkan: read back inside endFrame (top-down rows)
            device->captureNextFrame([path](int w, int h, std::vector<uint8_t> px) {
                const size_t row = size_t(w) * 4;
                std::vector<uint8_t> up(px.size());
                for (int y = 0; y < h; ++y) std::copy_n(px.data() + size_t(h - 1 - y) * row, row, up.data() + size_t(y) * row);
                if (!detail::writePPM(path, w, h, up.data())) std::fprintf(stderr, "screenshot: cannot write %s\n", path.c_str());
            });
        }
        aiverse::pulse::timed(aiverse::pulse::Phase::Begin, [&] { device->beginFrame(S.fbW, S.fbH); });
        if (S.cb.frame) S.cb.frame(*device, dt);
        aiverse::pulse::timed(aiverse::pulse::Phase::End, [&] { device->endFrame(); });
        if (S.cb.afterFrame) S.cb.afterFrame(*device);
        ++frameNo;
        if (capture.active() && frameNo >= capture.frames) {
            if (!capture.path.empty() && !vulkan) saveScreenshot(capture.path, S.fbW, S.fbH);
            S.quit = true;
        }
        if (!vulkan) aiverse::pulse::timed(aiverse::pulse::Phase::Present, [&] { eglSwapBuffers(ed, surf); });
    }
    if (S.cb.shutdown) S.cb.shutdown();
    device.reset();
    if (!vulkan) {
        eglMakeCurrent(ed, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(ed, surf); eglDestroyContext(ed, ctx); eglTerminate(ed);
    }
    XDestroyWindow(g_dpy, g_win); XCloseDisplay(g_dpy);
    return 0;
}

bool setCursorImage(const uint8_t* pixels, int w, int h, int x, int y) {
    if (!g_dpy || !g_win) return false;
    if (!pixels) { XUndefineCursor(g_dpy, g_win); return true; }
    if (w < 1 || h < 1 || w > 256 || h > 256 || x < 0 || y < 0 || x >= w || y >= h) return false;
    Cursor cursor = None;
#if defined(AIVERSE_WITH_XCURSOR)
    XcursorImage* image = XcursorImageCreate(w,h);
    if (!image) return false;
    image->xhot = x; image->yhot = y;
    for (int i = 0; i < w*h; ++i) {
        const uint8_t* p = pixels + i*4;
        auto channel = [&](int c) { return (unsigned(p[c])*p[3]+127)/255; };
        image->pixels[i] = (uint32_t(p[3])<<24) | (channel(0)<<16) | (channel(1)<<8) | channel(2);
    }
    cursor = XcursorImageLoadCursor(g_dpy,image);
    XcursorImageDestroy(image);
#else
    const int stride = (w+7)/8;
    std::vector<char> source(stride*h), mask(stride*h);
    for (int row=0; row<h; ++row) for (int col=0; col<w; ++col) {
        const auto* p = pixels + 4*(row*w+col);
        const int index = row*stride+col/8, bit = 1<<(col%8);
        if (p[3] >= 128) mask[index] |= bit;
        if (int(p[0])+p[1]+p[2] >= 384) source[index] |= bit;
    }
    Pixmap shape = XCreateBitmapFromData(g_dpy,g_win,source.data(),w,h);
    Pixmap alpha = XCreateBitmapFromData(g_dpy,g_win,mask.data(),w,h);
    XColor white{}, black{};
    white.red = white.green = white.blue = 65535;
    if (shape && alpha) cursor = XCreatePixmapCursor(g_dpy,shape,alpha,&white,&black,x,y);
    if (shape) XFreePixmap(g_dpy,shape);
    if (alpha) XFreePixmap(g_dpy,alpha);
#endif
    if (!cursor) return false;
    XDefineCursor(g_dpy,g_win,cursor);
    XFreeCursor(g_dpy,cursor);
    return true;
}
bool pointerLocked() { return g_pointerLocked; }
bool setPointerLock(bool enabled) {
    if (enabled==g_pointerLocked) return true;
    if (enabled) {
        char empty[8]={}; XColor black{};
        Pixmap bitmap=XCreateBitmapFromData(g_dpy,g_win,empty,8,8);
        Cursor cursor=XCreatePixmapCursor(g_dpy,bitmap,bitmap,&black,&black,0,0);
        int result=XGrabPointer(g_dpy,g_win,True,PointerMotionMask|ButtonPressMask|ButtonReleaseMask,GrabModeAsync,GrabModeAsync,g_win,cursor,CurrentTime);
        XFreeCursor(g_dpy,cursor);XFreePixmap(g_dpy,bitmap);
        if(result!=GrabSuccess)return false;
        XWarpPointer(g_dpy,None,g_win,0,0,0,0,int(state().winW)/2,int(state().winH)/2);
    } else XUngrabPointer(g_dpy,CurrentTime);
    g_pointerLocked=enabled;return true;
}
} // namespace aiverse::platform

int main(int argc, char** argv) { return aiverseMain(argc, argv); }
