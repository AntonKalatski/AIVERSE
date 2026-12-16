// REEL stage V4: clip recording (engine/video/ClipRecorder.h) and the mixer output tap (AudioEngine::outputTap).
// Checks: clip size rules, 2x2 halving, a recorded clip read back (tracks, length, pictures, sound), picture/sound
// sync (a white flash and a click at the same instant land together), sound before the first picture trimmed,
// silence padding, dropped pictures when the worker is behind, threaded == unthreaded output, the audio tap, and the
// platform H.264/AAC encoders where the build has them (stage V4b; skipped with only the built-in codecs).
//   aiverse_video_clip_test --require-mp4           require H.264 and AAC in both recorded outputs
//   aiverse_video_clip_test                         unit checks
//   aiverse_video_clip_test --record <out> <seconds>   writes a synthetic clip (moving pattern, flash + click each
//                                                      second) through ClipRecorder and prints its status as JSON
#include "engine/audio/Audio.h"
#include "engine/audio/AudioFeed.h"
#include "engine/video/ClipRecorder.h"
#include "engine/video/Mp4.h"
#include "engine/video/VideoFrameReader.h"
#include "engine/video/VideoPlayer.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace aiverse::video;
namespace fs = std::filesystem;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

constexpr double kPi = 3.14159265358979323846;

// Moving gradient; frames whose time is within half a frame of a whole second are white (the flash).
std::vector<uint8_t> picture(int w, int h, int64_t us, int fps) {
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    const int64_t frameUs = 1000000 / fps;
    const bool flash = us >= frameUs / 2 && (us + frameUs / 2) % 1000000 < frameUs;
    const int shift = int(us / 10000);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = px.data() + (size_t(y) * size_t(w) + size_t(x)) * 4;
            p[0] = flash ? 255 : uint8_t((x + shift) * 255 / std::max(1, w));
            p[1] = flash ? 255 : uint8_t(y * 255 / std::max(1, h));
            p[2] = flash ? 255 : 64;
            p[3] = 255;
        }
    return px;
}

// Quiet 220 Hz tone with a full-scale 5 ms click at every whole second (not at 0).
void sound(std::vector<float>& out, uint64_t firstFrame, size_t frames, uint32_t rate) {
    out.resize(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        const uint64_t f = firstFrame + i;
        const uint64_t inSecond = f % rate;
        const bool click = f >= rate && inSecond < rate / 200;
        const float v = click ? 0.9f : float(0.05 * std::sin(2 * kPi * 220 * double(f) / rate));
        out[i * 2] = v; out[i * 2 + 1] = -v;
    }
}

// The unit checks pin the built-in codecs (byte-exact, the same on every platform); testPlatform takes the defaults.
ClipConfig builtinConfig() {
    ClipConfig c;
    c.video = Codec::Mjpeg;
    c.audio = Codec::PcmS16LE;
    return c;
}

struct Recorded {
    ClipStatus status;
    std::string path;
};

// Feeds `seconds` of a 60 Hz host: a picture each host frame (the recorder takes what is due), sound per frame.
Recorded record(const std::string& path, double seconds, int w, int h, ClipConfig cfg, int64_t pictureStartUs = 0,
                bool realTime = false) {
    cfg.path = path;
    ClipRecorder r;
    std::string err;
    Recorded out;
    if (!r.start(cfg, &err)) { std::fprintf(stderr, "  start: %s\n", err.c_str()); out.status.ok = false; return out; }
    const int hostFps = 60;
    const uint64_t perFrame = cfg.sampleRate / hostFps;
    std::vector<float> pcm;
    uint64_t soundFrames = 0;
    for (int i = 0; double(i) < seconds * hostFps; ++i) {
        const int64_t t = int64_t(i) * 1000000 / hostFps;
        if (cfg.sound) { sound(pcm, soundFrames, perFrame, cfg.sampleRate); r.pushSound(pcm); soundFrames += perFrame; }
        if (t >= pictureStartUs && r.frameDue(t)) r.pushFrame(w, h, picture(w, h, t, cfg.fps), t);
        r.pump();
        if (realTime) std::this_thread::sleep_for(std::chrono::microseconds(1000000 / hostFps));
    }
    r.stop(&out.status);
    out.path = out.status.path;
    return out;
}

