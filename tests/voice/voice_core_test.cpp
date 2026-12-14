// VOICE core tests (stage V1): wire format, FFT, noise suppression, VAD, Opus round trip, jitter buffer under loss and
// jitter, transmitter gate. Signals are synthetic and seeded: a harmonic "voice" with formants and syllable envelope,
// white noise background. Thresholds are stated next to each check.
#include "voice/JitterBuffer.h"
#include "voice/VoiceCodec.h"
#include "voice/VoiceDsp.h"
#include "voice/VoiceFormat.h"
#include "voice/VoiceTransmitter.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <new>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numbers>
#include <random>
#include <vector>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

using namespace aiverse::voice;

// Allocation counter for the hot-path budget (testBudget): counts operator new while g_countAllocs is set.
// ThreadSanitizer's static runtime defines operator new/delete itself (a replacement does not link), so under TSan
// the counter is off and the allocation check is skipped.
#if defined(__SANITIZE_THREAD__)
#define AIVERSE_VOICE_TEST_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define AIVERSE_VOICE_TEST_TSAN 1
#endif
#endif
static std::atomic<bool> g_countAllocs{false};
static std::atomic<long> g_allocs{0};
#if !defined(AIVERSE_VOICE_TEST_TSAN)
void* operator new(std::size_t n) {
    if (g_countAllocs.load(std::memory_order_relaxed)) g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
// The nothrow forms (std::stable_sort's buffer) must use the same heap as delete; their default calls operator new anyway.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    try { return operator new(n); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
#endif

namespace {
int g_failed = 0;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } \
    } while (0)

constexpr float kPi = std::numbers::pi_v<float>;
constexpr int F = kVoiceFrameSamples;

// Portable seeded generator: std::*_distribution output differs between libstdc++ and libc++ (Mac), so the synthetic
// signals and the simulated network must not use them, or each platform tests a different packet schedule.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float uniform() { return float(next() >> 40) * (1.f / 16777216.f); }       // [0, 1)
    float uniform(float a, float b) { return a + (b - a) * uniform(); }
    int uniformInt(int lo, int hi) { return lo + int(next() % uint64_t(hi - lo + 1)); } // [lo, hi]
    float gauss() {                                                                  // Box-Muller
        const float u1 = std::max(uniform(), 1e-7f), u2 = uniform();
        return std::sqrt(-2.f * std::log(u1)) * std::cos(2.f * kPi * u2);
    }
};

struct Signal {
    std::vector<float> clean, noisy;
    std::vector<bool> speechFrame; // ground truth per 20 ms frame
};

// 1.5 s of silence, then alternating 1.0 s speech / 0.6 s pause; noise at noiseDb dBFS RMS.
Signal makeSignal(float seconds, float noiseDb, uint32_t seed) {
    Signal s;
    const int n = int(seconds * kVoiceSampleRate) / F * F;
    s.clean.assign(size_t(n), 0.f);
    s.noisy.assign(size_t(n), 0.f);
    s.speechFrame.assign(size_t(n / F), false);
    Rng rng(seed);
    const float noiseRms = std::pow(10.f, noiseDb / 20.f);
    double phase = 0.0;
    for (int i = 0; i < n; ++i) {
        const float t = float(i) / kVoiceSampleRate;
        bool speech = false;
        if (t >= 1.5f) speech = std::fmod(t - 1.5f, 1.6f) < 1.0f;
        float v = 0.f;
        if (speech) {
            const float local = std::fmod(t - 1.5f, 1.6f);
            const float f0 = 120.f + 40.f * std::sin(2.f * kPi * 0.7f * t);
            phase += 2.0 * double(kPi) * double(f0) / kVoiceSampleRate;
            const float env = 0.5f - 0.5f * std::cos(2.f * kPi * 4.f * local); // syllables at 4 Hz
            const float fade = std::min({1.f, local / 0.03f, (1.f - local) / 0.03f});
            for (int k = 1; k * f0 < 4000.f; ++k) {
                const float f = k * f0;
                const float formant = std::exp(-std::pow((f - 600.f) / 250.f, 2.f)) + 0.6f * std::exp(-std::pow((f - 1700.f) / 300.f, 2.f)) +
                                      0.3f * std::exp(-std::pow((f - 2600.f) / 350.f, 2.f)) + 0.05f;
                v += formant * std::sin(float(k * phase));
            }
            v *= 0.08f * env * fade;
        }
        s.clean[size_t(i)] = v;
        s.noisy[size_t(i)] = v + noiseRms * rng.gauss();
        if (speech) s.speechFrame[size_t(i / F)] = true;
    }
    return s;
}

