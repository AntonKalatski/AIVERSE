// VOCE back end: voices, phoneme acoustics, control track (formant envelope sampled on the harmonics, band-pass
// noise kernels, F0 contour) and the closed-form per-sample renderer that the GPU twin mirrors. See Speech.h.
// GPU twin of renderSample: GpuSpeechRender.h (catalog audio.speech_render, Tolerance).
// GPU-TWIN: exempt — controls(): one sequential pass per 2.9 ms frame (phase accumulation, ~350 frames per second of
// speech, well under a millisecond per line); catalog audio.speech_controls, reason in docs/compute-gpu.md.
#include "Speech.h"

#include <algorithm>
#include <cmath>

namespace aiverse::audio::speech {
namespace {

constexpr double kTwoPi = 6.283185307179586;

enum class Kind : uint8_t { Sil, Vowel, Approx, Nasal, Stop, Fric, Affric };

struct Acoustic {
    Kind kind;
    bool voiced;
    float f1, f2, f3;       // formant targets, adult male (Hz)
    float amp;              // voicing level
    float nf, nbw, namp;    // noise band centre / width (Hz) and level
};

// Stops and affricates: f1..f3 are the locus used for transitions, nf/nbw/namp the burst.
const Acoustic& acoustic(Ph p) {
    static const Acoustic t[kPhonemes] = {
        /*Sil*/ {Kind::Sil, false, 500, 1500, 2500, 0, 0, 0, 0},
        /*A  */ {Kind::Vowel, true, 730, 1220, 2500, 1, 0, 0, 0},
        /*E  */ {Kind::Vowel, true, 530, 1840, 2480, 0.95f, 0, 0, 0},
        /*I  */ {Kind::Vowel, true, 280, 2250, 2890, 0.85f, 0, 0, 0},
        /*O  */ {Kind::Vowel, true, 500, 860, 2400, 0.95f, 0, 0, 0},
        /*U  */ {Kind::Vowel, true, 320, 760, 2300, 0.85f, 0, 0, 0},
        /*Y  */ {Kind::Vowel, true, 310, 1500, 2400, 0.85f, 0, 0, 0},
        /*Ae */ {Kind::Vowel, true, 660, 1720, 2410, 1, 0, 0, 0},
        /*Ah */ {Kind::Vowel, true, 560, 1260, 2450, 0.85f, 0, 0, 0},
        /*Er */ {Kind::Vowel, true, 490, 1350, 1690, 0.9f, 0, 0, 0},
        /*Ih */ {Kind::Vowel, true, 390, 1990, 2550, 0.85f, 0, 0, 0},
        /*Uh */ {Kind::Vowel, true, 440, 1020, 2240, 0.85f, 0, 0, 0},
        /*Aw */ {Kind::Vowel, true, 570, 840, 2410, 0.95f, 0, 0, 0},
        /*J  */ {Kind::Approx, true, 280, 2250, 3000, 0.6f, 0, 0, 0},
        /*W  */ {Kind::Approx, true, 300, 650, 2200, 0.6f, 0, 0, 0},
        /*L  */ {Kind::Approx, true, 360, 1300, 2700, 0.6f, 0, 0, 0},
        /*R  */ {Kind::Approx, true, 420, 1300, 1600, 0.6f, 0, 0, 0},
        /*Rr */ {Kind::Approx, true, 450, 1350, 2500, 0.6f, 0, 0, 0},
        /*M  */ {Kind::Nasal, true, 270, 1100, 2200, 0.45f, 0, 0, 0},
        /*N  */ {Kind::Nasal, true, 270, 1700, 2600, 0.45f, 0, 0, 0},
        /*Ng */ {Kind::Nasal, true, 270, 2300, 2750, 0.45f, 0, 0, 0},
        /*P  */ {Kind::Stop, false, 300, 900, 2200, 0, 1100, 2000, 0.5f},
        /*B  */ {Kind::Stop, true, 300, 900, 2200, 0.12f, 1100, 2000, 0.3f},
        /*T  */ {Kind::Stop, false, 350, 1700, 2700, 0, 4500, 3000, 0.55f},
        /*D  */ {Kind::Stop, true, 350, 1700, 2700, 0.12f, 4000, 3000, 0.35f},
        /*K  */ {Kind::Stop, false, 300, 1900, 2400, 0, 2200, 1500, 0.55f},
        /*G  */ {Kind::Stop, true, 300, 1900, 2400, 0.12f, 2200, 1500, 0.35f},
        /*F  */ {Kind::Fric, false, 340, 1100, 2300, 0, 5000, 6000, 0.14f},
        /*V  */ {Kind::Fric, true, 340, 1100, 2300, 0.3f, 5000, 6000, 0.1f},
        /*S  */ {Kind::Fric, false, 320, 1600, 2600, 0, 6200, 3000, 0.4f},
        /*Z  */ {Kind::Fric, true, 320, 1600, 2600, 0.3f, 6200, 3000, 0.28f},
        /*Sh */ {Kind::Fric, false, 300, 1800, 2400, 0, 3000, 2600, 0.42f},
        /*Zh */ {Kind::Fric, true, 300, 1800, 2400, 0.3f, 3000, 2600, 0.3f},
        /*H  */ {Kind::Fric, false, 500, 1500, 2500, 0, 1600, 3500, 0.16f},
        /*X  */ {Kind::Fric, false, 300, 1500, 2500, 0, 1600, 1600, 0.3f},
        /*Th */ {Kind::Fric, false, 340, 1600, 2600, 0, 5500, 6000, 0.09f},
        /*Dh */ {Kind::Fric, true, 340, 1600, 2600, 0.35f, 5500, 6000, 0.06f},
        /*Ch */ {Kind::Affric, false, 300, 1900, 2500, 0, 3200, 2600, 0.45f},
        /*Ts */ {Kind::Affric, false, 350, 1700, 2700, 0, 6000, 3000, 0.42f},
        /*Dj */ {Kind::Affric, true, 300, 1900, 2500, 0.2f, 3000, 2600, 0.3f},
    };
    return t[int(p) < kPhonemes ? int(p) : 0];
}

constexpr std::string_view kPresetNames[] = {"male", "female", "child", "elder", "robot", "giant", "whisper"};

uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
float hashUnit(uint32_t x) { return float(hash32(x) >> 8) * (1.0f / 8388608.0f) - 1.0f; }   // [-1, 1)

float smooth(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3 - 2 * x); }

struct Formants { float f[3]; float voice; float noise; float nf, nbw; float mod; };

// Second-order resonance magnitude normalised to 1 at DC.
double resonance(double f, double F, double B) {
    double a = F * F - f * f;
    return F * F / std::sqrt(a * a + f * f * B * B);
}

// Band-pass FIR (windowed sinc low-pass modulated to `fc`), unit energy, scaled by `gain`, added into `out`.
void addBand(float* out, int taps, double fc, double bw, double gain, int sr) {
    if (gain <= 0 || bw <= 0) return;
    double nyq = 0.5 * sr;
    fc = std::clamp(fc, 50.0, nyq - 100.0);
    bw = std::clamp(bw, 100.0, nyq);
    std::vector<double> h(static_cast<size_t>(taps));
    double c = 0.5 * (taps - 1), e = 0;
    for (int j = 0; j < taps; ++j) {
        double x = j - c;
        double lp = std::abs(x) < 1e-9 ? bw / sr : std::sin(kTwoPi * 0.5 * bw * x / sr) / (3.141592653589793 * x);
        double win = 0.5 - 0.5 * std::cos(kTwoPi * (j + 0.5) / taps);
        h[size_t(j)] = 2 * lp * std::cos(kTwoPi * fc * x / sr) * win;
        e += h[size_t(j)] * h[size_t(j)];
    }
    double k = e > 0 ? gain / std::sqrt(e) : 0;
    for (int j = 0; j < taps; ++j) out[j] += float(h[size_t(j)] * k);
}

} // namespace

