#include "ClientClip.h"

#include "engine/data/Json.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include "engine/platform/Platform.h"
#include "engine/video/ClipCapture.h"
#include "engine/video/ClipInput.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace aiverse::client {

namespace {
// Web: a saved clip lives in the page's file system, out of the player's reach; hand it to the browser as a download.
void offerDownload([[maybe_unused]] const std::string& path) {
#ifdef __EMSCRIPTEN__
    std::ifstream f(path, std::ios::binary);
    const std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return;
    const std::string name = std::filesystem::path(path).filename().string();
    const char* type = path.ends_with(".mp4") ? "video/mp4" : "video/quicktime";
    EM_ASM({
        const blob = new Blob([HEAPU8.slice($0, $0 + $1)], {type: UTF8ToString($3)});
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = UTF8ToString($2);
        document.body.appendChild(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(a.href), 60000);
    }, bytes.data(), int(bytes.size()), name.c_str(), type);
#endif
}
}  // namespace

namespace in = lib::gameplay::inputflow;

struct ClientClip::Impl {
    bool enabled = true;
    video::ClipConfig config;
    in::InputFlow flow;
    platform::InputFlowAdapter adapter{flow};
    video::ClipCapture capture;
    video::ClipCapture replay;          // instant replay memory (config.replaySeconds > 0), during matches
    uint64_t replaySaved = 0;           // replay.replayStatus().saved already announced
    bool replayAsked = false;
    video::ClipStatus last;
    std::chrono::steady_clock::time_point started;
    // Tools: AIVERSE_CLIP / AIVERSE_CLIP_SECONDS; capture runs (AIVERSE_EXIT_AFTER_FRAMES) use game time.
    std::string envPath;
    double envSeconds = 0;
    bool envStarted = false, envWaitMatch = false, envQuit = false;
    double envReplay = 0;
    long exitAfterFrames = 0;
    bool screenshotRun = false;
    bool announcePending = false;       // a stopped clip still finishing (asynchronous encoder, unthreaded)         // AIVERSE_SCREENSHOT: the platform owns the frame read-back slot
    long frameNo = 0;
    double gameUs = 0;

    int64_t clockUs() const {
        if (exitAfterFrames > 0) return int64_t(std::llround(gameUs));
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();
    }
    static std::string defaultPath(const char* prefix = "clip") {
        const std::time_t now = std::time(nullptr);
        char stamp[48] = "clip";
        const std::string format = std::string(prefix) + "_%Y%m%d_%H%M%S";
        if (const std::tm* t = std::localtime(&now)) std::strftime(stamp, sizeof stamp, format.c_str(), t);
        return (std::filesystem::path(platform::userDataDir()) / "clips" / stamp).string();
    }
    bool start(audio::AudioEngine& audio, std::string path, const Notice& notice) {
        stopReplay();   // one recording at a time: the replay memory resumes after this clip
        if (announcePending && capture.pumpFinish(&last)) announce(notice);   // the previous clip may finish just now
        video::ClipConfig c = config;
        c.replaySeconds = 0;
        c.path = std::move(path);
        if (exitAfterFrames > 0) c.threaded = false;   // the same clip on every machine
        std::string err;
        gameUs = 0;
        started = std::chrono::steady_clock::now();
        if (!capture.start(c, &audio, &err)) {
            std::fprintf(stderr, "[clip] not started: %s\n", err.c_str());
            if (notice) notice("failed", err);
            return false;
        }
        const auto s = capture.status();
        std::fprintf(stderr, "[clip] recording %s (video %s, sound %s)\n", std::filesystem::path(s.path).filename().string().c_str(),
                     s.videoBackend.c_str(), s.audioBackend.empty() ? "none" : s.audioBackend.c_str());
        if (notice) notice("recording", {});
        return true;
    }
    // Instant replay memory: on during a match when configured and no manual clip is recording.
    bool startReplay(audio::AudioEngine& audio) {
        video::ClipConfig c = config;
        c.path.clear();
        if (exitAfterFrames > 0) c.threaded = false;
        std::string err;
        gameUs = 0;
        started = std::chrono::steady_clock::now();
        if (!replay.start(c, &audio, &err)) {
            std::fprintf(stderr, "[clip] replay not started: %s\n", err.c_str());
            config.replaySeconds = 0;   // do not retry every frame
            return false;
        }
        replaySaved = 0;
        replayAsked = false;
        std::fprintf(stderr, "[clip] replay on: last %.0f s kept\n", config.replaySeconds);
        return true;
    }
    void stopReplay() {
        if (!replay.recording()) return;
        replay.stop();
        for (int i = 0; i < 2000 && !replay.pumpFinish(); ++i) {}
    }
    // Announces a finished replay save; true once one is written.
    bool replayDone(const Notice& notice) {
        const video::ReplayStatus r = replay.replayStatus();
        if (r.saved <= replaySaved) return false;
        replaySaved = r.saved;
        replayAsked = false;
        const std::string name = std::filesystem::path(r.path).filename().string();
        if (r.ok) {
            std::fprintf(stderr, "[clip] replay saved %s: %llu pictures, %.2f s, %llu bytes\n", name.c_str(), (unsigned long long)r.frames,
                         double(r.durationUs) / 1e6, (unsigned long long)r.bytes);
            if (notice) notice("replay", name);
            offerDownload(r.path);
        } else {
            std::fprintf(stderr, "[clip] replay failed: %s\n", r.error.c_str());
            if (notice) notice("failed", r.error);
        }
        return true;
    }

