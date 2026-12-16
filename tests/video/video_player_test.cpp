// REEL stage V2 tests: VideoPlayer (deterministic and threaded decode-ahead, loop, seek, late-frame drop),
// VideoSystem over ECS with an offline AudioEngine (the video's sound is a voice and its time drives the
// picture), component persistence.
#include "engine/audio/Audio.h"
#include "engine/video/Mp4.h"
#include "engine/video/VideoCodec.h"
#include "engine/video/VideoComponents.h"
#include "engine/video/VideoPlayer.h"
#include "engine/video/VideoScreen.h"
#include "engine/video/VideoSourceDocument.h"
#include "engine/video/VideoSystem.h"
#include "engine/video/VideoOverlay.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace aiverse;
using namespace aiverse::video;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// A clip whose frame number is readable from the picture: the red channel of pixel 0 is 10 * frame.
std::vector<uint8_t> makeClip(int frames, int fps, bool sound, uint32_t priming = 0) {
    MemorySink sink;
    MovieWriter mw;
    mw.begin(sink, MovieWriter::Brand::QuickTime);
    auto venc = createVideoEncoder(Codec::Mjpeg);
    auto aenc = createAudioEncoder(Codec::PcmS16LE);
    VideoEncoderConfig vc;
    vc.width = 32; vc.height = 16; vc.fpsNum = fps; vc.quality = 95;
    venc->begin(vc);
    aenc->begin(48000, 2);
    const uint32_t vt = mw.addVideoTrack({Codec::Mjpeg, 32, 16, uint32_t(fps), {}});
    MovieWriter::AudioTrackDesc audio{Codec::PcmS16LE, 48000, 2, {}};
    audio.primingFrames = priming;
    const uint32_t at = sound ? mw.addAudioTrack(audio) : 0;
    for (int i = 0; i < frames; ++i) {
        VideoFrame f;
        f.width = 32; f.height = 16;
        f.rgba.assign(32 * 16, 0xff000000u | uint32_t(std::min(250, i * 10)));
        std::vector<EncodedSample> es;
        venc->encode(f, es);
        mw.writeSample(vt, es[0].data, i, 1, true);
        if (sound) {
            std::vector<float> pcm(size_t(48000 / fps) * 2, 0.25f);
            std::vector<EncodedSample> as;
            aenc->encode(pcm, as);
            mw.writeSample(at, as[0].data, int64_t(i) * (48000 / fps), 0, true);
        }
    }
    mw.finish();
    return sink.bytes;
}
int frameOf(const VideoFrame* f) { return f ? int(std::lround(double(f->rgba[0] & 255u) / 10.0)) : -1; }

void testMixerEdit() {
    // Cross a packet boundary, then cut partway into a stereo packet.
    for (uint32_t priming : {0u, 2400u, 2413u}) {
        const auto bytes = makeClip(5, 20, true, priming);
        VideoPlayer player;
        VideoPlayer::Options options;
        options.threaded = false;
        CHECK(player.open(std::make_unique<MemorySource>(bytes), options));
        AudioBlock mix;
        CHECK(player.readAllAudio(mix));
        CHECK(mix.channels == 2 && mix.sampleRate == 48000 && mix.ptsUs == 0);
        CHECK(mix.frames() == 12000 - priming);
    }
}

void testDeterministic() {
    const auto bytes = makeClip(20, 20, false);   // 1 s, 50 ms per picture
    VideoPlayer p;
    VideoPlayer::Options o;
    o.threaded = false;
    std::string err;
    CHECK(p.open(std::make_unique<MemorySource>(bytes), o, &err));
    CHECK(p.durationUs() == 1000000 && p.width() == 32 && !p.hasAudio());
    CHECK(p.update(0) && frameOf(p.current()) == 0);   // first picture shows before play
    p.play();
    for (int step = 1; step <= 50; ++step) {   // 60 Hz presentation, 16 ms steps
        p.update(16000);
        const int64_t t = p.clock().position();
        const int want = std::min(19, int(t / 50000));
        if (frameOf(p.current()) != want) { std::fprintf(stderr, "  t=%lld frame %d want %d\n", (long long)t, frameOf(p.current()), want); CHECK(false); break; }
    }
    p.update(1000000);
    CHECK(p.clock().ended() && frameOf(p.current()) == 19);
    // Seek back and jump: late pictures are dropped, never shown.
    p.seek(300000);
    p.play();
    CHECK(p.update(0) && frameOf(p.current()) == 6);
    const auto before = p.stats();
    p.update(400000);   // 0.7 s
    CHECK(frameOf(p.current()) == 14);
    CHECK(p.stats().dropped > before.dropped);
    // Rate 2x.
    p.seek(0); p.play(); p.setRate(2000); p.update(0);
    p.update(100000);
    CHECK(frameOf(p.current()) == 4);
}