void testClipSize() {
    int w, h, n;
    clipSize(1920, 1080, 1920, 1080, w, h, n); CHECK(w == 1920 && h == 1080 && n == 0);
    clipSize(3840, 2160, 1920, 1080, w, h, n); CHECK(w == 1920 && h == 1080 && n == 1);
    clipSize(2560, 1600, 1920, 1080, w, h, n); CHECK(w == 1280 && h == 800 && n == 1);
    clipSize(1921, 1081, 1920, 1080, w, h, n); CHECK(w == 960 && h == 540 && n == 1);   // ceil(1921/2)=961 -> even 960
    clipSize(641, 361, 1920, 1080, w, h, n); CHECK(w == 640 && h == 360 && n == 0);
    clipSize(5120, 2880, 1280, 720, w, h, n); CHECK(w == 1280 && h == 720 && n == 2);
    clipSize(1, 1, 1920, 1080, w, h, n); CHECK(w == 0 && h == 0);
}

void testHalve() {
    // 3x3 -> 2x2 with the last column/row repeated.
    const std::vector<uint32_t> in = {0x00000000u, 0x04040404u, 0x08080808u,
                                      0x0c0c0c0cu, 0x10101010u, 0x14141414u,
                                      0x18181818u, 0x1c1c1c1cu, 0x20202020u};
    std::vector<uint32_t> out;
    CHECK(rgbaHalve(in, 3, 3, out));
    CHECK(out.size() == 4);
    CHECK(out[0] == 0x08080808u);                 // (0+4+12+16+2)>>2 = 8
    CHECK(out[1] == 0x0e0e0e0eu);                 // (8+8+20+20+2)>>2 = 14
    CHECK(out[2] == 0x1a1a1a1au);                 // (24+28+24+28+2)>>2 = 26
    CHECK(out[3] == 0x20202020u);
    CHECK(halvePixel(0xff000001u, 0xff000002u, 0xff000002u, 0xff000002u) == 0xff000002u);   // (1+2+2+2+2)>>2 = 2
    CHECK(!rgbaHalve(in, 4, 3, out));
}

double brightness(const VideoFrame& f) {
    double s = 0;
    for (uint32_t p : f.rgba) s += double(p & 255u) + double((p >> 8) & 255u) + double((p >> 16) & 255u);
    return s / (3.0 * double(f.rgba.size()));
}

void checkClip(const Recorded& rec, int w, int h, double seconds, bool withSound) {
    CHECK(rec.status.ok && rec.status.finished);
    if (!rec.status.ok) { std::fprintf(stderr, "  record: %s\n", rec.status.error.c_str()); return; }
    CHECK(fs::path(rec.path).extension() == ".mov");   // built-in codecs
    CHECK(rec.status.width == w && rec.status.height == h);
    CHECK(rec.status.bytes == fs::file_size(rec.path));
    FileSource src;
    CHECK(src.open(rec.path));
    std::string err;
    auto movie = readMovie(src, &err);
    CHECK(movie.has_value());
    if (!movie) { std::fprintf(stderr, "  read: %s\n", err.c_str()); return; }
    const Track* v = movie->firstTrack(TrackKind::Video);
    const Track* a = movie->firstTrack(TrackKind::Audio);
    CHECK(v && v->codec == Codec::Mjpeg && v->width == w && v->height == h);
    CHECK(bool(a) == withSound);
    if (!v) return;
    CHECK(v->samples.size() == rec.status.frames);
    const double vSec = double(v->toMicroseconds(int64_t(v->duration))) / 1e6;
    CHECK(std::fabs(vSec - seconds) < 0.05);
    if (a) {
        CHECK(a->codec == Codec::PcmS16LE && a->sampleRate == 48000 && a->channels == 2);
        const double aSec = double(a->duration) / a->sampleRate;
        CHECK(std::fabs(aSec - vSec) < 0.03);   // trimmed / padded to the picture
        if (std::fabs(aSec - vSec) >= 0.03) std::fprintf(stderr, "  video %.3f s, audio %.3f s\n", vSec, aSec);
    }
}

