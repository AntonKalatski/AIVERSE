// Web (Emscripten): canvas + WebGL2 (GLES3 backend). Content is preloaded into the virtual FS at /content.
#include "../PlatformCommon.h"
#include "../../pulse/PlatformTiming.h"
#include "../Plugins.h"
#include "../../gfx/Gfx.h"
#include "../../gfx/GpuTier.h"
#include "../../gfx/webgpu/WebGPU.h"
#include "../GraphicsSettings.h"
#include <algorithm>

#include <emscripten.h>
#include <emscripten/html5.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sys/stat.h>

// ------------------------------------------------------------------ on-screen keyboard
// Mobile browsers open their keyboard only for a focused editable element, so a transparent
// <input> is placed over the UI field and focused. Its `input` events carry the final text after
// IME composition (Cyrillic, CJK, autocorrect, swipe typing). The input always holds one sentinel
// space: if it disappears the user pressed Backspace, anything after it is typed text.
// Desktop browsers keep using the canvas key events (no hidden input, no double characters).
EM_JS(void, aiverse_web_text_input, (int show, float x, float y, float w, float h, int touch), {
    var R = Module.aiverseText || (Module.aiverseText = {});
    if (!R.el) {
        var el = document.createElement('input');
        el.type = 'text';
        el.setAttribute('autocomplete', 'off'); el.setAttribute('autocorrect', 'off');
        el.setAttribute('autocapitalize', 'off'); el.setAttribute('spellcheck', 'false');
        el.setAttribute('enterkeyhint', 'done'); el.setAttribute('aria-hidden', 'true');
        // 16px: iOS Safari zooms the page into inputs with a smaller font
        el.style.cssText = 'position:fixed;opacity:0;font-size:16px;border:0;padding:0;margin:0;' +
                           'background:transparent;color:transparent;caret-color:transparent;outline:none;z-index:-1';
        var sentinel = function () { el.value = ' '; el.setSelectionRange(1, 1); };
        var flush = function () {
            var v = el.value;
            if (v.length === 0) _aiverse_web_key(8);
            else for (var t of v.substring(1)) _aiverse_web_char(t.codePointAt(0));
            sentinel();
        };
        el.addEventListener('input', function (e) { if (!e.isComposing) flush(); });
        el.addEventListener('compositionend', flush);
        el.addEventListener('blur', function () { if (R.active) { R.active = false; _aiverse_web_ended(); } });
        var vv = window.visualViewport;
        var report = function () {
            var covered = vv ? Math.max(0, window.innerHeight - vv.height - vv.offsetTop) : 0;
            _aiverse_web_keyboard(R.active ? covered : 0);
        };
        if (vv) { vv.addEventListener('resize', report); vv.addEventListener('scroll', report); }
        document.body.appendChild(el);
        R.el = el; R.sentinel = sentinel; R.report = report;
    }
    var coarse = window.matchMedia && window.matchMedia('(pointer: coarse)').matches;
    if (show && (touch || coarse)) {
        var r = Module.canvas.getBoundingClientRect();
        var s = R.el.style;
        s.left = (r.left + x) + 'px'; s.top = (r.top + y) + 'px';
        s.width = Math.max(1, w) + 'px'; s.height = Math.max(1, h) + 'px';
        R.active = true;
        if (document.activeElement !== R.el) { R.el.focus({preventScroll: true}); R.sentinel(); }
    } else if (!show && R.active) {
        R.active = false;
        R.el.blur();
        Module.canvas.focus();
        R.report();
    }
});
// Safe area from CSS env(safe-area-inset-*) (needs viewport-fit=cover in the shell's meta tag).
EM_JS(void, aiverse_web_safe_area, (float* out), {
    var p = Module.aiverseSafeProbe;
    if (!p) {
        p = Module.aiverseSafeProbe = document.createElement('div');
        p.style.cssText = 'position:fixed;left:0;top:0;width:0;height:0;visibility:hidden;pointer-events:none;' +
            'padding:env(safe-area-inset-top) env(safe-area-inset-right) env(safe-area-inset-bottom) env(safe-area-inset-left)';
        document.body.appendChild(p);
    }
    var s = getComputedStyle(p);
    HEAPF32[(out >> 2) + 0] = parseFloat(s.paddingLeft) || 0;
    HEAPF32[(out >> 2) + 1] = parseFloat(s.paddingTop) || 0;
    HEAPF32[(out >> 2) + 2] = parseFloat(s.paddingRight) || 0;
    HEAPF32[(out >> 2) + 3] = parseFloat(s.paddingBottom) || 0;
});

// Clipboard. Writing works from a key/click handler; reading silently is forbidden, so Ctrl/Cmd+V
// is held back until the browser's `paste` event hands over the text, then delivered to the game.
EM_JS(void, aiverse_web_clipboard_write, (const char* text), {
    var s = UTF8ToString(text);
    Module.aiverseClip = s;
    if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(s).catch(function () {});
});
EM_JS(void, aiverse_web_open_url, (const char* url), { window.open(UTF8ToString(url), '_blank', 'noopener'); });
EM_JS(void, aiverse_web_clipboard_init, (), {
    document.addEventListener('paste', function (e) {
        if (Module.aiverseText && document.activeElement === Module.aiverseText.el) return; // hidden input types it
        var t = (e.clipboardData || window.clipboardData).getData('text') || "";
        e.preventDefault();
        _aiverse_web_clip_begin();
        for (var ch of t) _aiverse_web_clip_char(ch.codePointAt(0));
        _aiverse_web_clip_end();
    });
});

