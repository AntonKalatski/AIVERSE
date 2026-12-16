#include "ClientCutscene.h"

#include "engine/data/Json.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include "engine/platform/Platform.h"
#include "engine/video/VideoInput.h"
#include "engine/video/VideoOverlay.h"
#include "engine/video/VideoSourceDocument.h"
#include "engine/video/VideoSystem.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace aiverse::client {

namespace in = lib::gameplay::inputflow;

struct ClientCutscene::Impl {
    World world;                       // presentation-only videos (intro, UI scripts): never the simulation
    video::VideoSystem system;
    video::VideoOverlay overlay;
    in::InputFlow flow;
    platform::InputFlowAdapter adapter{flow};
    Json intro;                        // game.json "intro" (or AIVERSE_INTRO)
    bool introStarted = false;
    // What shows this frame (own world first, then the match's).
    World* shownWorld = nullptr;
    video::FullscreenVideo shown;
    gfx::Device* device = nullptr;
    audio::AudioEngine* audio = nullptr;

    video::VideoSystem::Host host(gfx::Device* d, audio::AudioEngine* a) const {
        video::VideoSystem::Host h;
        h.open = openContentVideo;
        h.audio = a;
        h.device = d;
#if defined(__EMSCRIPTEN__)
        h.threaded = false;
#endif
        // Capture runs step by a fixed 1/60 s: picture by game time, decoded in the frame (the same on every machine).
        if (std::getenv("AIVERSE_EXIT_AFTER_FRAMES")) { h.audioClock = false; h.threaded = false; }
        return h;
    }
    Entity spawn(const std::string& path, bool skippable, video::VideoFit fit) {
        const Entity e = world.create();
        video::VideoSource src;
        src.path = path;
        src.autoplay = true;
        world.add<video::VideoSource>(e) = src;
        world.add<video::VideoPlayback>(e);
        world.add<video::VideoFullscreen>(e) = {skippable, fit, false};
        return e;
    }
};

ClientCutscene::ClientCutscene() : impl_(std::make_unique<Impl>()) {
    video::installVideoInput(impl_->flow);
    video::activateVideoInput(impl_->flow);
}

ClientCutscene::~ClientCutscene() { shutdown(impl_->audio, impl_->device); }

void ClientCutscene::configure(const Json& manifest) {
    Impl& m = *impl_;
    m.intro = manifest["intro"];
    if (const char* p = std::getenv("AIVERSE_INTRO"); p && *p) {
        m.intro = Json::object();
        if (std::string(p) != "off") m.intro.set("video", Json::string(p));
    }
}

void ClientCutscene::startIntro() {
    Impl& m = *impl_;
    if (m.introStarted) return;
    m.introStarted = true;
    if (!m.intro.isObject() || m.intro.getStr("video").empty()) return;
    std::string err;
    const video::VideoFit fit = m.intro.getStr("fit") == "cover" ? video::VideoFit::Cover : video::VideoFit::Contain;
    if (!play(m.intro.getStr("video"), m.intro.getBool("skippable", true), fit, &err))
        std::fprintf(stderr, "[video] intro: %s\n", err.c_str());
}

bool ClientCutscene::play(const std::string& path, bool skippable, video::VideoFit fit, std::string* error) {
    Json doc = Json::object();
    doc.set("path", Json::string(path));
    try { (void)video::readVideoSourceDocument(doc); }   // same path rules as map videos
    catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    impl_->spawn(path, skippable, fit);
    std::fprintf(stderr, "[video] full screen %s%s\n", path.c_str(), skippable ? " (skippable)" : "");
    return true;
}

void ClientCutscene::frame(gfx::Device& device, audio::AudioEngine& audio, double dt, World* match, video::VideoSystem* matchVideo,
                           const Ended& ended) {
    Impl& m = *impl_;
    m.device = &device;
    m.audio = &audio;
    const auto h = m.host(&device, &audio);
    m.system.update(m.world, int64_t(std::llround(std::max(0.0, dt) * 1e6)), h);

    // Skip asked last frame (events arrive between frames): applied to what was shown.
    m.adapter.pollGamepads();
    const auto events = m.flow.update(float(dt));
    const bool skip = video::videoSkipRequested(events);
    if (skip && m.shownWorld && m.shown.entity.valid() && video::skipFullscreenVideo(*m.shownWorld, m.shown.entity))
        std::fprintf(stderr, "[video] skipped\n");

    // Own videos that ended or were skipped: tell the UI, then drop them.
    std::vector<Entity> done;
    m.world.each<video::VideoFullscreen, video::VideoPlayback>([&](Entity e, video::VideoFullscreen& f, video::VideoPlayback& p) {
        if (p.ended || f.skipped) done.push_back(e);
    });
    for (Entity e : done) {
        const std::string path = m.world.get<video::VideoSource>(e).path;
        const bool skipped = m.world.get<video::VideoFullscreen>(e).skipped;
        std::fprintf(stderr, "[video] full screen %s %s\n", path.c_str(), skipped ? "skipped" : "ended");
        m.world.destroy(e);
        if (ended) ended(path, skipped);
    }
    if (!done.empty()) m.system.update(m.world, 0, h);   // releases the finished players and voices

    m.shownWorld = nullptr;
    m.shown = {};
    if (video::pickFullscreenVideo(m.world, m.system, m.shown)) m.shownWorld = &m.world;
    else if (match && matchVideo && video::pickFullscreenVideo(*match, *matchVideo, m.shown)) m.shownWorld = match;
}

void ClientCutscene::draw(gfx::Device& device) {
    Impl& m = *impl_;
    if (!m.shownWorld) return;
    const auto* in = m.shown.instance;
    if (in && in->texture.texture().valid())
        m.overlay.draw(device, in->texture.texture(), in->texture.width(), in->texture.height(), in->player.rotation(), m.shown.settings.fit);
    else
        m.overlay.draw(device, {}, 0, 0, 0, m.shown.settings.fit);   // not open yet: black, never the game behind
}

bool ClientCutscene::onEvent(const platform::Event& e) {
    Impl& m = *impl_;
    if (e.type == platform::EventType::FocusLost) { m.adapter.focusLost(); return false; }
    if (!m.shownWorld) return false;
    m.adapter.onEvent(e);
    return true;
}

bool ClientCutscene::showing() const { return impl_->shownWorld != nullptr; }

void ClientCutscene::shutdown(audio::AudioEngine* audio, gfx::Device* device) {
    Impl& m = *impl_;
    if (!m.audio && !m.device) return;
    m.system.clear(m.host(device, audio));
    m.overlay.release();
    m.audio = nullptr;
    m.device = nullptr;
    m.shownWorld = nullptr;
}

} // namespace aiverse::client