// The flash picture and the click must land at the same clip time.
void checkSync(const Recorded& rec, double expectSec) {
    VideoFrameReader rd;
    std::string err;
    CHECK(rd.open(rec.path, &err));
    double flashUs = -1, best = 0;
    VideoFrame f;
    while (rd.next(f)) {
        f.makeRgba();
        const double b = brightness(f);
        if (b > best) { best = b; flashUs = double(f.ptsUs); }
    }
    CHECK(best > 240);
    FileSource src;
    src.open(rec.path);
    auto movie = readMovie(src);
    const Track* a = movie ? movie->firstTrack(TrackKind::Audio) : nullptr;
    CHECK(a);
    if (!a) return;
    // First full-scale sample of the left channel.
    double clickSec = -1;
    uint64_t frame = 0;
    std::vector<uint8_t> bytes;
    for (const Sample& s : a->samples) {
        readSample(src, s, bytes);
        for (size_t i = 0; i + 3 < bytes.size() && clickSec < 0; i += 4, ++frame) {
            const int16_t l = int16_t(uint16_t(bytes[i] | bytes[i + 1] << 8));
            if (l > 26000) clickSec = double(frame) / a->sampleRate;
        }
        if (clickSec >= 0) break;
    }
    const double flashSec = flashUs / 1e6;
    std::printf("  sync: flash at %.3f s, click at %.3f s (expected %.3f)\n", flashSec, clickSec, expectSec);
    CHECK(std::fabs(flashSec - expectSec) < 0.02);
    CHECK(std::fabs(clickSec - expectSec) < 0.02);
    CHECK(std::fabs(flashSec - clickSec) < 1.0 / 30 + 0.001);   // within one picture
}

std::vector<uint8_t> payload(const std::string& path, TrackKind kind) {
    FileSource src;
    if (!src.open(path)) return {};
    auto movie = readMovie(src);
    const Track* t = movie ? movie->firstTrack(kind) : nullptr;
    std::vector<uint8_t> all, one;
    if (t)
        for (const Sample& s : t->samples) { readSample(src, s, one); all.insert(all.end(), one.begin(), one.end()); }
    return all;
}

void testRecord(const fs::path& dir) {
    ClipConfig cfg = builtinConfig();
    cfg.fps = 30;
    cfg.maxQueuedFrames = 1000;   // no drops: compare threaded and unthreaded byte for byte
    const auto a = record((dir / "threaded.mp4").string(), 2.0, 320, 180, cfg);
    checkClip(a, 320, 180, 2.0, true);
    CHECK(a.status.frames == 60 && a.status.dropped == 0 && a.status.missed == 0);
    CHECK(a.status.videoBackend == "builtin" && a.status.videoCodec == Codec::Mjpeg && a.status.audioCodec == Codec::PcmS16LE);
    checkSync(a, 1.0);

    cfg.threaded = false;
    const auto b = record((dir / "unthreaded.mov").string(), 2.0, 320, 180, cfg);
    checkClip(b, 320, 180, 2.0, true);
    // Same pictures and the same sound (sound chunking may differ: the worker merges what queued up).
    CHECK(payload(a.path, TrackKind::Video) == payload(b.path, TrackKind::Video));
    CHECK(payload(a.path, TrackKind::Audio) == payload(b.path, TrackKind::Audio));
    CHECK(!payload(a.path, TrackKind::Audio).empty());
}