double power(const std::vector<float>& x, size_t from, size_t to) {
    double e = 0;
    to = std::min(to, x.size());
    for (size_t i = from; i < to; ++i) e += double(x[i]) * x[i];
    return e / double(std::max<size_t>(1, to - from));
}

std::vector<float> frameEnvelope(const std::vector<float>& x, size_t offset = 0) {
    std::vector<float> env;
    for (size_t i = offset; i + F <= x.size(); i += F) env.push_back(float(std::sqrt(power(x, i, i + F))));
    return env;
}

double correlation(const std::vector<float>& a, const std::vector<float>& b) {
    const size_t n = std::min(a.size(), b.size());
    double ma = 0, mb = 0;
    for (size_t i = 0; i < n; ++i) { ma += a[i]; mb += b[i]; }
    ma /= double(n); mb /= double(n);
    double sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < n; ++i) { sab += (a[i] - ma) * (b[i] - mb); saa += (a[i] - ma) * (a[i] - ma); sbb += (b[i] - mb) * (b[i] - mb); }
    return sab / std::sqrt(std::max(saa * sbb, 1e-30));
}

// ------------------------------------------------------------------
void testWireFormat() {
    VoicePacket p{0xA1B2C3D4u, uint8_t(VoiceChannel::Proximity), 65535, VoiceFlagFec, {1, 2, 3, 4, 5}};
    std::vector<uint8_t> b;
    CHECK(encodeVoicePacket(p, b), "encode");
    CHECK(b.size() == kVoiceHeaderSize + 5, "size %zu", b.size());
    auto q = decodeVoicePacket(b.data(), b.size());
    CHECK(q && q->speaker == p.speaker && q->channel == p.channel && q->seq == 65535 && q->flags == VoiceFlagFec && q->payload == p.payload, "roundtrip");
    auto h = peekVoicePacket(b.data(), b.size());
    CHECK(h && h->size == 5 && h->speaker == p.speaker, "peek");
    VoicePacket end{7, 0, 3, VoiceFlagEndOfTalk, {}};
    std::vector<uint8_t> e;
    CHECK(encodeVoicePacket(end, e) && e.size() == kVoiceHeaderSize, "end marker size");
    auto ed = decodeVoicePacket(e.data(), e.size());
    CHECK(ed && ed->payload.empty() && (ed->flags & VoiceFlagEndOfTalk), "end marker decode");
    // Malformed inputs.
    CHECK(!decodeVoicePacket(b.data(), b.size() - 1), "short");
    auto bad = b; bad.push_back(0);
    CHECK(!decodeVoicePacket(bad.data(), bad.size()), "trailing");
    bad = b; bad[0] = 0;
    CHECK(!decodeVoicePacket(bad.data(), bad.size()), "magic");
    bad = b; bad[1] = 99;
    CHECK(!decodeVoicePacket(bad.data(), bad.size()), "version");
    CHECK(!decodeVoicePacket(nullptr, 0), "null");
    VoicePacket big{1, 0, 0, 0, std::vector<uint8_t>(kVoiceMaxPayload + 1)};
    std::vector<uint8_t> bb;
    CHECK(!encodeVoicePacket(big, bb) && bb.empty(), "oversize refused");
    CHECK(seqDelta(65535, 1) == 2 && seqDelta(1, 65535) == -2, "seq wrap");
}

void testFft() {
    std::vector<std::complex<float>> a(1024), ref;
    Rng rng(3);
    for (auto& v : a) v = {rng.uniform(-1.f, 1.f), 0.f};
    ref = a;
    fftInPlace(a, false);
    fftInPlace(a, true);
    float err = 0;
    for (size_t i = 0; i < a.size(); ++i) err = std::max(err, std::abs(a[i] - ref[i]));
    CHECK(err < 1e-5f, "fft inverse error %g", double(err));
}

