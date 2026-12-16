// Standalone WebGL2 host. Keep one view and redraw only on settings changes.
#include "engine/gfx/gl/GlExternalBlit.h"
#include "engine/render/CameraHdrResolve.h"
#include "engine/render/MobileGlslPolicy.h"
#include "engine/render/PhysicalSky.h"
#include "engine/render/Renderer3D.h"
#include <emscripten/html5.h>
#include <emscripten/emscripten.h>
#include <cstdio>

using namespace aiverse;
using namespace aiverse::render;

namespace {
constexpr int width = 640, height = 360;
struct SkyView {
    std::unique_ptr<gfx::Device> device;
    PhysicalSky sky;
    CameraHdrResolve resolve;
    gfx::TextureHandle scene, depth, hdr, scratch, display;
    gfx::BufferHandle triangle;

    bool init() {
        EmscriptenWebGLContextAttributes attrs;
        emscripten_webgl_init_context_attributes(&attrs);
        attrs.majorVersion = 2;
        attrs.alpha = attrs.antialias = false;
        attrs.preserveDrawingBuffer = true;
        const auto context = emscripten_webgl_create_context("#sky", &attrs);
        if (context <= 0 || emscripten_webgl_make_context_current(context) != EMSCRIPTEN_RESULT_SUCCESS)
            return false;
        device = gfx::createGLDevice(gfx::Backend::GLES3);
        if (!device || !device->supports(gfx::PixelFormat::RGBA16F)) return false;
        auto target = [&](gfx::PixelFormat format) {
            gfx::TextureDesc t;
            t.width = width;
            t.height = height;
            t.renderTarget = true;
            t.format = format;
            t.filter = gfx::Filter::Nearest;
            return device->createTexture(t);
        };
        scene = target(gfx::PixelFormat::RGBA16F);
        depth = target(gfx::PixelFormat::Depth);
        hdr = target(gfx::PixelFormat::RGBA16F);
        scratch = target(gfx::PixelFormat::Depth);
        display = target(gfx::PixelFormat::RGBA8);
        const float verts[] = {-1,-1, 3,-1, -1,3};
        triangle = device->createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable,
                                         sizeof(verts), verts, "sky triangle"});
        return scene.valid() && depth.valid() && hdr.valid() && scratch.valid() &&
               display.valid() && triangle.valid() && resolve.init(*device);
    }

    int draw(int quality, bool rays, float elevation, float cover) {
        auto& d = *device;
        PhysicalSkySettings settings;
        settings.enabled = true;
        settings.godRays = rays;
        settings.coverage = cover;
        settings.moonPhase = .5f;
        PostFrame frame;
        frame.width = width;
        frame.height = height;
        frame.cameraPos = {0, 1.8f, 0};
        frame.viewProj = mat4::perspective(1.f, float(width)/height, .1f, 40000.f, false) *
                         mat4::lookAt(frame.cameraPos, {0, 2.27f, -1}, {0, 1, 0});
        const float a = elevation * .01745329252f;
        frame.lighting.sunDir = {std::sin(.42f)*std::cos(a), std::sin(a), -std::cos(.42f)*std::cos(a)};
        frame.lighting.sunColor = {1, .92f, .84f};
        frame.lighting.sunIntensity = 1;

        d.beginFrame(width, height);
        gfx::PassDesc clear;
        clear.colorTarget = scene;
        clear.depthTarget = depth;
        d.beginPass(clear);
        d.endPass();
        const bool ok = sky.draw(d, frame, settings, quality, 12, scene, depth, hdr, scratch, triangle)
            && resolve.render(hdr, display, width, height, {std::clamp(-elevation * .4f, 0.f, 7.f)})
            && gfx::blitGlColorToFramebuffer(d, display, 0, 0, 0, width, height);
        d.endFrame();
        if (!ok || !d.gpuHealthy()) {
            std::fprintf(stderr, "PhysicalSky: %s %s\n", sky.lastError().c_str(), d.lastError().c_str());
            return 0;
        }
        const auto limit = render::detail::physicalSkyMobileLimit(render::detail::mobileGlslBackend(d), rays, quality);
        return limit.quality == 1 && !limit.godRays ? 1 : 0;
    }
};
}

extern "C" EMSCRIPTEN_KEEPALIVE int drawSky(int quality, int rays, float elevation, float cover) {
    static SkyView view;
    static const bool ready = view.init();
    return ready ? view.draw(quality, rays != 0, elevation, cover) : 0;
}
