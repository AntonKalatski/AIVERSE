// REEL web camera probe (tests/video/web/camera_probe.sh): opens the default camera through CameraCapture (web
// backend, getUserMedia) and prints the first frames; camera_probe.cjs drives it in headless Chromium.
#include "engine/video/CameraCapture.h"
#include <emscripten/emscripten.h>
#include <cstdio>
using namespace aiverse::video;
static CameraCapture cam;
static int frames = 0, polls = 0;
static void tick() {
    VideoFrame f;
    ++polls;
    if (cam.latest(f)) {
        ++frames;
        if (frames == 1 || frames == 30) {
            f.makeRgba();
            uint64_t sum = 0; for (auto p : f.rgba) sum += (p & 255) + ((p >> 8) & 255) + ((p >> 16) & 255);
            std::printf("FRAME %d %dx%d backend=%s device=%s mean=%llu\n", frames, f.width, f.height, std::string(cam.backend()).c_str(), cam.device().c_str(), (unsigned long long)(sum / (f.rgba.size() * 3)));
        }
    }
    if (!cam.error().empty()) { std::printf("ERROR %s\n", cam.error().c_str()); emscripten_cancel_main_loop(); }
    if (frames >= 30) {
        auto list = listCameras();
        std::printf("LIST %zu%s%s\n", list.size(), list.empty() ? "" : " ", list.empty() ? "" : list[0].name.c_str());
        std::printf("DONE frames=%d polls=%d\n", frames, polls);
        emscripten_cancel_main_loop();
    }
}
int main() {
    listCameras();
    std::string e;
    if (!cam.open({.device = "", .width = 640, .height = 480, .fps = 30}, &e)) { std::printf("OPENFAIL %s\n", e.c_str()); return 1; }
    emscripten_set_main_loop(tick, 0, false);
}
