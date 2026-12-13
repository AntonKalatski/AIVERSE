#include "VoiceChat.h"

#include "engine/data/Json.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace aiverse::voice {
namespace {
constexpr double kSpeakingHoldSec = 0.3;
constexpr double kVoiceIdleStopSec = 2.0;     // mixer voice released after this much silence
constexpr size_t kFeedTarget = size_t(kVoiceFrameSamples) * 3;   // keep ~60 ms queued for the mixer

float rmsDb(std::span<const float> x) {
    double e = 0;
    for (float v : x) e += double(v) * v;
    return float(10.0 * std::log10(std::max(e / double(std::max<size_t>(1, x.size())), 1e-12)));
}
} // namespace

VoiceChat::VoiceChat(audio::AudioEngine* engine, VoiceLink link, VoiceChatSettings s, uint32_t localId)
    : engine_(engine), link_(std::move(link)), settings_(std::move(s)), localId_(localId),
      tx_(localId, TransmitterSettings{settings_.mode, settings_.channel, settings_.capture, settings_.encoder}),
      frame_(size_t(kVoiceFrameSamples)) {}

VoiceChat::~VoiceChat() {
    for (auto& [_, s] : speakers_) stopVoice(*s);
    capture_.close();
}

bool VoiceChat::startCapture(bool nullBackend) {
    audio::CaptureConfig c;
    c.sampleRate = kVoiceSampleRate;
    c.device = settings_.inputDevice;
    c.nullBackend = nullBackend;
    pending_.clear();
    return capture_.open(c);
}

void VoiceChat::stopCapture() { capture_.close(); pending_.clear(); }

void VoiceChat::setMode(TalkMode m) {
    settings_.mode = m;
    auto t = tx_.settings();
    t.mode = m;
    tx_.apply(t);
}

void VoiceChat::setChannel(uint8_t c) { settings_.channel = c; tx_.setChannel(c); }

void VoiceChat::setWhisperTarget(uint32_t target) {
    if (link_.control.whisper) link_.control.whisper(target);
    if (target) setChannel(uint8_t(VoiceChannel::Direct));
}

VoiceChat::Speaker& VoiceChat::speaker(uint32_t id) {
    auto& p = speakers_[id];
    if (!p) p = std::make_unique<Speaker>(id);
    return *p;
}

void VoiceChat::setSpeakerPosition(uint32_t id, float x, float y, float z) {
    Speaker& s = speaker(id);
    s.hasPos = true; s.x = x; s.y = y; s.z = z;
    if (engine_ && s.voice != audio::kNoVoice && s.positional) engine_->setVoicePosition(s.voice, x, y, z);
}

void VoiceChat::clearSpeakerPosition(uint32_t id) { if (auto it = speakers_.find(id); it != speakers_.end()) it->second->hasPos = false; }

void VoiceChat::setListenerPose(float x, float y, float z) {
    if (!link_.control.pose || (lastPose_ >= 0 && time_ - lastPose_ < 0.2)) return;
    lastPose_ = time_;
    link_.control.pose(x, y, z);
}

void VoiceChat::setMuted(uint32_t id, bool muted) {
    if (muted) settings_.muted.insert(id); else settings_.muted.erase(id);
    if (link_.control.mute) link_.control.mute(id, muted);
    if (muted) if (auto it = speakers_.find(id); it != speakers_.end()) { stopVoice(*it->second); it->second->jitter.reset(); }
}

void VoiceChat::setBlocked(uint32_t id, bool blocked) {
    if (link_.control.block) link_.control.block(id, blocked);
    if (blocked) setMuted(id, true);
}

float VoiceChat::gainOf(uint32_t id) const {
    const auto it = settings_.speakerVolume.find(id);
    return std::clamp(settings_.outputVolume, 0.f, 2.f) * (it == settings_.speakerVolume.end() ? 1.f : std::clamp(it->second, 0.f, 2.f));
}

void VoiceChat::setSpeakerVolume(uint32_t id, float v) {
    settings_.speakerVolume[id] = std::clamp(v, 0.f, 2.f);
    if (auto it = speakers_.find(id); engine_ && it != speakers_.end() && it->second->voice != audio::kNoVoice) {
        audio::VoiceParams p; p.volume = gainOf(id);
        engine_->setVoice(it->second->voice, p);
    }
}

void VoiceChat::setOutputVolume(float v) {
    settings_.outputVolume = std::clamp(v, 0.f, 2.f);
    for (auto& [id, s] : speakers_) if (engine_ && s->voice != audio::kNoVoice) { audio::VoiceParams p; p.volume = gainOf(id); engine_->setVoice(s->voice, p); }
}