// Fullscreen with orientation lock; `fullscreenchange` keeps isFullscreen() honest (Esc, swipe).
EM_JS(void, aiverse_web_fullscreen, (int on, const char* orientation), {
    var o = UTF8ToString(orientation);
    var el = document.documentElement;
    if (!Module.aiverseFsInit) {
        Module.aiverseFsInit = true;
        var onChange = function () { _aiverse_web_fullscreen_changed((document.fullscreenElement || document.webkitFullscreenElement) ? 1 : 0); };
        document.addEventListener('fullscreenchange', onChange);
        document.addEventListener('webkitfullscreenchange', onChange);
    }
    if (on) {
        var req = el.requestFullscreen ? el.requestFullscreen({navigationUI: 'hide'}) : el.webkitRequestFullscreen ? el.webkitRequestFullscreen() : null;
        Promise.resolve(req).then(function () {
            if (o !== 'any' && screen.orientation && screen.orientation.lock) screen.orientation.lock(o).catch(function () {});
        }).catch(function (err) { console.warn('fullscreen refused: ' + err); });
    } else if (document.fullscreenElement || document.webkitFullscreenElement) {
        if (screen.orientation && screen.orientation.unlock) screen.orientation.unlock();
        (document.exitFullscreen || document.webkitExitFullscreen).call(document);
    }
});

// userDataDir() on IndexedDB: load, then start the game; flush periodically and on page hide.
// One flush at a time: a request during a flush runs once it ends, so the last writes are still saved
// and Emscripten does not warn about overlapping syncfs calls when frames are slow.
EM_JS(void, aiverse_web_storage_init, (const char* path), {
    var dir = UTF8ToString(path);
    try { FS.mkdir(dir); } catch (e) {}
    try { FS.mount(IDBFS, {}, dir); } catch (e) { console.warn('IDBFS unavailable, saves are per-session: ' + e); }
    FS.syncfs(true, function (err) {
        if (err) console.warn('loading saved data failed: ' + err);
        var syncing = false, again = false;
        Module.aiverseSync = function () {
            if (syncing) { again = true; return; }
            syncing = true;
            FS.syncfs(false, function (e) {
                syncing = false;
                if (e) console.warn('saving data failed: ' + e);
                if (again) { again = false; Module.aiverseSync(); }
            });
        };
        setInterval(Module.aiverseSync, 5000);
        document.addEventListener('visibilitychange', function () { if (document.visibilityState === 'hidden') Module.aiverseSync(); });
        window.addEventListener('pagehide', Module.aiverseSync);
        _aiverse_web_start();
    });
});
EM_JS(void, aiverse_web_storage_sync, (), { if (Module.aiverseSync) Module.aiverseSync(); });

// JavaScript plugins: window.AiversePlugins.register(name, { init(config), products(args), ... }).
// Methods may return a value or a Promise; a rejected Promise / thrown error is a failed call.
// The shell defines a small AiversePlugins stub so plugin scripts can load before the engine.
EM_JS_DEPS(aiverse_web_plugins, "$stringToNewUTF8");
EM_JS(void, aiverse_web_plugins_init, (), {
    var R = window.AiversePlugins = window.AiversePlugins || {};
    R.plugins = R.plugins || {};
    R.register = R.register || function (name, impl) { R.plugins[name] = impl; };
    var queued = R.queue || [];
    R.emit = function (plugin, event, data) {
        var s = function (v) { return stringToNewUTF8(String(v)); };
        _aiverse_web_plugin_event(s(plugin), s(event), s(JSON.stringify(data === undefined ? {} : data)));
    };
    R.queue = [];
    queued.forEach(function (e) { R.emit(e[0], e[1], e[2]); });
});
EM_JS(int, aiverse_web_plugin_available, (const char* name), {
    var R = window.AiversePlugins;
    return R && R.plugins && R.plugins[UTF8ToString(name)] ? 1 : 0;
});
EM_JS(void, aiverse_web_plugin_call, (const char* name, const char* method, const char* args, double id), {
    var n = UTF8ToString(name), m = UTF8ToString(method), a = UTF8ToString(args);
    var reply = function (ok, text) { _aiverse_web_plugin_reply(id, ok ? 1 : 0, stringToNewUTF8(text)); };
    Promise.resolve().then(function () {
        var p = window.AiversePlugins.plugins[n];
        if (!p) throw new Error("plugin '" + n + "' is not in this build");
        if (typeof p[m] !== "function") {
            if (m === "init" || m === "lifecycle") return null; // optional
            throw new Error(n + ": unknown method " + m);
        }
        return p[m](JSON.parse(a || "{}"));
    }).then(function (res) {
        reply(true, JSON.stringify(res === undefined ? null : res));
    }, function (err) {
        reply(false, err && err.message ? err.message : String(err));
    });
});