    void stop(const Notice& notice) {
        if (!capture.recording()) return;
        capture.stop(&last);
        // Unthreaded with an asynchronous encoder (web): the file is closed a few frames later (frame() pumps it);
        // the notice and the download wait for that.
        if (capture.pumpFinish(&last)) announce(notice);
        else announcePending = true;
    }
    void announce(const Notice& notice) {
        announcePending = false;
        const std::string name = std::filesystem::path(last.path).filename().string();
        if (last.ok) {
            std::fprintf(stderr, "[clip] saved %s: %dx%d, %llu pictures (%llu dropped, %llu slots without a game frame), %.2f s, %llu bytes\n",
                         name.c_str(), last.width, last.height, (unsigned long long)last.frames, (unsigned long long)last.dropped,
                         (unsigned long long)last.missed, double(last.durationUs) / 1e6,
                         (unsigned long long)last.bytes);
            if (notice) notice("saved", name);
            offerDownload(last.path);
        } else {
            std::fprintf(stderr, "[clip] failed: %s\n", last.error.c_str());
            if (notice) notice("failed", last.error);
        }
    }
};

ClientClip::ClientClip() : impl_(std::make_unique<Impl>()) {
    video::installClipInput(impl_->flow);
    video::activateClipInput(impl_->flow);
    if (const char* p = std::getenv("AIVERSE_CLIP"); p && *p) impl_->envPath = p;
    if (const char* s = std::getenv("AIVERSE_CLIP_SECONDS")) impl_->envSeconds = std::atof(s);
    if (const char* n = std::getenv("AIVERSE_EXIT_AFTER_FRAMES")) impl_->exitAfterFrames = std::atol(n);
    if (const char* s = std::getenv("AIVERSE_SCREENSHOT")) impl_->screenshotRun = *s != 0;
    if (const char* w = std::getenv("AIVERSE_CLIP_WAIT_MATCH")) impl_->envWaitMatch = std::atoi(w) != 0;
    if (const char* q = std::getenv("AIVERSE_CLIP_QUIT")) impl_->envQuit = std::atoi(q) != 0;
    if (const char* r = std::getenv("AIVERSE_CLIP_REPLAY")) impl_->envReplay = std::max(0.0, std::atof(r));
}

ClientClip::~ClientClip() { shutdown(); }

bool ClientClip::configure(const Json& manifest) {
    Impl& m = *impl_;
    const Json& c = manifest["clips"];
    m.enabled = c.isObject() ? c["enabled"].boolean(true) : c.boolean(true);
    m.config = {};
    if (c.isObject()) {
        m.config.fps = int(c.getInt("fps", 30));
        m.config.maxWidth = int(c.getInt("maxWidth", 1920));
        m.config.maxHeight = int(c.getInt("maxHeight", 1080));
        m.config.bitrateKbps = int(c.getInt("bitrateKbps", 8000));
        m.config.sound = c.getBool("sound", true);
        m.config.replaySeconds = std::clamp(c["replaySeconds"].toDouble(0), 0.0, 300.0);
    }
    if (m.envReplay > 0) m.config.replaySeconds = std::min(m.envReplay, 300.0);
    if (const char* f = std::getenv("AIVERSE_CLIP_FPS")) m.config.fps = std::max(1, std::atoi(f));
    if (!m.envPath.empty()) m.enabled = true;   // a tool asked for a clip
    return m.enabled;
}

void ClientClip::onEvent(const platform::Event& e, bool allowed) {
    if (!impl_->enabled) return;
    if (e.type == platform::EventType::FocusLost) { impl_->adapter.focusLost(); return; }
    if (!allowed) {
        if (e.type == platform::EventType::KeyDown || e.type == platform::EventType::KeyUp) impl_->adapter.cancelKeyboard();
        return;
    }
    impl_->adapter.onEvent(e);
}

