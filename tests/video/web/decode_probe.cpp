// REEL web decode probe (tests/video/web/decode_probe.sh): plays an embedded H.264 clip through VideoFrameReader with
// the WebCodecs backend (asynchronous: pictures arrive between browser frames) and compares every picture with the
// reference RGBA decoded by ffmpeg (tolerance: the browser converts colour itself). Prints "DONE frames=N order=ok minPsnr=X" or "FAIL ...".
#include "engine/video/VideoFrameReader.h"
#include <emscripten/emscripten.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
using namespace aiverse::video;
static VideoFrameReader reader;
static std::vector<uint8_t> ref;
static int frames = 0, waits = 0;
static int64_t lastPts = -1;
static bool ordered = true;
static double minPsnr = 1e9;
static void tick() {
    VideoFrame f;
    for (int i = 0; i < 4; ++i) {
        if (!reader.next(f)) {
            if (reader.waiting()) { ++waits; return; }
            if (!reader.error().empty()) std::printf("FAIL %s\n", reader.error().c_str());
            else if (frames != 45 || !ordered || minPsnr < 35) std::printf("FAIL frames=%d (45 expected) order=%s minPsnr=%.1f (35 dB floor)\n", frames, ordered ? "ok" : "bad", minPsnr);
            else std::printf("DONE frames=%d order=%s minPsnr=%.1f waits=%d backend=%s\n", frames, ordered ? "ok" : "bad", minPsnr, waits,
                             std::string(reader.videoBackend()).c_str());
            emscripten_cancel_main_loop();
            return;
        }
        if (f.ptsUs <= lastPts) ordered = false;
        lastPts = f.ptsUs;
        const size_t px = size_t(f.width) * size_t(f.height), at = size_t(frames) * px * 4;
        if (at + px * 4 <= ref.size()) {
            double se = 0;
            const auto* p = reinterpret_cast<const uint8_t*>(f.rgba.data());
            for (size_t k = 0; k < px * 4; ++k) if (k % 4 != 3) { const double d = double(p[k]) - ref[at + k]; se += d * d; }
            const double mse = se / double(px * 3);
            minPsnr = std::min(minPsnr, mse > 0 ? 10 * std::log10(255.0 * 255.0 / mse) : 99.0);
        }
        ++frames;
    }
}
int main() {
    std::ifstream r("/ref.rgba", std::ios::binary);
    ref.assign(std::istreambuf_iterator<char>(r), {});
    std::string e;
    if (!reader.open("/clip.mp4", &e)) { std::printf("FAIL open %s\n", e.c_str()); return 1; }
    std::printf("OPEN backend=%s %dx%d\n", std::string(reader.videoBackend()).c_str(), reader.width(), reader.height());
    emscripten_set_main_loop(tick, 0, false);
}