void testFitAndTrim(const fs::path& dir) {
    ClipConfig cfg = builtinConfig();
    cfg.maxQueuedFrames = 1000;
    // 1921x1081 with the built-in codec (limit 1280x720): halved once to 961x541, even 960x540.
    const auto big = record((dir / "big").string(), 0.5, 1921, 1081, cfg);
    checkClip(big, 960, 540, 0.5, true);
    // Pictures start 0.5 s after the sound: the first 0.5 s of sound is dropped, the flash (1.0 s) and the click
    // (1.0 s) both land at 0.5 s of the clip.
    const auto late = record((dir / "late").string(), 2.0, 160, 90, cfg, 500000);
    checkClip(late, 160, 90, 1.5, true);
    checkSync(late, 0.5);
    // No sound at all handed over (no device): silence pads the audio track to the picture.
    ClipConfig quiet = cfg;
    {
        quiet.path = (dir / "quiet").string();
        ClipRecorder r;
        CHECK(r.start(quiet));
        for (int i = 0; i < 30; ++i) r.pushFrame(64, 36, picture(64, 36, int64_t(i) * 33334, 30), int64_t(i) * 33334);
        ClipStatus s;
        CHECK(r.stop(&s));
        Recorded rec{s, s.path};
        checkClip(rec, 64, 36, 1.0, true);
    }
    // Picture only.
    ClipConfig mute = cfg;
    mute.sound = false;
    const auto m = record((dir / "mute").string(), 1.0, 64, 36, mute);
    checkClip(m, 64, 36, 1.0, false);
    // maxSeconds: later pictures are not taken.
    ClipConfig cap = cfg;
    cap.maxSeconds = 0.5;
    const auto c = record((dir / "cap").string(), 1.0, 64, 36, cap);
    CHECK(c.status.frames <= 16 && c.status.frames >= 15);
}

void testSlowGame(const fs::path& dir) {
    // The game draws 6 frames a second into a 30 fps clip (a throttled background window): nothing is dropped, the
    // 24 slots a second without a game frame are counted in `missed`, and the clip still lasts its real length.
    ClipConfig cfg = builtinConfig();
    cfg.fps = 30;
    cfg.sound = false;
    cfg.maxQueuedFrames = 1000;
    cfg.path = (dir / "slow").string();
    ClipRecorder r;
    CHECK(r.start(cfg));
    const auto px = picture(320, 180, 0, 30);
    for (int i = 0; i < 12; ++i) CHECK(r.pushFrame(320, 180, px, int64_t(i) * 166667));
    ClipStatus s;
    CHECK(r.stop(&s));
    std::printf("  slow game: %llu pictures, %llu dropped, %llu slots without a game frame\n", (unsigned long long)s.frames,
                (unsigned long long)s.dropped, (unsigned long long)s.missed);
    CHECK(s.frames == 12 && s.dropped == 0 && s.missed == 44);
}

void testDrops(const fs::path& dir) {
    // A worker that cannot keep up: 1280x720 Motion-JPEG pushed as fast as possible with a queue of one.
    ClipConfig cfg = builtinConfig();
    cfg.maxQueuedFrames = 1;
    cfg.sound = false;
    cfg.path = (dir / "drops").string();
    ClipRecorder r;
    CHECK(r.start(cfg));
    const auto px = picture(1280, 720, 0, 30);
    int taken = 0;
    for (int i = 0; i < 60; ++i)
        if (r.pushFrame(1280, 720, px, int64_t(i) * 33334)) ++taken;
    ClipStatus s;
    CHECK(r.stop(&s));
    std::printf("  drops: %d of 60 taken, %llu dropped, %llu written\n", taken, (unsigned long long)s.dropped, (unsigned long long)s.frames);
    CHECK(s.dropped > 0 && uint64_t(taken) == s.frames && s.frames + s.dropped == 60);
    // Real time is kept: the clip still lasts 2 s (dropped pictures lengthen the previous one).
    FileSource src;
    src.open(s.path);
    auto movie = readMovie(src);
    CHECK(movie && std::fabs(double(movie->durationMicroseconds()) / 1e6 - 2.0) < 0.05);
}