void testLoop() {
    const auto bytes = makeClip(10, 20, false);   // 0.5 s
    VideoPlayer p;
    VideoPlayer::Options o;
    o.threaded = false;
    o.loop = true;
    CHECK(p.open(std::make_unique<MemorySource>(bytes), o));
    p.play();
    p.update(0);
    int lastLoopFrame = -1;
    for (int step = 0; step < 100; ++step) {   // 1.6 s = three passes
        p.update(16000);
        const int want = int(p.clock().position() / 50000);
        CHECK(frameOf(p.current()) == want);
        lastLoopFrame = frameOf(p.current());
    }
    CHECK(p.clock().loops() == 3 && !p.clock().ended() && lastLoopFrame >= 0);
}

void testThreaded() {
    const auto bytes = makeClip(30, 30, false);
    VideoPlayer p;
    VideoPlayer::Options o;
    o.threaded = true;
    o.loop = true;
    CHECK(p.open(std::make_unique<MemorySource>(bytes), o));
    p.play();
    int shown = 0;
    for (int step = 0; step < 200; ++step) {
        if (p.update(10000)) ++shown;
        if (step % 37 == 0) p.seek(int64_t(step % 900) * 1000);   // seeks while the worker decodes
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(shown > 20);
    // Settle: wait for the queue, then the picture must match the clock exactly.
    p.pause();
    p.seek(500000);
    for (int i = 0; i < 200 && !p.update(0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(frameOf(p.current()) == 15);
    p.close();
    CHECK(!p.isOpen());
}

void testSystemWithAudio() {
    const auto bytes = makeClip(24, 24, true);   // 1 s with sound
    const std::string path = "reel-system-test.mov";
    { std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size())); }
    audio::AudioEngine engine;
    audio::AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    engine.init(cfg);
    CHECK(engine.running());

    World world;
    const Entity e = world.create();
    VideoSource src;
    src.path = path;
    world.add<VideoSource>(e, src);
    world.add<VideoPlayback>(e);
    VideoSystem sys;
    VideoSystem::Host host;
    host.audio = &engine;
    host.threaded = false;
    std::vector<float> mix(800 * 2);
    sys.update(world, 0, host);
    const auto* in = sys.instance(e);
    CHECK(in && in->player.isOpen() && in->clip && in->clip->frames() == 48000);
    CHECK(world.get<VideoPlayback>(e).playing);
    // Game time runs 10% fast; the picture must follow the heard sound, not game time.
    int checked = 0;
    for (int step = 0; step < 40; ++step) {
        engine.render(mix.data(), 800);   // 16.7 ms of sound actually played
        engine.update(1.0 / 60);
        sys.update(world, 18333, host);
        const auto st = engine.voiceState(in->voice);
        if (step > 3 && st.playing) {
            const int64_t heard = int64_t(double(st.time) * 1e6);
            CHECK(std::llabs(world.get<VideoPlayback>(e).positionUs - heard) <= 1000);
            ++checked;
        }
    }
    CHECK(checked > 30);
    // Pause, seek, resume.
    world.get<VideoPlayback>(e).playing = false;
    sys.update(world, 16666, host);
    const int64_t paused = world.get<VideoPlayback>(e).positionUs;
    for (int i = 0; i < 5; ++i) { engine.render(mix.data(), 800); sys.update(world, 16666, host); }
    CHECK(world.get<VideoPlayback>(e).positionUs == paused);
    auto& pb = world.get<VideoPlayback>(e);
    pb.positionUs = 500000; ++pb.seekSerial; pb.playing = true;
    sys.update(world, 0, host);
    CHECK(std::llabs(world.get<VideoPlayback>(e).positionUs - 500000) < 1000);
    // Removing the component releases the player and stops the voice.
    world.remove<VideoSource>(e);
    sys.update(world, 16666, host);
    CHECK(sys.size() == 0);
    engine.shutdown();
    std::remove(path.c_str());
}

// host.audioClock = false (capture runs): the sound still plays, but the picture follows game time only, so the
// same frames show the same picture however much sound the device played meanwhile (slow or fast machine).
std::vector<int64_t> runGameClock(int renderFrames) {
    const auto bytes = makeClip(24, 24, true);   // 1 s with sound
    audio::AudioEngine engine;
    audio::AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    engine.init(cfg);
    World world;
    const Entity e = world.create();
    VideoSource src;
    src.path = "capture.mov";
    src.loop = true;   // the fast run plays more sound than the clip holds
    world.add<VideoSource>(e, src);
    world.add<VideoPlayback>(e);
    VideoSystem sys;
    VideoSystem::Host host;
    host.audio = &engine;
    host.threaded = false;
    host.audioClock = false;
    host.open = [&](const std::string&) -> std::unique_ptr<ByteSource> {
        return std::make_unique<BufferSource>(std::string(bytes.begin(), bytes.end()));
    };
    std::vector<float> mix(size_t(std::max(1, renderFrames)) * 2);
    std::vector<int64_t> positions;
    sys.update(world, 0, host);
    int64_t gameUs = 0;
    for (int step = 0; step < 40; ++step) {
        if (renderFrames > 0) engine.render(mix.data(), renderFrames);
        engine.update(1.0 / 60);
        sys.update(world, 16667, host);
        gameUs += 16667;
        CHECK(world.get<VideoPlayback>(e).positionUs == gameUs);
        positions.push_back(world.get<VideoPlayback>(e).positionUs * 1000 + frameOf(sys.instance(e)->player.current()));
    }
    const auto* in = sys.instance(e);
    CHECK(in && in->voice != audio::kNoVoice);
    if (in && renderFrames > 0) CHECK(engine.voiceState(in->voice).playing);   // the sound still plays
    engine.shutdown();
    return positions;
}

void testCaptureGameClock() {
    const auto none = runGameClock(0), slow = runGameClock(800), fast = runGameClock(3000);
    CHECK(none == slow && slow == fast);
}

// A mixer that never renders (stalled device) must not freeze the picture: after half a second game time drives.
void testStalledMixer() {
    const auto bytes = makeClip(24, 24, true);
    audio::AudioEngine engine;
    audio::AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    engine.init(cfg);
    World world;
    const Entity e = world.create();
    VideoSource src;
    src.path = "stalled.mov";
    world.add<VideoSource>(e, src);
    world.add<VideoPlayback>(e);
    VideoSystem sys;
    VideoSystem::Host host;
    host.audio = &engine;
    host.threaded = false;
    host.open = [&](const std::string&) -> std::unique_ptr<ByteSource> {
        return std::make_unique<BufferSource>(std::string(bytes.begin(), bytes.end()));
    };
    for (int i = 0; i < 60; ++i) { engine.update(1.0 / 60); sys.update(world, 16667, host); }   // 1 s, render() never runs
    CHECK(sys.instance(e) && sys.instance(e)->voice != audio::kNoVoice);
    CHECK(world.get<VideoPlayback>(e).positionUs > 300000);
    engine.shutdown();
}

void testPersistence() {
    VideoSource s;
    s.path = "videos/intro.mp4"; s.loop = true; s.positional = true; s.volumePermille = 750; s.ratePermille = 1500; s.autoplay = false;
    s.screenMaterial = 3; s.glowPermille = 2500;
    VideoPlayback p;
    p.playing = true; p.positionUs = 1234567; p.seekSerial = 9; p.ended = false;
    std::string bytes;
    { Archive w(&bytes); io(w, s); io(w, p); CHECK(w.ok()); }
    VideoSource s2; VideoPlayback p2;
    { Archive r(bytes); io(r, s2); io(r, p2); CHECK(r.ok()); }
    CHECK(s2 == s && p2 == p);
    PersistentEcsRegistry reg;
    World w;
    registerVideoComponents(reg, w);
    bool found = false;
    for (const auto& schema : reg.schemas()) found |= schema.id == kVideoSourceSchema;
    CHECK(found);
}

// Map / Studio authoring (components.VideoSource) and the host's open() callback (packaged content as bytes).
void testDocumentAndOpen() {
    const auto doc = Json::parse(R"({"path": "videos/tv.mov", "loop": true, "positional": true, "volume": 0.5,
        "rate": 2, "screenMaterial": 1, "glow": 1.5})");
    const VideoSource s = readVideoSourceDocument(doc);
    CHECK(s.path == "videos/tv.mov" && s.loop && s.positional && s.autoplay && !s.muted);
    CHECK(s.volumePermille == 500 && s.ratePermille == 2000 && s.screenMaterial == 1 && s.glowPermille == 1500);
    CHECK(readVideoSourceDocument(writeVideoSourceDocument(s)) == s);
    int rejected = 0;
    for (const char* bad : {R"({"path": "../secret.mp4"})", R"({"path": "/abs.mp4"})", R"({"path": 3})",
                            R"({"path": "a.mp4", "loop": 1})", R"({"path": "a.mp4", "volume": 9})",
                            R"({"path": "a.mp4", "screenMaterial": -2})", R"({"path": "c:x.mp4"})"}) {
        try { (void)readVideoSourceDocument(Json::parse(bad)); } catch (const std::exception&) { ++rejected; }
    }
    CHECK(rejected == 7);

    const auto bytes = makeClip(12, 24, false);
    World world;
    const Entity e = world.create();
    VideoSource src;
    src.path = "videos/tv.mov";
    world.add<VideoSource>(e, src);
    world.add<VideoPlayback>(e);
    VideoSystem sys;
    VideoSystem::Host host;
    host.threaded = false;
    std::string asked;
    host.open = [&](const std::string& path) -> std::unique_ptr<ByteSource> {
        asked = path;
        return std::make_unique<BufferSource>(std::string(bytes.begin(), bytes.end()));
    };
    host.resolve = [](const std::string&) { return std::string("never-used.mov"); };
    sys.update(world, 0, host);
    const auto* in = sys.instance(e);
    CHECK(asked == "videos/tv.mov" && in && in->player.isOpen() && in->error.empty());
    for (int i = 0; i < 6; ++i) sys.update(world, 41667, host);
    CHECK(frameOf(sys.instance(e)->player.current()) >= 5);
    // A missing file reports an error on the instance instead of throwing.
    world.get<VideoSource>(e).path = "videos/missing.mov";
    host.open = [](const std::string&) -> std::unique_ptr<ByteSource> { return nullptr; };
    sys.update(world, 0, host);
    CHECK(sys.instance(e) && !sys.instance(e)->player.isOpen() && !sys.instance(e)->error.empty());
}

