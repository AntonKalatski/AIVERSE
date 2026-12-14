// AR device probe in the game client (roadmap xr-ar X8b/X8d). Compiled only with CMake AIVERSE_AR_PROBE=ON (together
// with AIVERSE_ARKIT on iOS or AIVERSE_ARCORE on Android): starts engine/xr/ArProbe.h on the first frame, logs its
// summary to the device console and draws the camera picture behind the game's scene (ArCameraBackground).
// A device check, not a game feature: the game itself keeps running as usual.
#include "engine/platform/Platform.h"
#include "engine/render/Renderer3D.h"
#include "engine/xr/ArCameraBackground.h"
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArProbe.h"

#include <cstdio>
#include <memory>
#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace aiverse::client {
namespace {
std::unique_ptr<xr::ArProbe> g_probe;
xr::ArCameraBackground g_background;
bool g_backgroundReady = false;
int g_viewW = 0, g_viewH = 0;
} // namespace

void clientArProbeFrame(double dt) {
    if (!g_probe) {
        std::string why;
        auto backend = xr::makeNativeArBackend(&why);
        if (backend) {
            g_viewW = platform::framebufferWidth();
            g_viewH = platform::framebufferHeight();
            xr::nativeArSetDisplay(*backend, 0, g_viewW, g_viewH);
        }
        g_probe = std::make_unique<xr::ArProbe>(std::move(backend), [](const std::string& line) {
#if defined(__ANDROID__)
            __android_log_print(ANDROID_LOG_INFO, "aiverse-ar", "%s", line.c_str());
#else
            std::fprintf(stderr, "%s\n", line.c_str());
            std::fflush(stderr);
#endif
        }, why);
    }
    g_probe->frame(dt);
}

// After Renderer3D::beginScene: the camera picture as the first opaque draw.
void clientArProbeDraw(gfx::Device& dev, render::Renderer3D& r) {
    if (!g_probe || !g_probe->started()) return;
    auto* session = const_cast<xr::ArSession*>(g_probe->session());
    if (!session) return;
    if (!g_backgroundReady) g_backgroundReady = g_background.init(dev);
    if (!g_backgroundReady) return;
    if (const int w = platform::framebufferWidth(), h = platform::framebufferHeight(); w != g_viewW || h != g_viewH) {
        g_viewW = w; g_viewH = h;
        if (session->backend()) xr::nativeArSetDisplay(*session->backend(), 0, w, h);
    }
    xr::ArCameraImage img;
    if (session->cameraImage(img)) g_background.upload(dev, img);
    g_background.draw(r);
}

} // namespace aiverse::client