EM_JS(int, aiverse_web_text_focused, (), {
    return Module.aiverseText && Module.aiverseText.el && document.activeElement === Module.aiverseText.el ? 1 : 0;
});

namespace aiverse::platform {
bool setCursorImage(const uint8_t* pixels, int w, int h, int x, int y) {
    if (pixels && (w < 1 || h < 1 || w > 256 || h > 256 || x < 0 || y < 0 || x >= w || y >= h)) return false;
    EM_ASM({
        if (!$0) { Module.canvas.style.cursor = ""; return; }
        var surface = document.createElement("canvas");
        surface.width = $1; surface.height = $2;
        var ctx = surface.getContext("2d");
        var img = ctx.createImageData($1,$2);
        img.data.set(HEAPU8.subarray($0,$0+$1*$2*4));
        ctx.putImageData(img,0,0);
        Module.canvas.style.cursor = "url(" + surface.toDataURL() + ") " + $3 + " " + $4 + ", auto";
    }, pixels,w,h,x,y);
    return true;
}
bool pointerLocked() { EmscriptenPointerlockChangeEvent status{}; return emscripten_get_pointerlock_status(&status) == EMSCRIPTEN_RESULT_SUCCESS && status.isActive; }
bool setPointerLock(bool enabled) {
    if (!enabled) return emscripten_exit_pointerlock() == EMSCRIPTEN_RESULT_SUCCESS;
    return EM_ASM_INT({
        const canvas = Module.canvas;
        if (!document.hasFocus() || !canvas.requestPointerLock) return 0;
        try {
            const request = canvas.requestPointerLock();
            if (request && request.catch) request.catch(() => {});
            return 1;
        } catch (_) { return 0; }
    }) != 0;
}

using detail::state;

namespace {
std::unique_ptr<gfx::Device> g_device;
EMSCRIPTEN_WEBGL_CONTEXT_HANDLE g_ctx = 0;
bool g_contextLost = false;
bool g_contextRestorePending = false;
bool g_initialized = false;
// WebGPU (docs/webgpu.md): chosen in run(), device created asynchronously in startAfterStorage().
bool g_wantWebGPU = false, g_webGPUExplicit = false;
bool g_webgpuRequestPending = false;
bool g_canvasHasWebGPU = false;  // a canvas holds one context type: WebGL2 after WebGPU needs a fresh canvas
// A lost context that is never restored (the browser's GPU process crashed and
// WebGL is blocked until restart) would leave a blank canvas: after a grace
// period, tell the player what happened.
double g_contextLostAt = 0.0;
bool g_contextLostNotice = false;
constexpr double kContextLostNoticeMs = 4000.0;
void showContextLostNotice(bool show) {
    if (g_contextLostNotice == show) return;
    g_contextLostNotice = show;
    EM_ASM({
        var id = "aiverse-context-lost";
        var old = document.getElementById(id);
        if (!$0) { if (old) old.remove(); return; }
        if (old) return;
        var ru = (navigator.language || "").toLowerCase().indexOf("ru") === 0;
        var d = document.createElement("div");
        d.id = id;
        d.setAttribute("role", "alert");
        d.style.cssText = "position:fixed;inset:0;z-index:2147483647;display:flex;align-items:center;" +
            "justify-content:center;padding:24px;background:#111418;color:#e8eaed;" +
            "font:16px/1.5 system-ui,sans-serif;text-align:center";
        var box = document.createElement("div");
        box.style.maxWidth = "420px";
        var h = document.createElement("div");
        h.style.cssText = "font-size:20px;font-weight:600;margin-bottom:8px";
        h.textContent = ru ? "Сбой видеодрайвера"
                           : "Graphics driver error";
        var t = document.createElement("div");
        t.textContent = ru ? "Браузер отключил WebGL. " +
                             "Перезапустите браузер и откройте игру снова."
                           : "The browser turned off WebGL. Restart the browser and open the game again.";
        var b = document.createElement("button");
        b.textContent = ru ? "Перезагрузить" : "Reload";
        b.style.cssText = "margin-top:16px;padding:8px 20px;font:inherit;border:0;border-radius:6px;" +
            "background:#3b82f6;color:#fff;cursor:pointer";
        b.onclick = function() { location.reload(); };
        box.appendChild(h); box.appendChild(t); box.appendChild(b);
        d.appendChild(box);
        document.body.appendChild(d);
    }, show ? 1 : 0);
}
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
// Read-only counters for the opt-in browser recovery probe.
uint32_t g_testDeviceGeneration = 0;
uint32_t g_testRenderedFrames = 0;
uint32_t g_testContextLosses = 0;
#endif
EM_BOOL onWebGLContextLost(int, const void*, void*) {
    // Returning true prevents browser default handling and permits restoration.
    // Invalidate all GPU handles; rendering resumes only after reinitialization.
    g_contextLost = true;
    g_contextRestorePending = false;
    g_contextLostAt = emscripten_get_now();
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
    ++g_testContextLosses;
#endif
    emscripten_log(EM_LOG_WARN,"AIVERSE WebGL2 context lost; frames suspended");
    return EM_TRUE;
}
EM_BOOL onWebGLContextRestored(int, const void*, void*) {
    g_contextRestorePending = true;
    emscripten_log(EM_LOG_CONSOLE,"AIVERSE WebGL2 context restored; rebuilding GPU resources");
    return EM_TRUE;
}

uint8_t g_pasteMods = kModCtrl;
std::string g_pasteText;
detail::FrameClock g_clock; // rAF stops in hidden tabs; the clamp keeps the first frame back sane
const char* kCanvas = "#canvas";

uint8_t modsOf(bool shift, bool ctrl, bool alt, bool meta) {
    return uint8_t((shift ? kModShift : 0) | (ctrl ? kModCtrl : 0) | (alt ? kModAlt : 0) | (meta ? kModSuper : 0));
}

bool mobileCanvas = false;
void updateSize() {
    auto& S = state();
    double cssW = 0, cssH = 0;
    emscripten_get_element_css_size(kCanvas, &cssW, &cssH);
    double dpr = S.cfg.highDpi ? emscripten_get_device_pixel_ratio() : 1.0;
    // CSS coordinates stay unchanged. Explicit scale overrides the automatic
    // mobile short-side limit, while the host pixel budget remains an upper bound.
    const char* scale = std::getenv("AIVERSE_RENDER_SCALE");
    const double requested = scale ? std::atof(scale) : 0;
    if (std::isfinite(requested) && requested > 0) {
        dpr *= std::clamp(requested, 0.25, 1.0);
    } else if (mobileCanvas && cssW > 0 && cssH > 0) {
        const bool weak = g_device && gfx::isWeakMobileGpu(g_device->info().name);
        dpr = std::min(dpr, (weak ? 540.0 : 720.0) / std::min(cssW, cssH));
    }
    if (const char* limit = std::getenv("AIVERSE_WEB_MAX_PIXELS")) {
        const double pixels = std::atof(limit);
        if (pixels >= 1 && cssW * cssH * dpr * dpr > pixels)
            dpr = std::sqrt(pixels / (cssW * cssH));
    }
    S.winW = float(cssW); S.winH = float(cssH); S.scale = float(dpr);
    S.fbW = int(cssW * dpr); S.fbH = int(cssH * dpr);
    emscripten_set_canvas_element_size(kCanvas, S.fbW, S.fbH);
    float in[4] = {};
    aiverse_web_safe_area(in);
    detail::setSafeArea({in[0], in[1], in[2], in[3]});
}

Key mapCode(const char* code) {
    if (std::strncmp(code, "Key", 3) == 0 && code[3] && !code[4]) return detail::keyFromAscii(code[3]);
    if (std::strncmp(code, "Digit", 5) == 0 && code[5] && !code[6]) return detail::keyFromAscii(code[5]);
    if (code[0] == 'F' && code[1] >= '1' && code[1] <= '9') { int n = std::atoi(code + 1); if (n >= 1 && n <= 12) return Key(int(Key::F1) + n - 1); }
    static const struct { const char* c; Key k; } t[] = {
        {"Escape", Key::Escape}, {"Enter", Key::Enter}, {"Tab", Key::Tab}, {"Backspace", Key::Backspace}, {"Delete", Key::Delete},
        {"Insert", Key::Insert}, {"Space", Key::Space}, {"ArrowLeft", Key::Left}, {"ArrowRight", Key::Right}, {"ArrowUp", Key::Up},
        {"ArrowDown", Key::Down}, {"Home", Key::Home}, {"End", Key::End}, {"PageUp", Key::PageUp}, {"PageDown", Key::PageDown},
        {"ShiftLeft", Key::LeftShift}, {"ShiftRight", Key::RightShift}, {"ControlLeft", Key::LeftCtrl}, {"ControlRight", Key::RightCtrl},
        {"AltLeft", Key::LeftAlt}, {"AltRight", Key::RightAlt}, {"MetaLeft", Key::LeftSuper}, {"MetaRight", Key::RightSuper},
        {"Minus", Key::Minus}, {"Equal", Key::Equal}, {"Comma", Key::Comma}, {"Period", Key::Period}, {"Slash", Key::Slash},
    };
    for (auto& e : t) if (std::strcmp(e.c, code) == 0) return e.k;
    return Key::Unknown;
}

EM_BOOL onMouse(int type, const EmscriptenMouseEvent* m, void*) {
    Event e;
    e.x = float(m->targetX); e.y = float(m->targetY);
    if (type == EMSCRIPTEN_EVENT_MOUSEUP) {
        // Mouse-up is listened to on the document (a drag released outside the canvas still ends), so its target
        // coordinates are page coordinates. Make them canvas-relative like mouse-down / move: a page that does
        // not put the canvas at the top-left corner (a centred column) otherwise releases a press elsewhere.
        e.x = float(m->clientX - EM_ASM_DOUBLE({ return Module.canvas.getBoundingClientRect().left; }));
        e.y = float(m->clientY - EM_ASM_DOUBLE({ return Module.canvas.getBoundingClientRect().top; }));
    }
    e.deltaX = float(m->movementX); e.deltaY = float(m->movementY);
    e.button = m->button == 0 ? 0 : m->button == 2 ? 1 : 2;
    e.mods = modsOf(m->shiftKey, m->ctrlKey, m->altKey, m->metaKey);
    if (type == EMSCRIPTEN_EVENT_MOUSEDOWN) e.type = EventType::MouseDown;
    else if (type == EMSCRIPTEN_EVENT_MOUSEUP) e.type = EventType::MouseUp;
    else e.type = EventType::MouseMove;
    detail::dispatch(e);
    return EM_TRUE;
}
EM_BOOL onWheel(int, const EmscriptenWheelEvent* w, void*) {
    Event e; e.type = EventType::MouseWheel;
    e.x = float(w->mouse.targetX); e.y = float(w->mouse.targetY);
    float k = w->deltaMode == DOM_DELTA_PIXEL ? 0.01f : 1.0f;
    e.wheelX = float(-w->deltaX) * k; e.wheelY = float(-w->deltaY) * k;
    detail::dispatch(e);
    return EM_TRUE;
}
EM_BOOL onKey(int type, const EmscriptenKeyboardEvent* k, void*) {
    if (aiverse_web_text_focused()) {
        // The hidden input produces the text and Backspace itself; only pass navigation/Enter/Escape
        // and let the browser deliver the key to the input (no preventDefault).
        Key key = mapCode(k->code);
        bool passthrough = key == Key::Enter || key == Key::Escape || key == Key::Tab || key == Key::Left ||
                           key == Key::Right || key == Key::Up || key == Key::Down || key == Key::Home || key == Key::End;
        if (passthrough) {
            Event e; e.type = type == EMSCRIPTEN_EVENT_KEYDOWN ? EventType::KeyDown : EventType::KeyUp;
            e.key = key; e.mods = modsOf(k->shiftKey, k->ctrlKey, k->altKey, k->metaKey); e.repeat = k->repeat;
            detail::dispatch(e);
        }
        return passthrough ? EM_TRUE : EM_FALSE;
    }
    if (type == EMSCRIPTEN_EVENT_KEYDOWN && !k->repeat && std::strcmp(k->code, "F11") == 0) {
        detail::applyFullscreen(!state().fullscreen); // a key press is a user gesture: allowed
    }
    if ((k->ctrlKey || k->metaKey) && std::strcmp(k->code, "KeyV") == 0) {
        g_pasteMods = modsOf(k->shiftKey, k->ctrlKey, k->altKey, k->metaKey);
        return EM_FALSE; // the browser fires `paste` next; the game gets Ctrl+V from there
    }
    Event e;
    e.type = type == EMSCRIPTEN_EVENT_KEYDOWN ? EventType::KeyDown : EventType::KeyUp;
    e.key = mapCode(k->code);
    e.mods = modsOf(k->shiftKey, k->ctrlKey, k->altKey, k->metaKey);
    e.repeat = k->repeat;
    detail::dispatch(e);
    if (type == EMSCRIPTEN_EVENT_KEYDOWN && !k->ctrlKey && !k->metaKey) {
        // k->key holds the produced character for printable keys (UTF-8, single code point)
        const unsigned char* p = reinterpret_cast<const unsigned char*>(k->key);
        size_t len = std::strlen(k->key);
        uint32_t cp = 0;
        if (len == 1) cp = p[0];
        else if (len == 2 && p[0] >= 0xC0) cp = ((p[0] & 31u) << 6) | (p[1] & 63u);
        else if (len == 3 && p[0] >= 0xE0) cp = ((p[0] & 15u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u);
        if (cp >= 32 && cp != 127) { Event c; c.type = EventType::Char; c.codepoint = cp; detail::dispatch(c); }
    }
    // Let the browser keep shortcuts like Cmd+R, but stop Tab/Backspace/arrows from scrolling the page.
    return (k->ctrlKey || k->metaKey) ? EM_FALSE : EM_TRUE;
}
EM_BOOL onTouch(int type, const EmscriptenTouchEvent* t, void*) {
    state().touch = true;
    for (int i = 0; i < t->numTouches; ++i) {
        const auto& p = t->touches[i];
        if (!p.isChanged) continue;
        Event e;
        e.type = type == EMSCRIPTEN_EVENT_TOUCHSTART ? EventType::TouchBegin
               : type == EMSCRIPTEN_EVENT_TOUCHMOVE ? EventType::TouchMove
               : type == EMSCRIPTEN_EVENT_TOUCHEND ? EventType::TouchEnd : EventType::TouchCancel;
        e.x = float(p.targetX); e.y = float(p.targetY); e.touchId = p.identifier;
        detail::dispatch(e);
    }
    return EM_TRUE;
}
EM_BOOL onResize(int, const EmscriptenUiEvent*, void*) {
    updateSize();
    Event e; e.type = EventType::Resized; detail::dispatch(e);
    return EM_FALSE;
}

void requestWebGPUThen(bool startLoop);  // below: WebGPU device request with WebGL2 fallback
void frame(void*) {
    auto& S = state();
    double dt = g_clock.tick(emscripten_get_now() / 1000.0);
    if (g_webgpuRequestPending) return;
    // A lost WebGPU device, or a program the WGSL pack lacks (stale pack: re-record it with
    // tools/webgpu/record_pack.sh): reload the page on WebGL2 instead of drawing without it. A reload,
    // not an in-place restart: the game client's init is not re-entrant after a shutdown (an exception
    // aborts the page, exception catching is off on the web). ?gfx=webgl2 stays in the URL, so a
    // session switches at most once.
    const bool lost = g_device && g_initialized && gfx::webGPUDeviceLost(*g_device);
    if (lost || (g_device && g_initialized && gfx::webGPUWantsWebGL2(*g_device))) {
        emscripten_log(EM_LOG_WARN, lost ? "AIVERSE: WebGPU device lost; reloading on WebGL2"
                                         : "AIVERSE: WGSL pack misses a program (stale pack); reloading on WebGL2");
        g_initialized = false;
        emscripten_cancel_main_loop();
        EM_ASM({
            var u = new URL(location.href);
            u.searchParams.set("gfx", "webgl2");
            location.replace(u.toString());
        });
        return;
    }
    // Browser-owned objects are already invalid during loss. Release the
    // old generation on the main loop before its deletes can reach a new
    // context. A hidden tab may receive both events between two frames.
    if (g_contextLost && !g_contextRestorePending && g_initialized) {
        g_initialized = false;
        if (S.cb.shutdown) S.cb.shutdown();
        g_device.reset();
    }
    if(g_contextRestorePending) {
        // Run callbacks on the main loop, not in a browser event callback.
        // Legacy GPU handles and textures must not survive context recovery.
        g_contextRestorePending = false;
        if(emscripten_webgl_make_context_current(g_ctx)!=EMSCRIPTEN_RESULT_SUCCESS) {
            g_contextLost = true;
            emscripten_log(EM_LOG_ERROR,"AIVERSE WebGL2 restore: make-current failed");
            return;
        }
        if (g_initialized && S.cb.shutdown) S.cb.shutdown();
        g_initialized = false;
        g_device.reset();
        g_device = gfx::createGLDevice(gfx::Backend::GLES3);
        if(!g_device) {
            g_contextLost = true;
            emscripten_log(EM_LOG_ERROR,"AIVERSE WebGL2 restore: device recreation failed");
            return;
        }
        updateSize();
        if(S.cb.init) S.cb.init(*g_device);
        g_initialized = true;
        g_contextLost = false;
        showContextLostNotice(false);
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
        ++g_testDeviceGeneration;
#endif
        // Never render using stale dt or scene state from the lost context.
        return;
    }
    if(g_contextLost && !g_contextLostNotice &&
       emscripten_get_now() - g_contextLostAt > kContextLostNoticeMs)
        showContextLostNotice(true);
    if(g_contextLost || !g_device) return;
    double cssW = 0, cssH = 0;
    emscripten_get_element_css_size(kCanvas, &cssW, &cssH);
    if (int(cssW) != int(S.winW) || int(cssH) != int(S.winH)) onResize(0, nullptr, nullptr);
    aiverse::pulse::timed(aiverse::pulse::Phase::Begin, [&] { g_device->beginFrame(S.fbW, S.fbH); });
    if (S.cb.frame) S.cb.frame(*g_device, dt);
    aiverse::pulse::timed(aiverse::pulse::Phase::End, [&] { g_device->endFrame(); });
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
    ++g_testRenderedFrames;
#endif
    if (S.cb.afterFrame) S.cb.afterFrame(*g_device);
}
} // namespace

namespace detail {
// One frame of the window loop's work, for hosts that drive frames themselves (WebXR session loop, X9b).
void runWebFrame() { frame(nullptr); }
void applyFullscreen(bool on) { aiverse_web_fullscreen(on ? 1 : 0, state().cfg.orientation.c_str()); }
void showSoftKeyboard(bool show, const TextInputArea& a) {
    aiverse_web_text_input(show ? 1 : 0, a.x, a.y, a.w, a.h, state().touch ? 1 : 0);
}
} // namespace detail

const char* name() { return "web"; }
void setTitle(const std::string& t) { emscripten_set_window_title(t.c_str()); }

struct WebPluginBackend : plugins::detail::Backend {
    bool available(const std::string& n) override { return aiverse_web_plugin_available(n.c_str()) != 0; }
    void call(const std::string& n, const std::string& m, const std::string& a, uint64_t id) override {
        aiverse_web_plugin_call(n.c_str(), m.c_str(), a.c_str(), double(id)); // ids stay far below 2^53
    }
} g_pluginBackend;

namespace {
std::string urlGraphicsOverride() {
    char buf[32] = {};
    EM_ASM({
        var v = "";
        try { v = new URLSearchParams(location.search).get("gfx") || ""; } catch (e) {}
        stringToUTF8(v.toLowerCase(), $0, $1);
    }, buf, int(sizeof buf));
    return buf;
}
void registerInputCallbacks() {
    emscripten_set_mousedown_callback(kCanvas, nullptr, EM_TRUE, onMouse);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, EM_TRUE, onMouse);
    emscripten_set_mousemove_callback(kCanvas, nullptr, EM_TRUE, onMouse);
    emscripten_set_wheel_callback(kCanvas, nullptr, EM_TRUE, onWheel);
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKey);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKey);
    emscripten_set_touchstart_callback(kCanvas, nullptr, EM_TRUE, onTouch);
    emscripten_set_touchmove_callback(kCanvas, nullptr, EM_TRUE, onTouch);
    emscripten_set_touchend_callback(kCanvas, nullptr, EM_TRUE, onTouch);
    emscripten_set_touchcancel_callback(kCanvas, nullptr, EM_TRUE, onTouch);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, onResize);
}
// WebGL2 context on #canvas. After a WebGPU attempt that already took the canvas, the element is
// replaced by a clone (same id, size, classes) first; input callbacks are then registered again.
bool createWebGLContext() {
    if (g_canvasHasWebGPU) {
        EM_ASM({
            var old = document.querySelector("#canvas");
            if (!old) return;
            var fresh = old.cloneNode(false);
            old.parentNode.replaceChild(fresh, old);
            if (typeof Module !== "undefined") Module.canvas = fresh;
        });
        g_canvasHasWebGPU = false;
        registerInputCallbacks();
    }
    EmscriptenWebGLContextAttributes a;
    emscripten_webgl_init_context_attributes(&a);
    a.majorVersion = 2; a.minorVersion = 0;
    // Single-sample backbuffer, as on native platforms and the WebGPU canvas: with an active PRISMA the scene
    // is drawn offscreen and only the final composite reaches the canvas, so a 4x MSAA canvas smoothed no
    // 3D edge and cost GPU time on GPU-bound devices (PowerVR GE8320, Apple A16 on WebGL2).
    a.depth = EM_TRUE; a.antialias = EM_FALSE; a.alpha = EM_FALSE;
    g_ctx = emscripten_webgl_create_context(kCanvas, &a);
    if (g_ctx <= 0) { emscripten_log(EM_LOG_ERROR, "WebGL2 is not available"); return false; }
    emscripten_webgl_make_context_current(g_ctx);
    emscripten_set_webglcontextlost_callback(kCanvas,nullptr,EM_TRUE,onWebGLContextLost);
    emscripten_set_webglcontextrestored_callback(kCanvas,nullptr,EM_TRUE,onWebGLContextRestored);
    return true;
}
} // namespace