void testScreen() {
    render::Model m;
    m.materials.resize(2);
    m.materials[1].baseTex = -1;
    const uint64_t rev = m.materialRevision;
    gfx::TextureHandle t;
    t.id = 42;
    CHECK(!bindVideoScreen(m, 2, t, 32, 16));
    CHECK(bindVideoScreen(m, 1, t, 32, 16));
    CHECK(m.images.size() == 1 && m.images[0].borrowedTexture && m.images[0].tex == t && m.images[0].width == 32);
    CHECK(m.materials[1].baseTex == 0 && m.materials[1].emissiveTex == 0 && m.materials[1].emissive.x == 1.0f);
    CHECK(m.materials[0].baseTex == -1);
    CHECK(m.materialRevision != rev);
    const uint64_t rev2 = m.materialRevision;
    CHECK(bindVideoScreen(m, 1, t, 32, 16) && m.materialRevision == rev2 && m.images.size() == 1);   // same handle: no change
    gfx::TextureHandle t2;
    t2.id = 43;
    CHECK(bindVideoScreen(m, 1, t2, 64, 32) && m.materialRevision != rev2 && m.images[0].tex == t2);
    unbindVideoScreen(m, 1);
    CHECK(m.materials[1].baseTex == -1 && m.materials[1].emissiveTex == -1 && !m.images[0].tex.valid());
}

} // namespace

