// REEL web encode probe (tests/video/web/encode_probe.sh): records a 2 s clip through ClipRecorder without threads
// (as the web game client does) with the WebCodecs H.264 + AAC encoders, one picture and 1/30 s of sound per browser
// frame. The picture is a moving gradient with a white flash at 1.0 s; the sound a quiet tone with a click at 1.0 s.
// Writes /clip.mp4 and the pictures it handed over (/ref.rgba) to MEMFS and prints "DONE ..." or "FAIL ...".
// -DREEL_PROBE_REPLAY=1: instant replay instead (10 s kept in memory, saveReplay after the last picture).
#include "engine/video/ClipRecorder.h"
#include <emscripten/emscripten.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>
using namespace aiverse::video;

static ClipRecorder rec;
static std::ofstream ref;
static int frame = 0;
static bool stopping = false;
constexpr int W = 320, H = 180, FPS = 30, FRAMES = 60, RATE = 48000;

static std::vector<uint8_t> picture(int i) {
    std::vector<uint8_t> px(size_t(W) * H * 4);
    const bool flash = i == FPS;   // 1.0 s
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t* p = px.data() + (size_t(y) * W + x) * 4;
            p[0] = flash ? 255 : uint8_t((x * 255 / W + i * 4) & 255);
            p[1] = flash ? 255 : uint8_t(y * 255 / H);
            p[2] = flash ? 255 : 64;
            p[3] = 255;
        }
    return px;
}

#ifndef REEL_PROBE_REPLAY
#define REEL_PROBE_REPLAY 0
#endif
static bool replayAsked = false;
#ifndef REEL_PROBE_WAIT
#define REEL_PROBE_WAIT 30   // 1: start before the support answer is in (checks the run-time fallback to PCM)
#endif
static int waitTicks = 0;
static bool startRecording();
static void tick() {
    // The browser answers "can you encode H.264 / AAC" asynchronously when the page loads; a game starts recording
    // much later, so give it a few frames here too.
    if (waitTicks < REEL_PROBE_WAIT) { if (++waitTicks == REEL_PROBE_WAIT && !startRecording()) emscripten_cancel_main_loop(); return; }
    if (!stopping) {
        const int perFrame = RATE / FPS;
        std::vector<float> pcm(size_t(perFrame) * 2);
        for (int s = 0; s < perFrame; ++s) {
            const int f = frame * perFrame + s;
            const bool click = f >= RATE && f < RATE + RATE / 200;
            const float v = click ? 0.9f : float(0.05 * std::sin(2 * 3.14159265 * 220 * f / RATE));
            pcm[size_t(s) * 2] = v; pcm[size_t(s) * 2 + 1] = v;   // same sign: the check folds to mono
        }
        rec.pushSound(pcm);
        auto px = picture(frame);
        ref.write(reinterpret_cast<const char*>(px.data()), std::streamsize(px.size()));
        if (!rec.pushFrame(W, H, std::move(px), int64_t(frame) * 1000000 / FPS)) std::printf("NOTE picture %d not taken\n", frame);
        rec.pump();
        if (++frame == FRAMES) {
            ref.close();
            if (REEL_PROBE_REPLAY) replayAsked = rec.saveReplay("/clip");
            else rec.stop();
            stopping = true;
        }
        return;
    }
    rec.pump();
    if (REEL_PROBE_REPLAY) {
        const ReplayStatus r = rec.replayStatus();
        if (!replayAsked || r.saved == 0) {
            if (!replayAsked) { emscripten_cancel_main_loop(); std::printf("FAIL saveReplay refused\n"); }
            return;
        }
        rec.stop();
        emscripten_cancel_main_loop();
        if (!r.ok) { std::printf("FAIL replay %s\n", r.error.c_str()); return; }
        std::printf("DONE path=%s replay frames=%llu duration=%.3f bytes=%llu\n", r.path.c_str(), (unsigned long long)r.frames,
                    double(r.durationUs) / 1e6, (unsigned long long)r.bytes);
        return;
    }
    if (!rec.finished()) return;
    const ClipStatus s = rec.status();
    emscripten_cancel_main_loop();
    if (!s.ok) { std::printf("FAIL %s\n", s.error.c_str()); return; }
    std::printf("DONE path=%s video=%s/%s audio=%s/%s frames=%llu dropped=%llu %dx%d bytes=%llu\n", s.path.c_str(), s.videoBackend.c_str(),
                std::string(codecName(s.videoCodec)).c_str(), s.audioBackend.c_str(), std::string(codecName(s.audioCodec)).c_str(),
                (unsigned long long)s.frames, (unsigned long long)s.dropped, s.width, s.height, (unsigned long long)s.bytes);
}

static bool startRecording() {
    ClipConfig c;
    c.path = REEL_PROBE_REPLAY ? "" : "/clip";
    c.replaySeconds = REEL_PROBE_REPLAY ? 10 : 0;
    c.fps = FPS;
    c.threaded = false;
    c.maxQueuedFrames = 1000;
    c.sampleRate = RATE;
    c.channels = 2;
    std::string err;
    if (!rec.start(c, &err)) { std::printf("FAIL start %s\n", err.c_str()); return false; }
    const auto s = rec.status();
    std::printf("OPEN video=%s audio=%s path=%s\n", s.videoBackend.c_str(), s.audioBackend.c_str(), s.path.c_str());
    ref.open("/ref.rgba", std::ios::binary);
    return true;
}

int main() { emscripten_set_main_loop(tick, 0, false); }
