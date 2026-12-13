// AIVERSE VOICE · capture DSP: high-pass, noise suppression, voice activity detection, automatic gain.
//
// Mono float samples at 48 kHz in [-1, 1], processed in 20 ms frames (kVoiceFrameSamples). Presentation only.
// No allocation after construction; every object is single-threaded (the capture thread owns one chain).
//
// Noise suppression is a short-time spectral gain: 1024-point FFT, hop 512, sqrt-Hann analysis and synthesis
// windows, noise floor tracked by continuous minimum statistics, a priori SNR by the decision-directed rule and a
// Wiener gain floored at -strengthDb. The per-bin gain update is the pure function denoiseBinUpdate(), which the GPU
// twin `voice.denoise` mirrors (stage V5). The chain adds kDenoiseLatencySamples of delay.
#pragma once
#include "VoiceFormat.h"
#include <array>
#include <complex>
#include <cstdint>
#include <span>

namespace aiverse::voice {

constexpr int kDenoiseFft = 1024;
constexpr int kDenoiseHop = kDenoiseFft / 2;
constexpr int kDenoiseBins = kDenoiseFft / 2 + 1;
constexpr int kDenoiseLatencySamples = kDenoiseFft;

// One-pole/one-zero DC and rumble removal (about 80 Hz at 48 kHz).
class HighPass {
public:
    explicit HighPass(float cutoffHz = 80.f);
    void process(std::span<float> x);
    void reset() { x1_ = y1_ = 0.f; }
private:
    float a_ = 0.f, x1_ = 0.f, y1_ = 0.f;
};

// State of one frequency bin of the suppressor. Plain data so the GPU twin can keep the same layout.
struct DenoiseBin {
    float noise = 1e-9f;     // tracked noise power
    float smoothed = 1e-9f;  // smoothed observed power (minimum tracking input)
    float prevGain = 1.f;    // gain applied to this bin last hop
    float prevGamma = 1.f;   // a posteriori SNR last hop
};

struct DenoiseParams {
    float strengthDb = 24.f;  // maximum attenuation of noise-only bins
    float alphaDD = 0.96f;    // decision-directed smoothing
    float powerSmooth = 0.7f; // smoothing of the observed power before minimum tracking
    float noiseRise = 1.004f; // how fast the floor may rise per hop when the power stays above it (about 1.6 dB/s)
    float bias = 2.0f;        // minimum statistics underestimate the mean noise power: compensate (+3 dB)
};

// Per-bin update of the suppressor: power = |X|^2 of this hop. Returns the gain for this bin and updates its state.
// Pure function of (bin, power, params): the reference the GPU twin is checked against (Tolerance).
float denoiseBinUpdate(DenoiseBin& bin, float power, const DenoiseParams& p);

class NoiseSuppressor {
public:
    explicit NoiseSuppressor(DenoiseParams params = {});
    // In-place on any number of samples; output is delayed by kDenoiseLatencySamples.
    void process(std::span<float> x);
    void reset();
    void setStrengthDb(float db) { params_.strengthDb = db; }
    const DenoiseParams& params() const { return params_; }
    // Mean noise floor over speech bins (300 Hz..4 kHz) as power per bin: used by the VAD.
    float noiseFloor() const { return floor_; }
private:
    void hop();
    DenoiseParams params_;
    std::array<DenoiseBin, kDenoiseBins> bins_{};
    std::array<float, kDenoiseFft> window_{};
    std::array<float, kDenoiseFft> in_{};    // sliding analysis input (last kDenoiseFft samples)
    std::array<float, kDenoiseFft> ola_{};   // overlap-add accumulator
    std::array<float, kDenoiseHop> out_{};   // finished samples of the last hop
    std::array<float, kDenoiseHop> hopIn_{}; // new input samples of the hop being gathered
    std::array<std::complex<float>, kDenoiseFft> spec_{};
    int fill_ = 0;     // new samples gathered towards the next hop
    float floor_ = 0.f;
};

// Voice activity: frame energy against the tracked floor plus spectral flatness, with attack and hangover.
struct VadParams {
    float thresholdDb = 9.f;  // speech when the frame is this much above the floor (the "sensitivity" setting)
    int attackFrames = 2;     // consecutive speech frames before opening
    int hangoverFrames = 12;  // frames kept open after the last speech frame (240 ms)
};

class VoiceActivity {
public:
    explicit VoiceActivity(VadParams params = {}) : params_(params) {}
    // frame = one 20 ms frame; returns true while the talk spurt is open.
    bool process(std::span<const float> frame);
    bool active() const { return open_; }
    float levelDb() const { return levelDb_; }   // frame level, dBFS
    float floorDb() const { return floorDb_; }   // tracked background level, dBFS
    void setThresholdDb(float db) { params_.thresholdDb = db; }
    void reset();
private:
    VadParams params_;
    float floorDb_ = -70.f, levelDb_ = -120.f;
    int speechRun_ = 0, hang_ = 0;
    bool open_ = false, primed_ = false;
};

// Automatic gain towards targetDb on speech frames, slew-limited, with a peak limiter at limitDb.
struct AgcParams { float targetDb = -20.f, maxGainDb = 24.f, minGainDb = -12.f, slewDbPerFrame = 0.5f, limitDb = -1.f; };

class AutoGain {
public:
    explicit AutoGain(AgcParams params = {}) : params_(params) {}
    void process(std::span<float> frame, bool speech);
    float gainDb() const { return gainDb_; }
    void reset() { gainDb_ = 0.f; }
private:
    AgcParams params_;
    float gainDb_ = 0.f;
};

// The whole capture chain in its fixed order: high-pass -> noise suppression -> VAD -> AGC.
struct CaptureSettings {
    bool highPass = true;
    bool denoise = true;
    float denoiseDb = 24.f;
    bool agc = true;
    float vadThresholdDb = 9.f;
};

class CaptureChain {
public:
    explicit CaptureChain(CaptureSettings s = {});
    // One 20 ms frame in place. Returns true when the frame is speech (VAD open).
    bool process(std::span<float> frame);
    void apply(const CaptureSettings& s);
    const CaptureSettings& settings() const { return settings_; }
    float levelDb() const { return vad_.levelDb(); }
    float gainDb() const { return agc_.gainDb(); }
    void reset();
private:
    CaptureSettings settings_;
    HighPass hp_;
    NoiseSuppressor ns_;
    VoiceActivity vad_;
    AutoGain agc_;
};

// Small radix-2 FFT used by the suppressor (exposed for tests). n must be a power of two.
void fftInPlace(std::span<std::complex<float>> a, bool inverse);

} // namespace aiverse::voice