void testNoiseSuppression() {
    const Signal s = makeSignal(8.f, -38.f, 11);
    std::vector<float> out = s.noisy;
    NoiseSuppressor ns;
    for (size_t i = 0; i < out.size(); i += F) ns.process(std::span<float>(out.data() + i, F));
    // Align: the suppressor delays by kDenoiseLatencySamples.
    std::vector<float> aligned(out.begin() + kDenoiseLatencySamples, out.end());
    std::vector<float> noiseIn, noiseOut, speechIn, speechOut, cleanS;
    double nIn = 0, nOut = 0, sIn = 0, sOut = 0;
    int nCount = 0, sCount = 0;
    const size_t start = size_t(3 * kVoiceSampleRate); // past convergence
    for (size_t f = start / F; f + 1 < aligned.size() / F; ++f) {
        // Skip frames next to a transition (window smear).
        const bool sp = s.speechFrame[f];
        if (f == 0 || s.speechFrame[f - 1] != sp || s.speechFrame[f + 1] != sp) continue;
        const size_t a = f * F, b = a + F;
        if (sp) { sIn += power(s.clean, a, b); sOut += power(aligned, a, b); ++sCount; }
        else { nIn += power(s.noisy, a, b); nOut += power(aligned, a, b); ++nCount; }
    }
    const double attenuationDb = 10 * std::log10(nIn / std::max(nOut, 1e-30));
    const double speechDb = 10 * std::log10(sOut / std::max(sIn, 1e-30));
    std::printf("denoise: noise attenuation %.1f dB, speech level change %.1f dB (%d noise / %d speech frames)\n", attenuationDb, speechDb, nCount, sCount);
    CHECK(attenuationDb >= 12.0, "noise attenuation %.1f dB < 12 dB", attenuationDb);
    CHECK(speechDb > -4.0 && speechDb < 2.0, "speech level change %.1f dB outside (-4, 2)", speechDb);
    // SNR gain over the whole post-convergence part: residual = output - clean.
    double eSig = 0, eNoiseIn = 0, eNoiseOut = 0;
    for (size_t i = start; i < aligned.size(); ++i) {
        eSig += double(s.clean[i]) * s.clean[i];
        eNoiseIn += double(s.noisy[i] - s.clean[i]) * (s.noisy[i] - s.clean[i]);
        eNoiseOut += double(aligned[i] - s.clean[i]) * (aligned[i] - s.clean[i]);
    }
    const double snrIn = 10 * std::log10(eSig / eNoiseIn), snrOut = 10 * std::log10(eSig / eNoiseOut);
    std::printf("denoise: SNR %.1f dB -> %.1f dB\n", snrIn, snrOut);
    CHECK(snrOut - snrIn >= 5.0, "SNR gain %.1f dB < 5 dB", snrOut - snrIn);
    // Pure bin update: a bin at the noise floor goes to the floor gain, a loud bin opens.
    DenoiseParams p;
    DenoiseBin quiet{1.f, 1.f, 1.f, 1.f}; // as NoiseSuppressor::reset(): floor starts high and converges down
    float gq = 1.f;
    for (int i = 0; i < 300; ++i) gq = denoiseBinUpdate(quiet, 1e-6f, p);
    CHECK(std::fabs(20 * std::log10(gq) + p.strengthDb) < 0.5f, "noise bin gain %g", double(gq));
    float gl = denoiseBinUpdate(quiet, 1e-2f, p);
    gl = denoiseBinUpdate(quiet, 1e-2f, p);
    CHECK(gl > 0.9f, "speech bin gain %g", double(gl));
}