int run(const AppConfig& cfg, AppCallbacks cb) {
    auto& S = state();
    // Never dispatch input into a client between shutdown and re-init.
    if (cb.event) {
        cb.event = [event = std::move(cb.event)](const Event& e) {
            if (g_initialized && !g_contextLost) event(e);
        };
    }
    S.cfg = cfg; S.cb = std::move(cb);
    S.contentRoot = "/content";
    S.userDir = "/user";
    // Phones and tablets are known before init, so the first quality defaults already use the mobile
    // tiers. A touch laptop has a fine primary pointer: it stays a desktop until its first touch event.
    if (EM_ASM_INT({ return navigator.maxTouchPoints > 0 && matchMedia("(pointer: coarse)").matches ? 1 : 0; }))
        S.touch = true;
    mobileCanvas = S.touch;
    updateSize();
    aiverse_web_clipboard_init();
    aiverse_web_plugins_init();
    plugins::detail::setBackend(&g_pluginBackend);

    g_wantWebGPU = wantWebGPU(cfg, urlGraphicsOverride());
    g_webGPUExplicit = webGPUAskedExplicitly(cfg, urlGraphicsOverride());
    if (!g_wantWebGPU && !createWebGLContext()) return 1;
    registerInputCallbacks();

    // userDataDir lives in IndexedDB (IDBFS). The game starts after the saved files are loaded, so
    // init() sees settings from the last visit; writes are flushed every few seconds and when the
    // page is hidden or closed (syncUserData() flushes right away).
    aiverse_web_storage_init(S.userDir.c_str());
    return 0; // main returns; the runtime stays alive (EXIT_RUNTIME=0) and aiverse_web_start runs the loop
}

