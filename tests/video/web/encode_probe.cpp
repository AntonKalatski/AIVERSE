// REEL web encode probe (tests/video/web/encode_probe.sh): records a 2 s clip through ClipRecorder without threads
// (as the web game client does) with the WebCodecs H.264 + AAC encoders, one picture and 1/30 s of sound per browser
// frame. The picture is a moving gradient with a white flash at 1.0 s; the sound a quiet tone with a click at 1.0 s.
// Writes /clip.mp4 and the pictures it handed over (/ref.rgba) to MEMFS and prints "DONE ..." or "FAIL ...".
// -DREEL_PROBE_REPLAY=1: instant replay instead (10 s kept in memory, saveReplay after the last picture).
// -DREEL_PROBE_RESTART=1: picture-only clip through ClipCapture (as the client records), and a second start() in the
// same frame as stop(), while the first file is still finishing: that start must be refused and the first file must
// still be completed by pumpFinish(). Prints "RESTART ..." lines, then "DONE ..." or "FAIL ...".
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
static ClipConfig probeConfig(const char* path) {
    ClipConfig c;
    c.path = path;
    c.replaySeconds = REEL_PROBE_REPLAY ? 10 : 0;
    c.fps = FPS;
    c.threaded = false;
    c.maxQueuedFrames = 1000;
    c.sampleRate = RATE;
    c.channels = 2;
    return c;
}

#ifndef REEL_PROBE_RESTART
#define REEL_PROBE_RESTART 0
#endif
#if REEL_PROBE_RESTART
#include "engine/video/ClipCapture.h"
#include <string>
// No mixer in this probe (ClipCapture gets audio = nullptr): these are never called, only linked.
namespace aiverse::audio {
bool AudioEngine::running() const { return false; }
int AudioEngine::sampleRate() const { return 0; }
std::shared_ptr<PcmFeed> AudioEngine::outputTap() { return nullptr; }
void AudioEngine::setOutputTapEnabled(bool) {}
}
// A device whose presented frame is the probe picture: ClipCapture::frame asks for it through captureNextFrame.
class ProbeDevice final : public aiverse::gfx::Device {
public:
    aiverse::gfx::DeviceInfo d{};
    std::string error;
    const aiverse::gfx::DeviceInfo& info() const override { return d; }
    const std::string& lastError() const override { return error; }
    aiverse::gfx::BufferHandle createBuffer(const aiverse::gfx::BufferDesc&) override { return {}; }
    void updateBuffer(aiverse::gfx::BufferHandle, const void*, size_t, size_t) override {}
    void destroyBuffer(aiverse::gfx::BufferHandle) override {}
    aiverse::gfx::TextureHandle createTexture(const aiverse::gfx::TextureDesc&) override { return {}; }
    void updateTexture(aiverse::gfx::TextureHandle, int, int, int, int, const void*, int) override {}
    void destroyTexture(aiverse::gfx::TextureHandle) override {}
    aiverse::gfx::ShaderHandle createShader(const aiverse::gfx::ShaderDesc&) override { return {}; }
    void destroyShader(aiverse::gfx::ShaderHandle) override {}
    aiverse::gfx::PipelineHandle createPipeline(const aiverse::gfx::PipelineDesc&) override { return {}; }
    void destroyPipeline(aiverse::gfx::PipelineHandle) override {}
    void beginFrame(int, int) override {}
    void endFrame() override {}
    void beginPass(const aiverse::gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const aiverse::gfx::Rect&) override {}
    void setScissor(const aiverse::gfx::Rect&) override {}
    void setPipeline(aiverse::gfx::PipelineHandle) override {}
    void setVertexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setIndexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setTexture(int, aiverse::gfx::TextureHandle) override {}
    void setUniforms(int, const void*, size_t) override {}
    void draw(uint32_t, uint32_t) override {}
    void drawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
    void captureNextFrame(CaptureFn fn) override {
        auto px = picture(frame);
        ref.write(reinterpret_cast<const char*>(px.data()), std::streamsize(px.size()));
        if (fn) fn(W, H, std::move(px));
    }
};
static ClipCapture cap;
static ProbeDevice dev;
static bool firstFinishing = false, secondRefused = false;