void VoiceChat::apply(const VoiceChatSettings& s) {
    const bool deviceChanged = s.inputDevice != settings_.inputDevice;
    settings_ = s;
    tx_.apply(TransmitterSettings{s.mode, s.channel, s.capture, s.encoder});
    if (deviceChanged && capture_.isDevice()) startCapture();
    setOutputVolume(s.outputVolume);
}

void VoiceChat::startVoice(Speaker& s) {
    if (!engine_ || s.voice != audio::kNoVoice) return;
    audio::PlayParams p;
    p.volume = gainOf(s.id);
    s.positional = s.channel == uint8_t(VoiceChannel::Proximity) && s.hasPos;
    audio::DistanceDef d;
    d.model = audio::Rolloff::Linear;
    d.minDistance = settings_.proximityMin;
    d.maxDistance = std::max(settings_.proximityMax, settings_.proximityMin + 0.1f);
    d.reverb = 0.5f;
    if (s.positional) { p.positional = true; p.x = s.x; p.y = s.y; p.z = s.z; }
    s.feed->drain();
    s.voice = engine_->playFeed(s.feed, audio::Bus::Voice, p, s.positional ? &d : nullptr, 100, settings_.duckGame);
}

void VoiceChat::stopVoice(Speaker& s) {
    if (engine_ && s.voice != audio::kNoVoice) engine_->stop(s.voice, 0.05f);
    s.voice = audio::kNoVoice;
}

void VoiceChat::setPaused(bool paused) {
    paused_ = paused;
    capture_.setPaused(paused);
    if (paused) {
        for (auto& [_, s] : speakers_) { stopVoice(*s); s->jitter.reset(); }
        pending_.clear();
    }
}

void VoiceChat::update(double dt, uint64_t nowMs) {
    const double prev = time_;
    time_ += std::max(0.0, dt);
    if (paused_) {   // keep the network drained so nothing old plays on resume
        std::vector<uint8_t> b;
        while (link_.recv && link_.recv(b)) ++stats_.packetsDropped;
        return;
    }
    // ---- capture -> transmitter -> network
    if (capture_.ok()) {
        float buf[1024];
        size_t n;
        while ((n = capture_.read(buf, 1024)) > 0) pending_.insert(pending_.end(), buf, buf + n);
        size_t off = 0;
        while (pending_.size() - off >= size_t(kVoiceFrameSamples)) {
            std::copy_n(pending_.begin() + long(off), kVoiceFrameSamples, frame_.begin());
            off += size_t(kVoiceFrameSamples);
            ++stats_.framesCaptured;
            out_.clear();
            tx_.process(frame_, out_);
            for (auto& d : out_) if (link_.send && link_.send(d)) ++stats_.packetsSent;
        }
        pending_.erase(pending_.begin(), pending_.begin() + long(off));
        if (pending_.size() > size_t(kVoiceFrameSamples) * 50) pending_.clear();   // a long stall: drop, never lag behind
    }
    // ---- network -> jitter buffers
    std::vector<uint8_t> b;
    for (int k = 0; k < 1024 && link_.recv && link_.recv(b); ++k) {
        auto p = decodeVoicePacket(b.data(), b.size());
        if (!p || (localId_ && p->speaker == localId_) || settings_.muted.count(p->speaker)) { ++stats_.packetsDropped; continue; }
        ++stats_.packetsReceived;
        Speaker& s = speaker(p->speaker);
        s.jitter.push(*p, nowMs);
        s.lastPacket = time_;
        if (!p->payload.empty()) s.channel = p->channel;
    }
    // ---- jitter buffers -> mixer feeds (or the sink when headless)
    const int clockFrames = int(std::floor(time_ * 50.0) - std::floor(prev * 50.0));   // 20 ms ticks this update
    for (auto& [id, sp] : speakers_) {
        Speaker& s = *sp;
        int budget = engine_ ? 16 : std::clamp(clockFrames, 0, 16);
        while (budget-- > 0) {
            if (engine_ && s.voice != audio::kNoVoice && s.feed->available() >= kFeedTarget) break;
            const FrameKind kind = s.jitter.pull(frame_);
            if (kind == FrameKind::Silence && !s.jitter.playing()) break;
            s.levelDb = rmsDb(frame_);
            s.lastAudio = time_;
            if (engine_) {
                // Proximity needs a known position; switch between 2D and 3D only between talk spurts.
                if (s.voice == audio::kNoVoice) startVoice(s);
                s.feed->write(frame_.data(), frame_.size());
            }
            if (sink_) sink_(id, frame_);
        }
        if (s.voice != audio::kNoVoice && s.lastAudio >= 0 && time_ - s.lastAudio > kVoiceIdleStopSec) stopVoice(s);
        if (s.voice != audio::kNoVoice && s.positional && s.hasPos && engine_) engine_->setVoicePosition(s.voice, s.x, s.y, s.z);
    }
}