bool voicePreset(std::string_view name, Voice& v) {
    Voice r;
    if (name == "male") {}
    else if (name == "female") { r.pitch = 210; r.formantScale = 1.17f; r.breathiness = 0.18f; r.tilt = 1.1f; }
    else if (name == "child") { r.pitch = 290; r.formantScale = 1.3f; r.rate = 1.05f; r.breathiness = 0.12f; r.tilt = 1.1f; }
    else if (name == "elder") { r.pitch = 105; r.formantScale = 0.98f; r.rate = 0.85f; r.roughness = 0.45f; r.breathiness = 0.25f; }
    else if (name == "robot") { r.pitch = 100; r.robot = true; r.pitchRange = 0; r.roughness = 0; r.breathiness = 0; r.tilt = 0.7f; }
    else if (name == "giant") { r.pitch = 70; r.formantScale = 0.82f; r.rate = 0.85f; r.roughness = 0.25f; r.tilt = 1.2f; }
    else if (name == "whisper") { r.whisper = true; r.formantScale = 1.08f; r.breathiness = 1; }
    else return false;
    r.seed = v.seed;
    v = r;
    return true;
}
std::span<const std::string_view> voicePresetNames() { return kPresetNames; }

Voice varied(const Voice& v, uint32_t characterSeed) {
    Voice r = v;
    uint32_t h = hash32(characterSeed * 0x9E3779B9u + 0x51u);
    r.pitch *= 1 + 0.08f * hashUnit(h);
    r.formantScale *= 1 + 0.04f * hashUnit(h ^ 0xA5A5A5A5u);
    r.rate *= 1 + 0.06f * hashUnit(h + 0x1234567u);
    r.seed = hash32(v.seed ^ characterSeed) | 1u;
    return r;
}