// True when the file has a top-level moov box (the index written last; without it the clip does not play).
static bool hasMoov(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    auto be = [](const unsigned char* p, int n) { uint64_t v = 0; for (int i = 0; i < n; ++i) v = v << 8 | p[i]; return v; };
    for (unsigned char h[16]; f.read(reinterpret_cast<char*>(h), 8);) {
        if (std::string(reinterpret_cast<char*>(h + 4), 4) == "moov") return true;
        uint64_t size = be(h, 4), head = 8;
        if (size == 1) {   // 64-bit size follows (mdat)
            if (!f.read(reinterpret_cast<char*>(h + 8), 8)) return false;
            size = be(h + 8, 8);
            head = 16;
        }
        if (size < head) return false;   // 0: runs to the end of the file (an mdat never closed)
        f.seekg(std::streamoff(size - head), std::ios::cur);
    }
    return false;
}

static void restartTick() {
    if (!stopping) {
        cap.frame(dev, int64_t(frame) * 1000000 / FPS);
        if (++frame < FRAMES) return;
        ref.close();
        ClipStatus first;
        cap.stop(&first);
        firstFinishing = !first.finished;
        std::string err;
        secondRefused = !cap.start(probeConfig("/clip2"), nullptr, &err);
        std::printf("RESTART first finishing after stop=%d, second start %s%s\n", firstFinishing ? 1 : 0,
                    secondRefused ? "refused: " : "accepted", err.c_str());
        if (!secondRefused) cap.stop();   // no pictures: the second clip ends at once
        stopping = true;
        return;
    }
    ClipStatus s;
    if (!cap.pumpFinish(&s)) return;
    emscripten_cancel_main_loop();
    const std::string path = "/clip.mp4";
    const bool moov = hasMoov(path);
    std::string err;
    const bool third = cap.start(probeConfig("/clip3"), nullptr, &err);
    if (third) cap.stop();
    std::printf("RESTART first file moov=%d, start after finishing %s%s\n", moov ? 1 : 0, third ? "accepted" : "refused: ", err.c_str());
    if (!firstFinishing) { std::printf("FAIL the first clip finished inside stop(): no finishing window to test\n"); return; }
    if (!secondRefused) { std::printf("FAIL a start while the first clip was finishing replaced it (first file moov=%d)\n", moov ? 1 : 0); return; }
    if (!moov || !third || !s.ok) { std::printf("FAIL first clip %s, start after finishing %s\n", s.ok && moov ? "ok" : "incomplete", third ? "ok" : "refused"); return; }
    std::printf("DONE path=%s video=%s/%s frames=%llu dropped=%llu %dx%d bytes=%llu\n", s.path.c_str(), s.videoBackend.c_str(),
                std::string(codecName(s.videoCodec)).c_str(), (unsigned long long)s.frames, (unsigned long long)s.dropped, s.width,
                s.height, (unsigned long long)s.bytes);
}
#endif

static void tick() {
    // The browser answers "can you encode H.264 / AAC" asynchronously when the page loads; a game starts recording
    // much later, so give it a few frames here too.
    if (waitTicks < REEL_PROBE_WAIT) { if (++waitTicks == REEL_PROBE_WAIT && !startRecording()) emscripten_cancel_main_loop(); return; }
#if REEL_PROBE_RESTART
    return restartTick();
#endif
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
    std::string err;
#if REEL_PROBE_RESTART
    if (!cap.start(probeConfig("/clip"), nullptr, &err)) { std::printf("FAIL start %s\n", err.c_str()); return false; }
    const auto s = cap.status();
#else
    if (!rec.start(probeConfig(REEL_PROBE_REPLAY ? "" : "/clip"), &err)) { std::printf("FAIL start %s\n", err.c_str()); return false; }
    const auto s = rec.status();
#endif
    std::printf("OPEN video=%s audio=%s path=%s\n", s.videoBackend.c_str(), s.audioBackend.c_str(), s.path.c_str());
    ref.open("/ref.rgba", std::ios::binary);
    return true;
}

int main() { emscripten_set_main_loop(tick, 0, false); }
