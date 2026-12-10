#pragma once
// aiverse_tests helpers: synthetic WAV clips, offline audio rendering.
#include "UnitTests.h"
#include "engine/audio/Audio.h"
#include "tools/audiopack/AudioPack.h"
namespace {

// 16-bit PCM WAV in memory: a sine of `hz` (0 = silence).
inline std::string makeWav(int rate, int channels, float seconds, float hz) {
    const uint32_t frames = uint32_t(float(rate) * seconds), bytes = frames * uint32_t(channels) * 2;
    std::string s;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 0xFF); };
    auto u16 = [&](uint32_t v) { s += char(v & 0xFF); s += char((v >> 8) & 0xFF); };
    s += "RIFF"; u32(36 + bytes); s += "WAVEfmt "; u32(16); u16(1); u16(uint32_t(channels)); u32(uint32_t(rate));
    u32(uint32_t(rate * channels * 2)); u16(uint32_t(channels * 2)); u16(16); s += "data"; u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) u16(uint32_t(uint16_t(int16_t(std::lrint(std::sin(6.2831853 * hz * i / rate) * 16000)))));
    return s;
}

inline std::unique_ptr<audio::AudioEngine> offlineAudio(int maxVoices = 32) {
    auto a = std::make_unique<audio::AudioEngine>();
    audio::AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    c.maxVoices = maxVoices;
    a->init(c);
    return a;
}

// Renders `seconds` and returns RMS of the left and right channels.
inline std::pair<double, double> renderRms(audio::AudioEngine& a, float seconds) {
    std::vector<float> buf(size_t(48000 * seconds) * 2);
    a.render(buf.data(), int(buf.size() / 2));
    double l = 0, r = 0;
    for (size_t i = 0; i < buf.size(); i += 2) { l += buf[i] * buf[i]; r += buf[i + 1] * buf[i + 1]; }
    return {std::sqrt(l / double(buf.size() / 2)), std::sqrt(r / double(buf.size() / 2))};
}

inline bool loadBank(audio::AudioEngine& a, const std::string& json, std::string* err = nullptr,
              const std::map<std::string, std::string>& files = {}) {
    return a.loadBank(Json::parse(json), [&](const std::string& p, std::string& out) {
        auto it = files.find(p);
        if (it == files.end()) return false;
        out = it->second;
        return true;
    }, err);
}

inline std::string readSource(const std::string& rel) {
    // "templates/<id>/..." are the sample games, installed from the package catalog (AIVERSE_TEMPLATES_DIR)
    const std::string path = rel.rfind("templates/", 0) == 0 ? std::string(AIVERSE_TEMPLATES_DIR) + "/" + rel.substr(10)
                                                             : std::string(AIVERSE_SOURCE_DIR) + "/" + rel;
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

} // namespace
namespace {
// Fraction of the signal's energy in its sample-to-sample differences: high for bright sounds.
inline double brightness(const std::vector<float>& st) {
    double e = 0, d = 0;
    for (size_t i = 2; i < st.size(); i += 2) { e += st[i] * st[i]; const double x = st[i] - st[i - 2]; d += x * x; }
    return e > 0 ? d / e : 0;
}
inline std::vector<float> renderBuf(audio::AudioEngine& a, float seconds) {
    std::vector<float> buf(size_t(48000 * seconds) * 2);
    a.render(buf.data(), int(buf.size() / 2));
    return buf;
}
inline double energy(const std::vector<float>& st, size_t from, size_t to) {
    double e = 0;
    for (size_t i = from * 2; i < std::min(st.size(), to * 2); ++i) e += st[i] * st[i];
    return e;
}
} // namespace
namespace {
// 16-bit mono WAV from a function of time
inline std::string wavOf(int rate, float seconds, const std::function<float(float)>& f) {
    std::vector<int16_t> pcm(size_t(float(rate) * seconds));
    for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = int16_t(std::lrint(std::clamp(f(float(i) / float(rate)), -1.0f, 1.0f) * 20000.0f));
    return audiopack::encodeWav(pcm, 1, rate);
}
inline float tone(float hz, float t) { return std::sin(6.2831853f * hz * t); }
// Amplitude of `hz` in the left channel of `st` between two times (Goertzel).
inline double level(const std::vector<float>& st, double hz, double from, double to) {
    const size_t a = size_t(from * 48000), b = std::min(st.size() / 2, size_t(to * 48000));
    if (b <= a) return 0;
    const double w = 6.283185307 * hz / 48000, c = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = a; i < b; ++i) { const double s0 = st[i * 2] + c * s1 - s2; s2 = s1; s1 = s0; }
    return 2 * std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / double(b - a);
}
} // namespace