std::string validate(const Voice& v) {
    auto in = [](float x, float a, float b) { return std::isfinite(x) && x >= a && x <= b; };
    if (!in(v.pitch, 40, 600)) return "pitch";
    if (!in(v.pitchRange, 0, 4)) return "pitchRange";
    if (!in(v.formantScale, 0.6f, 1.6f)) return "formantScale";
    if (!in(v.rate, 0.25f, 4)) return "rate";
    if (!in(v.breathiness, 0, 1)) return "breathiness";
    if (!in(v.roughness, 0, 1)) return "roughness";
    if (!in(v.tilt, 0.3f, 2.5f)) return "tilt";
    if (!in(v.volume, 0, 1)) return "volume";
    return {};
}

ControlTrack controls(const Utterance& u, const Voice& v, const SpeakOptions& o) {
    ControlTrack t;
    t.sampleRate = std::clamp(o.sampleRate, 8000, 96000);
    t.frameSamples = std::clamp(o.frameSamples, 16, 1024);
    t.harmonics = std::clamp(o.maxHarmonics, 1, 256);
    t.taps = std::clamp(o.noiseTaps, 8, 128);
    t.seed = v.seed;
    const double sr = t.sampleRate, T = t.frameSamples / sr;
    t.samples = size_t(std::ceil(u.seconds * sr));
    const size_t frames = t.samples / size_t(t.frameSamples) + 2;
    t.phase0.assign(frames, 0); t.f0a.assign(frames, 0); t.f0b.assign(frames, 0); t.noiseMod.assign(frames, 0);
    t.harm.assign(frames * size_t(t.harmonics), 0);
    t.noise.assign(frames * size_t(t.taps), 0);
    if (u.phones.empty()) return t;

    const float fs = v.formantScale;
    const float level = 0.16f * v.volume;
    // F0 knots at the centres of voiced phones
    std::vector<std::pair<float, float>> knots;
    for (auto& p : u.phones)
        if (p.ph != Ph::Sil) knots.push_back({p.start + 0.5f * p.duration, p.pitch});
    auto pitchAt = [&](float time) {
        if (knots.empty()) return 1.f;
        if (time <= knots.front().first) return knots.front().second;
        if (time >= knots.back().first) return knots.back().second;
        auto it = std::upper_bound(knots.begin(), knots.end(), time, [](float x, const auto& k) { return x < k.first; });
        auto a = *(it - 1), b = *it;
        float w = (time - a.first) / std::max(1e-4f, b.first - a.first);
        return a.second + (b.second - a.second) * w;
    };
    auto f0At = [&](float time) -> float {
        if (v.robot) return v.pitch;
        float m = pitchAt(time);
        m = 1 + (m - 1) * v.pitchRange;
        float drift = 0.012f * v.roughness * std::sin(float(kTwoPi) * 4.7f * time + float(v.seed % 97));
        float jit = 0.01f * v.roughness * hashUnit(v.seed * 31u + uint32_t(time * 200.f));
        return std::max(30.f, v.pitch * m * (1 + drift + jit));
    };
    auto formantsOf = [&](size_t i) {
        const auto& a = acoustic(u.phones[i].ph);
        Formants f{{a.f1 * fs, a.f2 * fs, a.f3 * fs}, a.amp, 0, a.nf, a.nbw, 0};
        if (u.phones[i].soft) f.f[1] = std::max(f.f[1], 1900 * fs);
        return f;
    };
    // values of phone i at local time x (seconds from its start), with transitions to its neighbours
    auto state = [&](size_t i, float x) {
        const Phone& p = u.phones[i];
        const auto& a = acoustic(p.ph);
        Formants cur = formantsOf(i);
        float d = std::max(1e-3f, p.duration);
        float tt = std::min(0.35f * d, 0.045f);
        auto boundary = [&](size_t j) { Formants n = formantsOf(j); Formants b = cur; for (int k = 0; k < 3; ++k) b.f[k] = 0.5f * (cur.f[k] + n.f[k]); return b; };
        Formants out = cur;
        if (i > 0 && x < tt && u.phones[i - 1].ph != Ph::Sil) {
            Formants b = boundary(i - 1);
            float w = smooth(x / tt);
            for (int k = 0; k < 3; ++k) out.f[k] = b.f[k] + (cur.f[k] - b.f[k]) * w;
        } else if (i + 1 < u.phones.size() && d - x < tt && u.phones[i + 1].ph != Ph::Sil) {
            Formants b = boundary(i + 1);
            float w = smooth((d - x) / tt);
            for (int k = 0; k < 3; ++k) out.f[k] = b.f[k] + (cur.f[k] - b.f[k]) * w;
        }
        // amplitude envelopes per manner of articulation
        float u01 = x / d;
        float voice = a.amp * p.amp, noise = 0, mod = 0;
        float nf = a.nf, nbw = a.nbw;
        switch (a.kind) {
        case Kind::Sil: voice = 0; break;
        case Kind::Vowel: case Kind::Approx: case Kind::Nasal:
            if (p.ph == Ph::Rr) voice *= 0.55f + 0.45f * std::cos(float(kTwoPi) * 28.f * x);   // trill
            break;
        case Kind::Stop:
            if (u01 < 0.68f) { noise = 0; }
            else if (u01 < 0.82f) { noise = a.namp; voice = a.voiced ? 0.3f : 0.f; }
            else { voice = a.voiced ? 0.5f : 0.f; noise = a.voiced ? 0.f : 0.18f; nf = 1500; nbw = 3500; }
            break;
        case Kind::Fric:
            noise = a.namp; mod = a.voiced ? 0.5f : 0.f;
            if (p.ph == Ph::H) { nf = cur.f[1]; nbw = 3000; }
            break;
        case Kind::Affric:
            if (u01 < 0.35f) { noise = 0; voice = a.voiced ? 0.12f : 0.f; }
            else if (u01 < 0.45f) { noise = a.namp * 1.2f; nf = 4000; nbw = 3000; }
            else { noise = a.namp; mod = a.voiced ? 0.5f : 0.f; }
            break;
        }
        // edge fades against clicks (10 ms)
        float fade = std::min(0.25f * d, 0.01f);
        auto edge = [&](bool prevSil, bool nextSil) {
            float g = 1;
            if (prevSil && x < fade) g *= smooth(x / fade);
            if (nextSil && d - x < fade) g *= smooth((d - x) / fade);
            return g;
        };
        float g = edge(i == 0 || u.phones[i - 1].ph == Ph::Sil, i + 1 >= u.phones.size() || u.phones[i + 1].ph == Ph::Sil);
        out.voice = voice * g;
        out.noise = noise * g * p.amp;
        out.nf = nf * std::sqrt(fs);
        out.nbw = nbw;
        out.mod = mod;
        return out;
    };

    size_t pi = 0;
    std::vector<float> kernel(static_cast<size_t>(t.taps));
    double phase = 0;
    for (size_t f = 0; f < frames; ++f) {
        float time = float(f * size_t(t.frameSamples) / sr);
        while (pi + 1 < u.phones.size() && time >= u.phones[pi + 1].start) ++pi;
        bool inside = pi < u.phones.size() && time >= u.phones[pi].start && time < u.phones[pi].start + u.phones[pi].duration;
        Formants st = inside ? state(pi, time - u.phones[pi].start) : Formants{{500, 1500, 2500}, 0, 0, 0, 0, 0};
        float f0s = f0At(time), f0e = f0At(time + float(T));
        t.phase0[f] = float(phase);
        t.f0a[f] = f0s; t.f0b[f] = f0e;
        phase = std::fmod(phase + kTwoPi * 0.5 * (double(f0s) + f0e) * T, kTwoPi);

        float voiced = v.whisper ? 0.f : st.voice;
        float breath = v.whisper ? st.voice * 0.9f : v.breathiness * st.voice * 0.35f;
        // harmonics: glottal tilt * vocal tract envelope, normalised to the voicing level
        float* H = &t.harm[f * size_t(t.harmonics)];
        if (voiced > 1e-4f) {
            double f0 = 0.5 * (f0s + f0e), e = 0;
            double B[5] = {std::max(60.0, 0.08 * st.f[0]), 90 + 0.03 * st.f[1], 130 + 0.03 * st.f[2], 250, 300};
            double F[5] = {st.f[0], st.f[1], st.f[2], 3300.0 * fs, 3850.0 * fs};
            const auto& ac = acoustic(u.phones[pi].ph);
            if (ac.kind == Kind::Nasal) { B[0] = 140; B[1] = 200; }
            for (int k = 0; k < t.harmonics; ++k) {
                double fk = (k + 1) * f0;
                if (fk > 0.45 * sr) break;
                double a = std::pow(double(k + 1), -double(v.tilt));
                for (int r = 0; r < 5; ++r) a *= resonance(fk, F[r], B[r]);
                double lift = fk / (2400.0 * fs);   // higher-pole correction: keeps 3-6 kHz presence
                a *= 1 + lift * lift * (1 + lift * lift);
                float shimmer = 1 + 0.08f * v.roughness * hashUnit(v.seed ^ uint32_t(f * 131u + uint32_t(k)));
                H[k] = float(a) * shimmer;
                e += a * a * 0.5;
            }
            float g = e > 0 ? float(level * voiced / std::sqrt(e)) : 0.f;
            for (int k = 0; k < t.harmonics; ++k) H[k] *= g;
        }
        // noise: frication / bursts and breath through the formants
        std::fill(kernel.begin(), kernel.end(), 0.f);
        addBand(kernel.data(), t.taps, st.nf, st.nbw, level * st.noise * 1.6, t.sampleRate);
        if (breath > 1e-4f)
            for (int r = 0; r < 3; ++r) addBand(kernel.data(), t.taps, st.f[r], 400 + 150 * r, level * breath * (r == 0 ? 0.6 : r == 1 ? 0.8 : 0.5), t.sampleRate);
        std::copy(kernel.begin(), kernel.end(), t.noise.begin() + ptrdiff_t(f * size_t(t.taps)));
        t.noiseMod[f] = v.whisper ? 0.f : std::max(st.mod, breath > 1e-4f && st.noise <= 0 ? 0.5f : 0.f);
    }
    return t;
}