// Instant replay: 6 s recorded with a 2 s replay kept in memory, saved twice. Each file holds about the last 2 s
// (from a sync picture, so at most one keyframe interval more), starts at a sync picture, and its flash and click
// (one each second) still line up; the second save is a new file while recording goes on.
void testReplaySoundBehind(const fs::path& dir) {
    // The newest sound is still inside the encoder when a replay is saved (AAC: priming plus a part-filled packet,
    // ~60 ms on a Mac): the replay's pictures end where its sound ends, so both tracks have one length.
    ClipConfig cfg = builtinConfig();
    cfg.fps = 30;
    cfg.threaded = false;
    cfg.replaySeconds = 10;
    cfg.sampleRate = 48000;
    cfg.channels = 2;
    ClipRecorder r;
    CHECK(r.start(cfg));
    const auto px = picture(320, 180, 0, 30);
    const int perFrame = 48000 / 30;
    for (int i = 0; i < 30; ++i) {
        CHECK(r.pushFrame(320, 180, px, int64_t(i) * 1000000 / 30));
        // sound for the first 0.94 s only
        const int frames = std::clamp(45120 - i * perFrame, 0, perFrame);
        if (frames > 0) { std::vector<float> pcm(size_t(frames) * 2, 0.01f); r.pushSound(pcm); }
        r.pump();
    }
    CHECK(r.saveReplay((dir / "replay_behind").string()));
    r.pump();
    const ReplayStatus st = r.replayStatus();
    r.stop();
    CHECK(st.saved == 1 && st.ok);
    FileSource src;
    CHECK(src.open(st.path));
    auto movie = readMovie(src);
    const Track* v = movie ? movie->firstTrack(TrackKind::Video) : nullptr;
    const Track* a = movie ? movie->firstTrack(TrackKind::Audio) : nullptr;
    CHECK(v && a);
    if (!v || !a) return;
    const double vSec = double(v->toMicroseconds(int64_t(v->duration))) / 1e6;
    const double aSec = double(a->duration) / a->sampleRate;
    std::printf("  replay with sound behind: picture %.3f s (%zu), sound %.3f s\n", vSec, v->samples.size(), aSec);
    CHECK(std::fabs(vSec - aSec) < 0.001 && std::fabs(aSec - 0.94) < 0.001 && v->samples.size() == 29);
}

void testReplay(const fs::path& dir) {
    for (bool threaded : {true, false}) {
        ClipConfig cfg = builtinConfig();
        cfg.replaySeconds = 2.0;
        cfg.maxQueuedFrames = 1000;
        cfg.threaded = threaded;
        ClipRecorder r;
        std::string err;
        CHECK(r.start(cfg, &err));
        CHECK(!r.saveReplay(""));
        const int hostFps = 60;
        const uint64_t perFrame = cfg.sampleRate / hostFps;
        std::vector<float> pcm;
        uint64_t soundFrames = 0;
        std::vector<std::string> saved;
        for (int i = 0; i < 6 * hostFps; ++i) {
            const int64_t t = int64_t(i) * 1000000 / hostFps;
            sound(pcm, soundFrames, perFrame, cfg.sampleRate);
            r.pushSound(pcm);
            soundFrames += perFrame;
            if (r.frameDue(t)) r.pushFrame(320, 180, picture(320, 180, t, cfg.fps), t);
            if (i == 4 * hostFps + 15 || i == 6 * hostFps - 1) {   // 4.25 s and 6.0 s
                const std::string name = (dir / ("replay_" + std::to_string(threaded) + "_" + std::to_string(i))).string();
                CHECK(r.saveReplay(name));
                saved.push_back(name);
            }
            r.pump();
        }
        ClipStatus s;
        CHECK(r.stop(&s));
        CHECK(s.ok && s.finished);
        // the memory held about replaySeconds, not the whole 6 s
        std::printf("  replay held: %.3f s, %llu pictures\n", double(s.durationUs) / 1e6, (unsigned long long)s.frames);
        CHECK(s.durationUs >= 2000000 && s.durationUs <= 3100000);
        const ReplayStatus rs = r.replayStatus();
        CHECK(rs.saved == 2 && rs.ok);
        CHECK(fs::path(rs.path).extension() == ".mov");
        std::printf("  replay (%s): last save %llu pictures, %.3f s, %llu bytes\n", threaded ? "threaded" : "unthreaded",
                    (unsigned long long)rs.frames, double(rs.durationUs) / 1e6, (unsigned long long)rs.bytes);
        for (const std::string& name : saved) {
            Recorded rec{s, name + ".mov"};
            rec.status.width = 320; rec.status.height = 180;
            FileSource src;
            CHECK(src.open(rec.path));
            auto movie = readMovie(src);
            CHECK(movie.has_value());
            if (!movie) continue;
            const Track* v = movie->firstTrack(TrackKind::Video);
            const Track* a = movie->firstTrack(TrackKind::Audio);
            CHECK(v && a);
            if (!v || !a) continue;
            const double vSec = double(v->toMicroseconds(int64_t(v->duration))) / 1e6;
            const double aSec = double(a->duration) / a->sampleRate;
            CHECK(vSec >= 2.0 - 0.001 && vSec <= 3.0 + 0.001);   // 2 s + at most one keyframe interval (1 s)
            CHECK(std::fabs(aSec - vSec) < 0.03);
            CHECK(!v->samples.empty() && v->samples.front().sync);
            // The clip starts somewhere inside the recording: its flash and click (each whole second) still coincide.
            VideoFrameReader rd;
            CHECK(rd.open(rec.path, &err));
            VideoFrame f;
            std::vector<double> flashes;
            while (rd.next(f)) { f.makeRgba(); if (brightness(f) > 240) flashes.push_back(double(f.ptsUs) / 1e6); }
            CHECK(!flashes.empty());
            std::vector<uint8_t> bytes;
            double click = -1;
            uint64_t frame = 0;
            for (const Sample& smp : a->samples) {
                readSample(src, smp, bytes);
                for (size_t i = 0; i + 3 < bytes.size() && click < 0; i += 4, ++frame)
                    if (int16_t(uint16_t(bytes[i] | bytes[i + 1] << 8)) > 26000) click = double(frame) / a->sampleRate;
                if (click >= 0) break;
            }
            std::printf("    %s: %.3f s, first flash %.3f s, first click %.3f s\n", fs::path(rec.path).filename().string().c_str(), vSec,
                        flashes.empty() ? -1.0 : flashes[0], click);
            CHECK(!flashes.empty() && std::fabs(flashes[0] - click) < 1.0 / 30 + 0.001);
        }
    }
}