std::vector<SpeakerInfo> VoiceChat::speakers() const {
    std::vector<SpeakerInfo> out;
    for (const auto& [id, s] : speakers_) {
        SpeakerInfo i;
        i.id = id;
        i.speaking = s->lastAudio >= 0 && time_ - s->lastAudio <= kSpeakingHoldSec && s->levelDb > -60.f;
        i.levelDb = s->levelDb;
        i.channel = s->channel;
        i.muted = settings_.muted.count(id) != 0;
        i.volume = gainOf(id);
        i.positional = s->positional;
        i.net = s->jitter.stats();
        out.push_back(i);
    }
    return out;
}

// Settings blob: integers only (percent, dB), so the text is stable across platforms.
std::string VoiceChat::saveSettings() const {
    Json j = Json::object();
    const char* mode = settings_.mode == TalkMode::OpenMic ? "open" : settings_.mode == TalkMode::Muted ? "muted" : "ptt";
    j.set("mode", Json::string(mode));
    j.set("channel", Json::number(int64_t(settings_.channel)));
    j.set("device", Json::string(settings_.inputDevice));
    j.set("volume", Json::number(int64_t(std::lround(settings_.outputVolume * 100))));
    j.set("denoise", Json::fromBool(settings_.capture.denoise));
    j.set("denoiseDb", Json::number(int64_t(std::lround(settings_.capture.denoiseDb))));
    j.set("agc", Json::fromBool(settings_.capture.agc));
    j.set("sensitivityDb", Json::number(int64_t(std::lround(settings_.capture.vadThresholdDb))));
    j.set("bitrate", Json::number(int64_t(settings_.encoder.bitrate)));
    j.set("duck", Json::number(int64_t(std::lround(settings_.duckGame * 100))));
    Json vols = Json::object();
    for (auto& [id, v] : settings_.speakerVolume) vols.set(std::to_string(id), Json::number(int64_t(std::lround(v * 100))));
    j.set("speakerVolume", vols);
    Json muted = Json::array();
    for (uint32_t id : settings_.muted) muted.push(Json::number(int64_t(id)));
    j.set("muted", muted);
    return j.dump(0);
}

bool VoiceChat::loadSettings(const std::string& text) {
    Json j;
    try { j = Json::parse(text); } catch (...) { return false; }
    if (!j.isObject()) return false;
    VoiceChatSettings s = settings_;
    const std::string mode = j.getStr("mode", "ptt");
    s.mode = mode == "open" ? TalkMode::OpenMic : mode == "muted" ? TalkMode::Muted : TalkMode::PushToTalk;
    s.channel = uint8_t(std::clamp<int64_t>(j.getInt("channel", s.channel), 0, 255));
    s.inputDevice = j.getStr("device", "");
    s.outputVolume = float(std::clamp<int64_t>(j.getInt("volume", 100), 0, 200)) / 100.f;
    s.capture.denoise = j.getBool("denoise", true);
    s.capture.denoiseDb = float(std::clamp<int64_t>(j.getInt("denoiseDb", 24), 0, 40));
    s.capture.agc = j.getBool("agc", true);
    s.capture.vadThresholdDb = float(std::clamp<int64_t>(j.getInt("sensitivityDb", 9), 3, 30));
    s.encoder.bitrate = int(std::clamp<int64_t>(j.getInt("bitrate", 24000), 6000, 64000));
    s.duckGame = float(std::clamp<int64_t>(j.getInt("duck", 30), 0, 100)) / 100.f;
    s.speakerVolume.clear();
    for (auto& [k, v] : j["speakerVolume"].members()) {
        char* end = nullptr;
        const unsigned long id = std::strtoul(k.c_str(), &end, 10);
        if (end && *end == 0 && !k.empty()) s.speakerVolume[uint32_t(id)] = float(std::clamp<int64_t>(v.integer(100), 0, 200)) / 100.f;
    }
    s.muted.clear();
    const Json& m = j["muted"];
    for (size_t i = 0; i < m.size(); ++i) s.muted.insert(uint32_t(m[i].integer(0)));
    apply(s);
    return true;
}

} // namespace aiverse::voice