float renderSample(const ControlTrack& t, size_t i) {
    const size_t frames = t.frames();
    if (frames == 0 || i >= t.samples) return 0.f;
    size_t f = std::min(i / size_t(t.frameSamples), frames - 1);
    size_t g = std::min(f + 1, frames - 1);
    double tau = double(i - f * size_t(t.frameSamples)) / t.sampleRate;
    double Tf = double(t.frameSamples) / t.sampleRate;
    double w = tau / Tf;
    double phi = t.phase0[f] + kTwoPi * (t.f0a[f] * tau + (double(t.f0b[f]) - t.f0a[f]) * tau * tau / (2 * Tf));
    const float* Ha = &t.harm[f * size_t(t.harmonics)];
    const float* Hb = &t.harm[g * size_t(t.harmonics)];
    double voiced = 0;
    for (int k = 0; k < t.harmonics; ++k) {
        double a = Ha[k] + (Hb[k] - Ha[k]) * w;
        if (a != 0) voiced += a * std::sin((k + 1) * phi);
    }
    const float* Na = &t.noise[f * size_t(t.taps)];
    const float* Nb = &t.noise[g * size_t(t.taps)];
    double n = 0;
    for (int j = 0; j < t.taps; ++j) {
        double h = Na[j] + (Nb[j] - Na[j]) * w;
        if (h != 0) n += h * hashUnit(uint32_t(i - size_t(j)) * 0x9E3779B1u ^ t.seed);
    }
    double m = t.noiseMod[f] + (t.noiseMod[g] - t.noiseMod[f]) * w;
    n *= 1 - m + m * (0.5 + 0.5 * std::sin(phi));
    return float(voiced + n);
}

