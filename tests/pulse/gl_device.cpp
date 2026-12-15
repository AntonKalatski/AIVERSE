// macOS core GL or Linux EGL/GLES3 offscreen, no visible window.
#include "device_timing.h"
#include "engine/gfx/gl/GLApi.h"

#if defined(__APPLE__)
#include <OpenGL/OpenGL.h>
#elif defined(__linux__)
#include <EGL/egl.h>
#else
#error "Run this fixture on macOS or Linux"
#endif

namespace {
struct Context {
#if defined(__APPLE__)
    CGLPixelFormatObj format = nullptr;
    CGLContextObj ctx = nullptr;
    bool open() {
        const CGLPixelFormatAttribute attributes[] = {kCGLPFAOpenGLProfile,
            CGLPixelFormatAttribute(kCGLOGLPVersion_GL4_Core), kCGLPFAAccelerated, CGLPixelFormatAttribute(0)};
        GLint count = 0;
        if (CGLChoosePixelFormat(attributes, &format, &count) || !format ||
            CGLCreateContext(format, nullptr, &ctx) || !ctx || CGLSetCurrentContext(ctx)) return false;
        GLint bits = 0, accelerated = 0;
        glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &bits);
        if (CGLDescribePixelFormat(format, 0, kCGLPFAAccelerated, &accelerated)) return false;
        std::printf("accelerated=%d elapsedBits=%d\n", accelerated, bits);
        return accelerated && bits > 0 && glGetError() == GL_NO_ERROR;
    }
    ~Context() {
        CGLSetCurrentContext(nullptr);
        if (ctx) CGLReleaseContext(ctx);
        if (format) CGLReleasePixelFormat(format);
    }
#else
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext ctx = EGL_NO_CONTEXT;
    bool open() {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr) ||
            !eglBindAPI(EGL_OPENGL_ES_API)) return false;
        const EGLint attr[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                               EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLConfig config = nullptr;
        EGLint count = 0;
        if (!eglChooseConfig(display, attr, &config, 1, &count) || count != 1) return false;
        const EGLint pbuffer[] = {EGL_WIDTH, 32, EGL_HEIGHT, 32, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, pbuffer);
        const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        ctx = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
        return ctx != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE && eglMakeCurrent(display, surface, surface, ctx);
    }
    ~Context() {
        if (display == EGL_NO_DISPLAY) return;
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (ctx != EGL_NO_CONTEXT) eglDestroyContext(display, ctx);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglTerminate(display);
    }
#endif
};
} // namespace

int main(int argc, char** argv) {
    using namespace aiverse;
    Context context;
    if (!context.open()) return pulse_test::fail("offscreen GL context or timer");
#if defined(__APPLE__)
    auto device = gfx::createGLDevice(gfx::Backend::GL33);
    const char* backend = "gl33";
    const char* kind = "accelerated";
#else
    auto device = gfx::createGLDevice(gfx::Backend::GLES3);
    const char* backend = "gles3";
    const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const std::string_view name = renderer ? renderer : "";
    const char* kind = name.find("llvmpipe") != name.npos || name.find("softpipe") != name.npos
        ? "software" : "unknown";
#endif
    if (!device || glGetError() != GL_NO_ERROR) return pulse_test::fail("GL device");
    const int result = pulse_test::run(*device, backend, kind, argc, argv);
    device.reset();
    return glGetError() == GL_NO_ERROR ? result : pulse_test::fail("GL error");
}