double firstMixedClick(const std::string& path) {
    VideoPlayer player;
    VideoPlayer::Options options;
    options.threaded = false;
    AudioBlock mix;
    if (!player.open(path, options) || !player.readAllAudio(mix) || !mix.sampleRate) return -1;
    for (size_t i = 0; i < mix.frames(); ++i)
        if (mix.samples[i * mix.channels] > 0.5f) return double(i) / mix.sampleRate;
    return -1;
}

// Inspect the saved container. A successful encoder request alone does not rule out a fallback.
void checkMp4Tracks(const Movie* movie) {
    CHECK(movie && !movie->quicktime);
    if (!movie) return;
    const auto* video = movie->firstTrack(TrackKind::Video);
    const auto* audio = movie->firstTrack(TrackKind::Audio);
    CHECK(video && video->codec == Codec::H264 && !video->samples.empty());
    CHECK(audio && audio->codec == Codec::Aac && !audio->samples.empty());
}

// Save after the first keyframe has left the ring. At 48 kHz, one second
// cuts an AAC packet between samples. A click on that boundary must survive.
void testPlatformReplay(const fs::path& dir, bool requireMp4 = false) {
    ClipConfig c;
    c.replaySeconds = 2;
    c.sampleRate = 48000;
    c.channels = 2;
    c.fps = 30;
    c.threaded = false;
    c.maxQueuedFrames = 1000;
    ClipRecorder r;
    CHECK(r.start(c));
    std::vector<float> pcm;
    for (int i = 0; i < 210; ++i) {
        const auto t = int64_t(i) * 1000000 / 60;
        sound(pcm, uint64_t(i) * 800, 800, 48000);
        r.pushSound(pcm);
        if (r.frameDue(t)) CHECK(r.pushFrame(320, 180, picture(320, 180, t, 30), t));
        r.pump();
    }
    CHECK(r.saveReplay((dir / "replay").string()));
    r.pump();
    const auto rs = r.replayStatus();
    r.stop();
    CHECK(rs.ok && rs.saved == 1 && rs.frames > 0);
    if (!rs.ok || !rs.frames) return;
    if (requireMp4) {
        FileSource src;
        CHECK(fs::path(rs.path).extension() == ".mp4");
        CHECK(src.open(rs.path));
        auto movie = readMovie(src);
        checkMp4Tracks(movie ? &*movie : nullptr);
    }
    double flash = -1;
    {
        VideoFrameReader rd;
        CHECK(rd.open(rs.path));
        VideoFrame f;
        while (rd.next(f))
            if (brightness(f) > 240) { flash = double(f.ptsUs) / 1e6; break; }
    }
    const double click = firstMixedClick(rs.path);
    std::printf("  replay platform: %llu pictures, first flash %.3f s, first click %.3f s\n",
                (unsigned long long)rs.frames, flash, click);
    CHECK(flash >= 0 && click >= 0 && std::fabs(flash - click) <= 0.010);
}