void render(const ControlTrack& t, std::span<float> out, size_t begin) {
    for (size_t k = 0; k < out.size(); ++k) out[k] = renderSample(t, begin + k);
}

std::vector<VisemeKey> visemeKeys(const Utterance& u) {
    std::vector<VisemeKey> keys;
    for (auto& p : u.phones) {
        Viseme vz = phonemeViseme(p.ph);
        float w = vz == Viseme::Silence ? 0.f : (p.stressed ? 1.f : 0.8f);
        if (vz == Viseme::Mbp) w = 1;
        if (!keys.empty() && keys.back().viseme == vz) continue;
        keys.push_back({p.start, vz, w});
    }
    keys.push_back({u.seconds, Viseme::Silence, 0});
    return keys;
}

std::array<float, kVisemes> sampleVisemes(std::span<const VisemeKey> keys, float time) {
    std::array<float, kVisemes> w{};
    if (keys.empty()) { w[0] = 1; return w; }
    auto it = std::upper_bound(keys.begin(), keys.end(), time, [](float x, const VisemeKey& k) { return x < k.time; });
    if (it == keys.begin()) { w[size_t(keys.front().viseme)] = keys.front().weight; }
    else {
        auto a = *(it - 1);
        if (it == keys.end()) w[size_t(a.viseme)] = a.weight;
        else {
            auto b = *it;
            float span = std::min(b.time - a.time, 0.06f);
            float x = span > 0 ? std::clamp((time - (b.time - span)) / span, 0.f, 1.f) : 1.f;
            w[size_t(a.viseme)] += a.weight * (1 - x);
            w[size_t(b.viseme)] += b.weight * x;
        }
    }
    float sum = 0;
    for (float x : w) sum += x;
    if (sum < 1) w[0] += 1 - sum;
    return w;
}

SpeechAudio synthesize(std::string_view text, const Voice& v, const SpeakOptions& o) {
    SpeechAudio a;
    a.utterance = plan(text, v, o);
    auto track = controls(a.utterance, v, o);
    a.sampleRate = track.sampleRate;
    a.pcm.resize(track.samples);
    render(track, a.pcm);
    a.visemes = visemeKeys(a.utterance);
    return a;
}

std::vector<int16_t> toPcm16(std::span<const float> pcm) {
    std::vector<int16_t> out(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) {
        float x = std::isfinite(pcm[i]) ? std::clamp(pcm[i], -1.f, 1.f) : 0.f;
        out[i] = int16_t(std::lrint(x * 32767.f));
    }
    return out;
}

} // namespace aiverse::audio::speech