void testVad() {
    const Signal s = makeSignal(10.f, -45.f, 21);
    CaptureChain chain;
    std::vector<float> x = s.noisy;
    const int delayFrames = kDenoiseLatencySamples / F; // 1 full frame (1024 samples ~ 1.07 frames)
    int speechHit = 0, speechTotal = 0, silenceFalse = 0, silenceTotal = 0;
    std::vector<bool> verdict;
    for (size_t i = 0; i + F <= x.size(); i += F) verdict.push_back(chain.process(std::span<float>(x.data() + i, F)));
    for (size_t f = size_t(2 * kVoiceSampleRate / F); f + delayFrames + 1 < verdict.size(); ++f) {
        const bool truth = s.speechFrame[f];
        const bool v = verdict[f + delayFrames + 1];
        // Exclude the hangover window after speech from the false-positive count.
        bool nearSpeech = false;
        for (int k = 1; k <= 14 && f >= size_t(k); ++k) nearSpeech |= s.speechFrame[f - size_t(k)];
        if (truth) { ++speechTotal; speechHit += v; }
        else if (!nearSpeech) { ++silenceTotal; silenceFalse += v; }
    }
    const double hit = double(speechHit) / speechTotal, fa = double(silenceFalse) / std::max(1, silenceTotal);
    std::printf("vad: speech detected %.1f%%, false alarms %.1f%% (%d/%d frames)\n", hit * 100, fa * 100, speechTotal, silenceTotal);
    // Syllable troughs of the synthetic voice are real silence for ~30 ms; the hangover bridges them.
    CHECK(hit >= 0.85, "vad hit rate %.2f < 0.85", hit);
    CHECK(fa <= 0.05, "vad false alarm %.2f > 0.05", fa);
}

void testCodecRoundTrip() {
    const Signal s = makeSignal(4.f, -60.f, 31);
    VoiceEncoder enc;
    VoiceDecoder dec;
    CHECK(enc.ok() && dec.ok(), "opus create");
    std::vector<float> out(s.clean.size(), 0.f);
    std::vector<uint8_t> pkt;
    size_t bytes = 0;
    int frames = 0;
    for (size_t i = 0; i + F <= s.clean.size(); i += F) {
        const int n = enc.encode(std::span<const float>(s.clean.data() + i, F), pkt);
        CHECK(n > 0 && n <= int(kVoiceMaxPayload), "encode size %d", n);
        bytes += size_t(n);
        ++frames;
        CHECK(dec.decode(pkt, std::span<float>(out.data() + i, F)), "decode");
    }
    const double kbps = double(bytes) * 8.0 / (frames * 0.02) / 1000.0;
    // Opus VOIP lookahead is 6.5 ms; compare 20 ms envelopes shifted by one frame worth of tolerance.
    const auto a = frameEnvelope(s.clean), b = frameEnvelope(out, 312);
    const double c = correlation(a, b);
    std::printf("opus: %.1f kbit/s average (DTX on silence), envelope correlation %.3f\n", kbps, c);
    CHECK(c > 0.95, "codec envelope correlation %.3f", c);
    CHECK(kbps < 30.0, "bitrate %.1f", kbps);
}

struct NetSim {
    struct InFlight { uint64_t at; std::vector<uint8_t> bytes; };
    std::vector<InFlight> q;
    Rng rng;
    float loss;
    int jitterMs;
    NetSim(float l, int j, uint32_t seed) : rng(seed), loss(l), jitterMs(j) {}
    void send(const std::vector<uint8_t>& b, uint64_t now) {
        if (rng.uniform() < loss) return;
        q.push_back({now + 40 + uint64_t(rng.uniformInt(0, jitterMs)), b});
    }
    template <class Fn> void deliver(uint64_t now, Fn&& fn) {
        std::stable_sort(q.begin(), q.end(), [](auto& x, auto& y) { return x.at < y.at; });
        size_t k = 0;
        for (; k < q.size() && q[k].at <= now; ++k) fn(q[k].bytes, q[k].at);
        q.erase(q.begin(), q.begin() + long(k));
    }
};