// The platform encoders (VideoToolbox / MediaCodec / Media Foundation / WebCodecs) when this build has them: H.264 +
// AAC in MP4, decoded back with the same platform's decoders; pictures close to what was handed over, flash and
// click within 10 ms (the audio edit list hides the AAC encoder's priming). Skipped where only the built-in codecs exist.
void testPlatform(const fs::path& dir, bool requireMp4 = false) {
    ClipConfig cfg;   // best available
    cfg.maxQueuedFrames = 1000;
    const auto r = record((dir / "platform").string(), 2.0, 320, 180, cfg);
    if (r.status.ok && r.status.videoBackend == "builtin") {
        if (requireMp4) {
            std::fprintf(stderr, "video_clip: --require-mp4 rejected built-in Motion-JPEG fallback\n");
            ++failures;
            return;
        }
        std::printf("  platform encoders: none in this build (built-in Motion-JPEG), skipped\n");
        return;
    }
    CHECK(r.status.ok);
    if (!r.status.ok) { std::fprintf(stderr, "  platform record: %s\n", r.status.error.c_str()); return; }
    std::printf("  platform encoders: video %s/%s, audio %s/%s, %llu pictures, %s\n", r.status.videoBackend.c_str(),
                std::string(codecName(r.status.videoCodec)).c_str(), r.status.audioBackend.c_str(),
                std::string(codecName(r.status.audioCodec)).c_str(), (unsigned long long)r.status.frames,
                fs::path(r.path).extension().string().c_str());
    CHECK(r.status.videoCodec == Codec::H264);
    CHECK(r.status.frames == 60);
    CHECK(fs::path(r.path).extension() == (r.status.audioCodec == Codec::Aac ? ".mp4" : ".mov"));
    VideoFrameReader rd;
    std::string err;
    CHECK(rd.open(r.path, &err));
    VideoFrame f;
    int pictures = 0;
    double flashUs = -1, best = 0, worstPsnr = 99;
    while (rd.next(f)) {
        f.makeRgba();
        const double b = brightness(f);
        if (b > best) { best = b; flashUs = double(f.ptsUs); }
        const auto ref = picture(320, 180, f.ptsUs, 30);
        double se = 0;
        for (size_t i = 0; i < f.rgba.size() && i * 4 + 2 < ref.size(); ++i)
            for (int c = 0; c < 3; ++c) { const double d = double((f.rgba[i] >> (8 * c)) & 255u) - ref[i * 4 + size_t(c)]; se += d * d; }
        const double mse = se / (3.0 * double(f.rgba.size()));
        worstPsnr = std::min(worstPsnr, mse <= 0 ? 99.0 : 10 * std::log10(255.0 * 255.0 / mse));
        ++pictures;
    }
    CHECK(pictures == 60);
    // Sound: decode the track with the platform's decoder, first loud sample of the left channel.
    FileSource src;
    src.open(r.path);
    auto movie = readMovie(src);
    if (requireMp4) checkMp4Tracks(movie ? &*movie : nullptr);
    const Track* a = movie ? movie->firstTrack(TrackKind::Audio) : nullptr;
    CHECK(a);
    double clickSec = -1;
    if (a) {
        auto dec = createAudioDecoder(*a, &err);
        CHECK(dec);
        std::vector<uint8_t> bytes;
        std::vector<AudioBlock> blocks;
        // The edit list (AAC priming) says where the sound starts: frames before it are not presented.
        const int64_t priming = a->presentationOffset;
        std::printf("  platform: audio edit list skips %lld frames of priming\n", (long long)priming);
        int64_t frame = -priming;
        for (const Sample& s : a->samples) {
            if (!dec || clickSec >= 0) break;
            readSample(src, s, bytes);
            blocks.clear();
            dec->decode(bytes, a->toMicroseconds(s.dts), blocks);
            for (const auto& b : blocks)
                for (size_t i = 0; i < b.frames() && clickSec < 0; ++i, ++frame)
                    if (frame >= 0 && b.samples[i * b.channels] > 0.5f) clickSec = double(frame) / double(b.sampleRate ? b.sampleRate : 48000);
        }
    }
    const double flashSec = flashUs / 1e6;
    std::printf("  platform: min PSNR %.1f dB, flash at %.3f s, click at %.3f s\n", worstPsnr, flashSec, clickSec);
    CHECK(worstPsnr >= 30);
    CHECK(std::fabs(flashSec - 1.0) < 0.02);
    // Verify the actual PCM for the game voice as well as the raw packet timestamps.
    rd = VideoFrameReader{};
    const double mixedClick = firstMixedClick(r.path);
    std::printf("  platform: mixer click at %.3f s\n", mixedClick);
    CHECK(mixedClick >= 0 && std::fabs(mixedClick - flashSec) <= 0.010);
    CHECK(clickSec >= 0 && std::fabs(clickSec - flashSec) <= 0.010);   // the edit list hides the encoder's priming
}