void ClientClip::frame(gfx::Device& device, audio::AudioEngine& audio, double dt, bool inMatch, const Notice& notice) {
    Impl& m = *impl_;
    if (!m.enabled) return;
    m.adapter.pollGamepads();
    const auto events = m.flow.update(float(dt));
    if (video::clipToggleRequested(events)) toggle(audio, notice);
    if (video::replaySaveRequested(events)) saveReplay(notice);
    // Instant replay: kept during matches (a tool run without a map keeps it from the first frame).
    // A screenshot run keeps the frame read-back for the platform (one capture slot per frame, the last request
    // wins), so a replay from game.json stays off there; one asked for by AIVERSE_CLIP_REPLAY still runs.
    const bool replayWanted = m.config.replaySeconds > 0 && !m.capture.recording() &&
                              (!m.screenshotRun || m.envReplay > 0) &&
                              (inMatch || (m.envReplay > 0 && !m.envWaitMatch));
    if (replayWanted && !m.replay.recording()) m.startReplay(audio);
    else if (!replayWanted && m.replay.recording()) m.stopReplay();
    if (m.replay.recording()) {
        const int64_t t = m.clockUs();
        // A slow start (the match still loading, a window in the background) may hold no picture yet when the time
        // comes: wait for the first ones, at most 30 s more, rather than save nothing.
        const bool held = m.replay.status().frames > 0 || double(t) >= (m.envSeconds + 30) * 1e6;
        if (m.envReplay > 0 && !m.envPath.empty() && !m.replayAsked && m.replaySaved == 0 && m.envSeconds > 0 && double(t) >= m.envSeconds * 1e6 && held) {
            m.replayAsked = m.replay.saveReplay(m.envPath);
            if (!m.replayAsked && m.envQuit) platform::requestQuit();
        }
        const bool picture = !(m.exitAfterFrames > 0 && m.frameNo + 1 >= m.exitAfterFrames);
        m.replay.frame(device, t, picture);
        if (m.replayDone(notice) && m.envReplay > 0 && m.envQuit) platform::requestQuit();
    }
    if (!m.envPath.empty() && !m.envStarted && m.envReplay <= 0 && (inMatch || !m.envWaitMatch)) {
        m.envStarted = true;
        if (!m.start(audio, m.envPath, notice) && m.envQuit) platform::requestQuit();
    }
    if (m.capture.recording()) {
        const int64_t t = m.clockUs();
        if (m.envSeconds > 0 && double(t) >= m.envSeconds * 1e6) {
            m.stop(notice);
            if (m.envStarted && m.envQuit) platform::requestQuit();
        }
        // The platform reads the last frame of a capture run back for its screenshot: leave that frame to it.
        const bool picture = !(m.exitAfterFrames > 0 && m.frameNo + 1 >= m.exitAfterFrames);
        if (m.capture.recording()) m.capture.frame(device, t, picture);
    }
    if (m.capture.pumpFinish(&m.last) && m.announcePending) m.announce(notice);
    m.gameUs += std::max(0.0, dt) * 1e6;
    ++m.frameNo;
}

bool ClientClip::toggle(audio::AudioEngine& audio, const Notice& notice) {
    Impl& m = *impl_;
    if (!m.enabled) return false;
    if (m.capture.recording()) { m.stop(notice); return false; }
    return m.start(audio, Impl::defaultPath(), notice);
}

bool ClientClip::recording() const { return impl_->capture.recording(); }

bool ClientClip::saveReplay(const Notice&) {
    Impl& m = *impl_;
    if (!m.enabled || !m.replay.recording() || m.replayAsked) return false;
    const video::ClipStatus held = m.replay.status();
    std::fprintf(stderr, "[clip] saving replay: %llu pictures held (%dx%d, %.2f s, %s), %llu dropped, %llu slots without a game frame%s%s\n",
                 (unsigned long long)held.frames, held.width, held.height, double(held.durationUs) / 1e6, held.videoBackend.c_str(),
                 (unsigned long long)held.dropped, (unsigned long long)held.missed, held.ok ? "" : ", error: ", held.error.c_str());
    m.replayAsked = m.replay.saveReplay(Impl::defaultPath("replay"));
    return m.replayAsked;   // "replay" notice once the file is written (frame)
}

void ClientClip::shutdown(const Notice& notice) {
    impl_->stop(notice);
    impl_->stopReplay();
    for (int i = 0; i < 2000 && !impl_->capture.pumpFinish(); ++i) {}   // unthreaded asynchronous encoders: drain
}

const video::ClipStatus& ClientClip::last() const { return impl_->last; }

} // namespace aiverse::client