void runLossCase(float loss, int jitterMs, double minCorr, uint32_t seed) {
    const Signal s = makeSignal(12.f, -55.f, 41);
    TransmitterSettings ts;
    ts.mode = TalkMode::PushToTalk;
    ts.encoder.expectedLossPct = int(loss * 100);
    // Transport test: no DTX (pauses would end talk spurts) and no level-changing DSP (shape compare stays exact).
    ts.encoder.dtx = false;
    ts.capture.agc = ts.capture.denoise = ts.capture.highPass = false;
    VoiceTransmitter tx(42, ts);
    tx.setTalkHeld(true);
    JitterBuffer jb;
    NetSim net(loss, jitterMs, 77 + uint32_t(loss * 100) + 1000u * seed);
    std::vector<float> in = s.clean, out;
    std::vector<std::vector<uint8_t>> dgrams;
    std::vector<float> frame(F);
    const int total = int(in.size() / F);
    for (int f = 0; f < total + 20; ++f) {
        const uint64_t now = uint64_t(f) * 20;
        if (f < total) {
            std::copy(in.begin() + f * F, in.begin() + (f + 1) * F, frame.begin());
            dgrams.clear();
            tx.process(frame, dgrams);
            for (auto& d : dgrams) net.send(d, now);
        }
        net.deliver(now, [&](const std::vector<uint8_t>& b, uint64_t at) {
            auto p = decodeVoicePacket(b.data(), b.size());
            if (p) jb.push(*p, at);
        });
        jb.pull(frame);
        out.insert(out.end(), frame.begin(), frame.end());
    }
    // The receiver plays the stream later by network delay + buffer; find the lag with the best envelope match.
    // The transmitter's own DSP (denoise delay, AGC) changes the level: correlation is shape-only.
    const auto a = frameEnvelope(in);
    double best = -1;
    int bestLag = 0;
    for (int lag = 0; lag < 30; ++lag) {
        std::vector<float> b = frameEnvelope(out, size_t(lag) * F);
        const double c = correlation(a, b);
        if (c > best) { best = c; bestLag = lag; }
    }
    const auto& st = jb.stats();
    std::printf("jitter: seed %u loss %.0f%% jitter %d ms -> corr %.3f at lag %d frames; decoded %u fec %u concealed %u late %u dropped %u spurts %u jitter %.1f ms target %d\n",
                seed, loss * 100, jitterMs, best, bestLag, st.decoded, st.fec, st.concealed, st.late, st.dropped, st.talkSpurts, double(st.jitterMs), st.targetFrames);
    CHECK(best >= minCorr, "loss %.0f%%: correlation %.3f < %.2f", loss * 100, best, minCorr);
    if (loss > 0) CHECK(st.fec > 0, "loss %.0f%%: no FEC recovery", loss * 100);
    CHECK(st.late <= st.received / 20, "loss %.0f%%: too many late packets %u", loss * 100, st.late);
    CHECK(st.talkSpurts <= 2, "loss %.0f%%: buffer restarted %u times", loss * 100, st.talkSpurts);
}

void testJitterBuffer() {
    // Several network schedules per case: the buffer must hold for any of them, not one lucky seed.
    runLossCase(0.0f, 0, 0.95, 0);
    for (uint32_t seed = 0; seed < 8; ++seed) {
        runLossCase(0.10f, 80, 0.90, seed);
        runLossCase(0.20f, 80, 0.85, seed);
    }
    // Duplicates and late packets are dropped; end-of-talk stops playout.
    JitterBuffer jb;
    VoiceEncoder enc;
    std::vector<float> f(F, 0.f), o(F);
    for (int i = 0; i < F; ++i) f[size_t(i)] = 0.2f * std::sin(2 * kPi * 440.f * i / kVoiceSampleRate);
    std::vector<uint8_t> pay;
    for (uint16_t s = 0; s < 4; ++s) {
        enc.encode(f, pay);
        VoicePacket p{1, 0, s, 0, pay};
        jb.push(p, s * 20u);
        if (s == 1) jb.push(p, s * 20u);
    }
    CHECK(jb.stats().duplicates == 1, "duplicate count %u", jb.stats().duplicates);
    int decoded = 0;
    for (int i = 0; i < 4; ++i) decoded += jb.pull(o) == FrameKind::Decoded;
    CHECK(decoded >= 2, "decoded %d", decoded);
    VoicePacket late{1, 0, 0, 0, pay};
    jb.push(late, 200);
    CHECK(jb.stats().late == 1, "late count %u", jb.stats().late);
    VoicePacket end{1, 0, 4, VoiceFlagEndOfTalk, {}};
    jb.push(end, 100);
    for (int i = 0; i < 3; ++i) jb.pull(o);
    CHECK(!jb.playing(), "end of talk stops playout");
}