namespace {
// Device is ready (WebGPU or WebGL2): initialise the app once and start the loop.
void startWithDevice(std::unique_ptr<gfx::Device> device) {
    auto& S = state();
    g_device = std::move(device);
    if (!g_device) {
        emscripten_log(EM_LOG_ERROR,"AIVERSE: unable to initialize graphics device");
        return;
    }
    if (mobileCanvas) updateSize();
    if (S.cb.init) S.cb.init(*g_device);
    g_initialized = true;
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
    ++g_testDeviceGeneration;
#endif
}
std::unique_ptr<gfx::Device> webGLFallbackDevice() {
    if (!g_ctx || g_canvasHasWebGPU) { if (!createWebGLContext()) return nullptr; }
    emscripten_webgl_make_context_current(g_ctx);
    return gfx::createGLDevice(gfx::Backend::GLES3);
}
// Asks the browser for a WebGPU device; on refusal falls back to WebGL2 on the same (or a fresh) canvas.
void requestWebGPUThen(bool startLoop) {
    g_webgpuRequestPending = true;
    const bool asked = gfx::requestWebGPUDevice(kCanvas, [startLoop](std::unique_ptr<gfx::Device> device, const std::string& error) {
        g_webgpuRequestPending = false;
        if (device) {
            g_canvasHasWebGPU = true;
            startWithDevice(std::move(device));
        } else {
            emscripten_log(EM_LOG_WARN, "AIVERSE: %s; using WebGL2", error.c_str());
            startWithDevice(webGLFallbackDevice());
        }
        if (startLoop) emscripten_set_main_loop_arg(frame, nullptr, 0, EM_FALSE);
    }, g_webGPUExplicit ? gfx::WebGPUAdapterFilter{} : gfx::WebGPUAdapterFilter{&webGPUAutoPrefersWebGL2});
    if (!asked) {
        g_webgpuRequestPending = false;
        emscripten_log(EM_LOG_WARN, "AIVERSE: WebGPU is not available in this browser; using WebGL2");
        startWithDevice(webGLFallbackDevice());
        if (startLoop) emscripten_set_main_loop_arg(frame, nullptr, 0, EM_FALSE);
    }
}
} // namespace