// Full-screen videos (stage V5): the component persists and reads from map documents, the newest unfinished entity
// is picked (black before its first picture), skipping needs skippable, and the picture fits the screen.
void testFullscreen() {
    VideoFullscreen f{false, VideoFit::Cover, true};
    std::string bytes;
    { Archive w(&bytes); io(w, f); CHECK(w.ok()); }
    VideoFullscreen f2;
    { Archive r(bytes); io(r, f2); CHECK(r.ok()); }
    CHECK(f2 == f);
    PersistentEcsRegistry reg;
    World pw;
    registerVideoComponents(reg, pw);
    bool found = false;
    for (const auto& schema : reg.schemas()) found |= schema.id == kVideoFullscreenSchema;
    CHECK(found);
    const VideoFullscreen d = readVideoFullscreenDocument(Json::parse(R"({"skippable": false, "fit": "cover"})"));
    CHECK(!d.skippable && d.fit == VideoFit::Cover);
    CHECK(readVideoFullscreenDocument(writeVideoFullscreenDocument(d)) == d);
    int rejected = 0;
    for (const char* bad : {R"({"fit": "stretch"})", R"({"skippable": 1})", R"([])"})
        try { (void)readVideoFullscreenDocument(Json::parse(bad)); } catch (const std::exception&) { ++rejected; }
    CHECK(rejected == 3);

    World world;
    VideoSystem sys;
    FullscreenVideo shown;
    CHECK(!pickFullscreenVideo(world, sys, shown));
    const Entity a = world.create();
    world.add<VideoPlayback>(a);
    world.add<VideoFullscreen>(a) = {false, VideoFit::Contain, false};
    const Entity b = world.create();
    world.add<VideoPlayback>(b);
    world.add<VideoFullscreen>(b);
    CHECK(pickFullscreenVideo(world, sys, shown) && shown.entity == b && !shown.instance);   // newest, not opened yet
    CHECK(skipFullscreenVideo(world, b));
    CHECK(world.get<VideoFullscreen>(b).skipped && world.get<VideoPlayback>(b).ended && !world.get<VideoPlayback>(b).playing);
    CHECK(pickFullscreenVideo(world, sys, shown) && shown.entity == a);
    CHECK(!skipFullscreenVideo(world, a));   // not skippable
    world.get<VideoPlayback>(a).ended = true;
    CHECK(!pickFullscreenVideo(world, sys, shown));

    float w = 0, h = 0;
    fullscreenRect(800, 600, 1280, 720, 0, VideoFit::Contain, w, h);   // 16:9 on 4:3: bars top and bottom
    CHECK(std::fabs(w - 800) < 0.01f && std::fabs(h - 450) < 0.01f);
    fullscreenRect(800, 600, 1280, 720, 0, VideoFit::Cover, w, h);     // fills the height, crops the sides
    CHECK(std::fabs(h - 600) < 0.01f && std::fabs(w - 1066.67f) < 0.1f);
    fullscreenRect(1280, 720, 1920, 1080, 90, VideoFit::Contain, w, h);   // phone clip shown upright: 720 tall
    CHECK(std::fabs(w - 720) < 0.01f && std::fabs(h - 405) < 0.01f);
}

int main() {
    testScreen();
    testFullscreen();
    testMixerEdit();
    testDeterministic();
    testLoop();
    testThreaded();
    testSystemWithAudio();
    testPersistence();
    testDocumentAndOpen();
    testStalledMixer();
    testCaptureGameClock();
    if (failures) { std::printf("REEL video player: %d check(s) FAILED\n", failures); return 1; }
    std::printf("REEL video player: PASS\n");
    return 0;
}