void testTransmitterGate() {
    const Signal s = makeSignal(6.f, -50.f, 51);
    std::vector<float> frame(F);
    std::vector<std::vector<uint8_t>> out;
    // Muted: nothing.
    {
        TransmitterSettings ts; ts.mode = TalkMode::Muted;
        VoiceTransmitter tx(1, ts);
        tx.setTalkHeld(true);
        size_t sent = 0;
        for (size_t i = 0; i + F <= s.noisy.size(); i += F) { std::copy_n(s.noisy.begin() + long(i), F, frame.begin()); out.clear(); sent += size_t(tx.process(frame, out)); }
        CHECK(sent == 0, "muted sent %zu", sent);
    }
    // PTT: frames only while held, then exactly one end marker.
    {
        VoiceTransmitter tx(2);
        size_t sent = 0, ends = 0;
        int i = 0;
        for (size_t k = 0; k + F <= s.noisy.size(); k += F, ++i) {
            tx.setTalkHeld(i >= 100 && i < 150);
            std::copy_n(s.noisy.begin() + long(k), F, frame.begin());
            out.clear();
            tx.process(frame, out);
            for (auto& d : out) { auto p = decodeVoicePacket(d.data(), d.size()); if (!p) continue; if (p->flags & VoiceFlagEndOfTalk) ++ends; else ++sent; }
        }
        // 50 frames held; DTX may skip a few silent ones in the speech pause.
        CHECK(sent >= 35 && sent <= 50, "ptt frames %zu", sent);
        CHECK(ends == 1, "ptt end markers %zu", ends);
    }
    // Open mic: sends during speech, little during pauses.
    {
        TransmitterSettings ts; ts.mode = TalkMode::OpenMic;
        VoiceTransmitter tx(3, ts);
        int sentSpeech = 0, sentSilence = 0, speechFrames = 0, silenceFrames = 0;
        int f = 0;
        for (size_t k = 0; k + F <= s.noisy.size(); k += F, ++f) {
            std::copy_n(s.noisy.begin() + long(k), F, frame.begin());
            out.clear();
            tx.process(frame, out);
            if (f < 100) continue;
            const bool truth = s.speechFrame[size_t(f)];
            bool voiceSent = false;
            for (auto& d : out) { auto p = decodeVoicePacket(d.data(), d.size()); if (p && !p->payload.empty()) voiceSent = true; }
            bool nearSpeech = false;
            for (int j = 1; j <= 16 && f >= j; ++j) nearSpeech |= s.speechFrame[size_t(f - j)];
            if (truth) { ++speechFrames; sentSpeech += voiceSent; }
            else if (!nearSpeech) { ++silenceFrames; sentSilence += voiceSent; }
        }
        std::printf("open mic: sent %d/%d speech frames, %d/%d silence frames\n", sentSpeech, speechFrames, sentSilence, silenceFrames);
        CHECK(sentSpeech >= speechFrames * 8 / 10, "open mic speech sent %d/%d", sentSpeech, speechFrames);
        CHECK(sentSilence <= silenceFrames / 10, "open mic silence sent %d/%d", sentSilence, silenceFrames);
    }
}

// Stage V5 budget: CPU per speaker for the client's own chain (HPF + denoise + VAD + AGC + Opus encode) and per remote
// speaker (jitter buffer + Opus decode), and heap allocations per frame after warm-up. Release build; the bound is loose
// (a 20 ms frame must cost well under 20 ms on a slow phone), the measured value goes to the handoff.
// Why the wall-clock bounds of testBudget cannot hold here, or nullptr when they apply.
const char* timingSkipReason() {
#if !(defined(__OPTIMIZE__) || (defined(_MSC_VER) && !defined(_DEBUG)))
    return "unoptimized build";
#else
#if defined(__APPLE__)
    int translated = 0;
    size_t size = sizeof(translated);
    if (sysctlbyname("sysctl.proc_translated", &translated, &size, nullptr, 0) == 0 && translated == 1)
        return "x86_64 under Rosetta translation";
#endif
#if defined(AIVERSE_VOICE_TEST_TSAN)
    return "ThreadSanitizer build";
#endif
    if (const char* env = std::getenv("AIVERSE_SKIP_TIMING_BOUNDS"); env && *env && *env != '0') return "AIVERSE_SKIP_TIMING_BOUNDS";
    return nullptr;
#endif
}