void startAfterStorage() {
    if (g_wantWebGPU) { requestWebGPUThen(true); return; }
    // Storage may finish while the initial context is unavailable. Let
    // the restore path create the first device and initialise the app once.
    if (g_contextLost || g_contextRestorePending) {
        emscripten_set_main_loop_arg(frame, nullptr, 0, EM_FALSE);
        return;
    }
    startWithDevice(gfx::createGLDevice(gfx::Backend::GLES3));
    if (!g_device) return;
    emscripten_set_main_loop_arg(frame, nullptr, 0, EM_FALSE);
}

void syncUserData() { aiverse_web_storage_sync(); }

std::string clipboardText() { return state().clipboard; }
bool openUrl(const std::string& url) {
    if (!detail::urlAllowed(url)) return false;
    aiverse_web_open_url(url.c_str());
    return true;
}
void setClipboardText(const std::string& s) {
    state().clipboard = s;
    aiverse_web_clipboard_write(s.c_str());
}

} // namespace aiverse::platform

// Called from the hidden input's JS handlers.
extern "C" {
#if defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
EMSCRIPTEN_KEEPALIVE int aiverse_web_test_generation() {
    return int(aiverse::platform::g_testDeviceGeneration);
}
EMSCRIPTEN_KEEPALIVE int aiverse_web_test_frames() {
    return int(aiverse::platform::g_testRenderedFrames);
}
EMSCRIPTEN_KEEPALIVE int aiverse_web_test_losses() {
    return int(aiverse::platform::g_testContextLosses);
}
EMSCRIPTEN_KEEPALIVE int aiverse_web_test_suspended() {
    return aiverse::platform::g_contextLost ? 1 : 0;
}
#endif
EMSCRIPTEN_KEEPALIVE void aiverse_web_char(int cp) {
    aiverse::platform::Event e; e.type = aiverse::platform::EventType::Char; e.codepoint = uint32_t(cp);
    aiverse::platform::detail::dispatch(e);
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_key(int code) {
    if (code == 8) aiverse::platform::detail::dispatchKeyPress(aiverse::platform::Key::Backspace);
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_ended() { aiverse::platform::detail::textInputEndedByUser(); }
EMSCRIPTEN_KEEPALIVE void aiverse_web_keyboard(float h) { aiverse::platform::detail::setKeyboardHeight(h); }
EMSCRIPTEN_KEEPALIVE void aiverse_web_start() { aiverse::platform::startAfterStorage(); }
// Called from JS with strings allocated by stringToNewUTF8: copy, then free.
EMSCRIPTEN_KEEPALIVE void aiverse_web_plugin_reply(double id, int ok, char* text) {
    std::string s = text ? text : "";
    std::free(text);
    aiverse::plugins::detail::completeCall(uint64_t(id), ok != 0, s);
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_plugin_event(char* plugin, char* event, char* data) {
    std::string p = plugin ? plugin : "", e = event ? event : "", d = data ? data : "{}";
    std::free(plugin); std::free(event); std::free(data);
    aiverse::plugins::emit(p, e, d);
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_fullscreen_changed(int on) {
    aiverse::platform::detail::state().fullscreen = on != 0;
    aiverse::platform::Event e; e.type = aiverse::platform::EventType::Resized; aiverse::platform::detail::dispatch(e);
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_clip_begin() { aiverse::platform::g_pasteText.clear(); }
EMSCRIPTEN_KEEPALIVE void aiverse_web_clip_char(int cp) {
    uint32_t c = uint32_t(cp);
    std::string& s = aiverse::platform::g_pasteText;
    if (c < 0x80) s += char(c);
    else if (c < 0x800) { s += char(0xC0 | (c >> 6)); s += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += char(0xE0 | (c >> 12)); s += char(0x80 | ((c >> 6) & 63)); s += char(0x80 | (c & 63)); }
    else { s += char(0xF0 | (c >> 18)); s += char(0x80 | ((c >> 12) & 63)); s += char(0x80 | ((c >> 6) & 63)); s += char(0x80 | (c & 63)); }
}
EMSCRIPTEN_KEEPALIVE void aiverse_web_clip_end() {
    using namespace aiverse::platform;
    detail::state().clipboard = g_pasteText;
    Event e; e.type = EventType::KeyDown; e.key = Key::V; e.mods = g_pasteMods; detail::dispatch(e);
    e.type = EventType::KeyUp; detail::dispatch(e);
}
}

int main(int argc, char** argv) { return aiverseMain(argc, argv); }