void testErrors(const fs::path& dir) {
    ClipRecorder r;
    std::string err;
    ClipConfig cfg;
    CHECK(!r.start(cfg, &err) && !err.empty());   // no path
    cfg.path = (dir / "no-such-dir-file" / "x").string();
    fs::create_directories(dir);
    { std::ofstream blocker(dir / "no-such-dir-file"); blocker << "x"; }   // a file where the folder should be
    CHECK(!r.start(cfg, &err));
    // Stop without any picture: an error, and no file left behind.
    cfg.path = (dir / "empty").string();
    CHECK(r.start(cfg));
    ClipStatus s;
    CHECK(!r.stop(&s));
    CHECK(!s.ok && !s.error.empty() && !fs::exists(s.path));
}

void testTap() {
    aiverse::audio::AudioEngine e;
    aiverse::audio::AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    e.init(c);
    auto tap = e.outputTap();
    CHECK(tap && !e.outputTapEnabled());
    std::vector<float> buf(512 * 2);
    e.render(buf.data(), 512);
    CHECK(tap->available() == 0);   // off: nothing written
    e.setOutputTapEnabled(true);
    for (int i = 0; i < 4; ++i) e.render(buf.data(), 512);
    CHECK(tap->available() == 4 * 512 * 2);
    // Overflow drops whole periods: the reader always sees L,R pairs.
    for (int i = 0; i < 400; ++i) e.render(buf.data(), 512);
    CHECK(tap->available() % 2 == 0 && tap->available() <= tap->capacity());
    e.setOutputTapEnabled(false);
    CHECK(!e.outputTapEnabled());
    e.shutdown();
}

int recordCli(const std::string& out, double seconds) {
    ClipConfig cfg;
    cfg.maxQueuedFrames = 1000;
    const auto r = record(out, seconds, 640, 360, cfg, 0, false);
    std::printf("{\"ok\":%s,\"path\":\"%s\",\"frames\":%llu,\"width\":%d,\"height\":%d,\"bytes\":%llu,\"video\":\"%s\"}\n",
                r.status.ok ? "true" : "false", fs::path(r.path).filename().string().c_str(), (unsigned long long)r.status.frames,
                r.status.width, r.status.height, (unsigned long long)r.status.bytes, r.status.videoBackend.c_str());
    return r.status.ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 4 && std::string(argv[1]) == "--record") return recordCli(argv[2], std::atof(argv[3]));
    const bool requireMp4 = argc == 2 && std::string(argv[1]) == "--require-mp4";
    if (argc != 1 && !requireMp4) {
        std::fprintf(stderr, "usage: video_clip [--require-mp4 | --record <out> <seconds>]\n");
        return 2;
    }
    const fs::path dir = fs::temp_directory_path() / ("aiverse_video_clip_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    testClipSize();
    testHalve();
    testRecord(dir);
    testFitAndTrim(dir);
    testDrops(dir);
    testSlowGame(dir);
    testPlatform(dir, requireMp4);
    testPlatformReplay(dir, requireMp4);
    testReplay(dir);
    testReplaySoundBehind(dir);
    testErrors(dir);
    testTap();
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (failures) { std::fprintf(stderr, "video_clip: %d failure(s)\n", failures); return 1; }
    std::printf("video_clip: all checks passed\n");
    return 0;
}