void testBudget() {
    const auto sig = makeSignal(12.f, -45.f, 77);
    const int frames = int(sig.noisy.size()) / F;
    CaptureChain chain;
    VoiceEncoder enc;
    JitterBuffer jb;
    std::vector<float> frame(F), out(F);
    std::vector<uint8_t> pkt;
    pkt.reserve(kVoiceMaxPayload);
    VoicePacket vp;
    vp.payload.reserve(kVoiceMaxPayload);
    double sendNs = 0, recvNs = 0;
    long sendAllocs = 0, recvAllocs = 0;
    const int warm = 50;
    for (int f = 0; f < frames; ++f) {
        std::copy_n(sig.noisy.begin() + size_t(f) * F, F, frame.begin());
        const bool count = f >= warm;
        auto t0 = std::chrono::steady_clock::now();
        g_allocs = 0; g_countAllocs = count;
        chain.process(frame);
        const int bytes = enc.encode(frame, pkt);
        g_countAllocs = false;
        auto t1 = std::chrono::steady_clock::now();
        if (count) { sendNs += std::chrono::duration<double, std::nano>(t1 - t0).count(); sendAllocs += g_allocs; }
        vp.seq = uint16_t(f);
        vp.payload.assign(pkt.begin(), pkt.begin() + std::max(bytes, 0));
        t0 = std::chrono::steady_clock::now();
        g_allocs = 0; g_countAllocs = count;
        jb.push(vp, uint64_t(f) * kVoiceFrameMs);
        jb.pull(out);
        g_countAllocs = false;
        t1 = std::chrono::steady_clock::now();
        if (count) { recvNs += std::chrono::duration<double, std::nano>(t1 - t0).count(); recvAllocs += g_allocs; }
    }
    const int n = frames - warm;
    const double sendUs = sendNs / n / 1000.0, recvUs = recvNs / n / 1000.0;
    std::printf("budget: send chain %.1f us/frame (%.2f%% of a 20 ms frame), %.2f allocs/frame; remote speaker %.1f us/frame "
                "(%.2f%%), %.2f allocs/frame; %d frames\n", sendUs, sendUs / 200.0, double(sendAllocs) / n, recvUs,
                recvUs / 200.0, double(recvAllocs) / n, n);
    // The time bounds hold for optimized native builds. Unoptimized builds and x86_64 binaries translated by Rosetta on
    // Apple silicon (the Mac gate runs those) measure 20x slower or more, so they only report the time; the allocation
    // check applies everywhere.
    const char* skipTiming = timingSkipReason();
    if (!skipTiming) {
        CHECK(sendUs < 4000.0, "send chain %.1f us per 20 ms frame (bound 4 ms)", sendUs);
        CHECK(recvUs < 2000.0, "remote speaker %.1f us per 20 ms frame (bound 2 ms)", recvUs);
    } else {
        std::printf("budget: time bounds not checked (%s)\n", skipTiming);
    }
#if defined(AIVERSE_VOICE_TEST_TSAN)
    std::printf("budget: allocation check not run (ThreadSanitizer owns operator new)\n");
#else
    CHECK(sendAllocs == 0, "send chain allocated %ld times after warm-up", sendAllocs);
#endif
}
} // namespace

int main() {
    testWireFormat();
    testFft();
    testNoiseSuppression();
    testVad();
    testCodecRoundTrip();
    testJitterBuffer();
    testTransmitterGate();
    testBudget();
    if (g_failed) { std::printf("voice_core: %d check(s) failed\n", g_failed); return 1; }
    std::printf("voice_core: all checks passed\n");
    return 0;
}
