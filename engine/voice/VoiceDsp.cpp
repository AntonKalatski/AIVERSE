#include "VoiceDsp.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace aiverse::voice {
namespace {
constexpr float kPi = std::numbers::pi_v<float>;

float frameRmsDb(std::span<const float> x) {
    double e = 0.0;
    for (float v : x) e += double(v) * v;
    const double rms = std::sqrt(e / double(std::max<size_t>(1, x.size())));
    return float(20.0 * std::log10(std::max(rms, 1e-6)));
}
} // namespace

// ------------------------------------------------------------------ FFT
void fftInPlace(std::span<std::complex<float>> a, bool inverse) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = 2.f * kPi / float(len) * (inverse ? 1.f : -1.f);
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.f, 0.f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
    if (inverse)
        for (auto& v : a) v /= float(n);
}

// ------------------------------------------------------------------ high-pass
HighPass::HighPass(float cutoffHz) {
    a_ = std::exp(-2.f * kPi * cutoffHz / float(kVoiceSampleRate));
}

void HighPass::process(std::span<float> x) {
    for (float& s : x) {
        const float y = a_ * (y1_ + s - x1_);
        x1_ = s;
        y1_ = y;
        s = y;
    }
}

// ------------------------------------------------------------------ noise suppression
float denoiseBinUpdate(DenoiseBin& b, float power, const DenoiseParams& p) {
    b.smoothed = p.powerSmooth * b.smoothed + (1.f - p.powerSmooth) * power;
    if (b.smoothed < b.noise) b.noise = b.smoothed;
    else b.noise *= p.noiseRise;
    const float noise = std::max(b.noise * p.bias, 1e-12f);
    const float gamma = std::min(power / noise, 1e4f);
    const float xi = p.alphaDD * b.prevGain * b.prevGain * b.prevGamma + (1.f - p.alphaDD) * std::max(gamma - 1.f, 0.f);
    const float floorGain = std::pow(10.f, -p.strengthDb / 20.f);
    const float g = std::max(xi / (1.f + xi), floorGain);
    b.prevGain = g;
    b.prevGamma = gamma;
    return g;
}

NoiseSuppressor::NoiseSuppressor(DenoiseParams params) : params_(params) {
    for (int i = 0; i < kDenoiseFft; ++i)
        window_[size_t(i)] = std::sqrt(0.5f - 0.5f * std::cos(2.f * kPi * float(i) / float(kDenoiseFft)));
    reset();
}

void NoiseSuppressor::reset() {
    bins_.fill(DenoiseBin{});
    // Start the floor high so the first second converges downwards instead of treating everything as speech.
    for (auto& b : bins_) b.noise = b.smoothed = 1.f;
    in_.fill(0.f);
    ola_.fill(0.f);
    out_.fill(0.f);
    hopIn_.fill(0.f);
    fill_ = 0;
    floor_ = 0.f;
}

void NoiseSuppressor::process(std::span<float> x) {
    for (float& s : x) {
        hopIn_[size_t(fill_)] = s;
        s = out_[size_t(fill_)];
        if (++fill_ == kDenoiseHop) {
            hop();
            fill_ = 0;
        }
    }
}

void NoiseSuppressor::hop() {
    std::copy(in_.begin() + kDenoiseHop, in_.end(), in_.begin());
    std::copy(hopIn_.begin(), hopIn_.end(), in_.begin() + kDenoiseHop);
    for (int i = 0; i < kDenoiseFft; ++i) spec_[size_t(i)] = {in_[size_t(i)] * window_[size_t(i)], 0.f};
    fftInPlace(spec_, false);
    // FFT power scaled so a full-scale sine is about 1 regardless of the FFT size.
    const float scale = 4.f / float(kDenoiseFft) / float(kDenoiseFft);
    const int lo = 300 * kDenoiseFft / kVoiceSampleRate, hi = 4000 * kDenoiseFft / kVoiceSampleRate;
    double floorSum = 0.0;
    for (int k = 0; k < kDenoiseBins; ++k) {
        const float power = std::norm(spec_[size_t(k)]) * scale;
        const float g = denoiseBinUpdate(bins_[size_t(k)], power, params_);
        spec_[size_t(k)] *= g;
        if (k > 0 && k < kDenoiseFft / 2) spec_[size_t(kDenoiseFft - k)] = std::conj(spec_[size_t(k)]);
        if (k >= lo && k <= hi) floorSum += bins_[size_t(k)].noise;
    }
    floor_ = float(floorSum / double(hi - lo + 1));
    fftInPlace(spec_, true);
    for (int i = 0; i < kDenoiseFft; ++i) ola_[size_t(i)] += spec_[size_t(i)].real() * window_[size_t(i)];
    std::copy(ola_.begin(), ola_.begin() + kDenoiseHop, out_.begin());
    std::copy(ola_.begin() + kDenoiseHop, ola_.end(), ola_.begin());
    std::fill(ola_.begin() + kDenoiseHop, ola_.end(), 0.f);
}

// ------------------------------------------------------------------ VAD
void VoiceActivity::reset() {
    floorDb_ = -70.f;
    levelDb_ = -120.f;
    speechRun_ = hang_ = 0;
    open_ = primed_ = false;
}

bool VoiceActivity::process(std::span<const float> frame) {
    levelDb_ = frameRmsDb(frame);
    if (!primed_) { floorDb_ = levelDb_; primed_ = true; }
    // Floor follows quiet frames quickly and loud frames very slowly (about 1 dB per second up).
    if (levelDb_ < floorDb_) floorDb_ += 0.25f * (levelDb_ - floorDb_);
    else floorDb_ += std::min(0.02f, 0.01f * (levelDb_ - floorDb_));
    floorDb_ = std::max(floorDb_, -90.f);
    const bool speech = levelDb_ > floorDb_ + params_.thresholdDb && levelDb_ > -60.f;
    speechRun_ = speech ? speechRun_ + 1 : 0;
    if (speechRun_ >= params_.attackFrames) { open_ = true; hang_ = params_.hangoverFrames; }
    else if (open_ && !speech && --hang_ <= 0) open_ = false;
    return open_;
}

// ------------------------------------------------------------------ AGC
void AutoGain::process(std::span<float> frame, bool speech) {
    if (speech) {
        const float want = std::clamp(params_.targetDb - frameRmsDb(frame), params_.minGainDb, params_.maxGainDb);
        gainDb_ += std::clamp(want - gainDb_, -params_.slewDbPerFrame, params_.slewDbPerFrame);
    }
    const float g = std::pow(10.f, gainDb_ / 20.f);
    const float limit = std::pow(10.f, params_.limitDb / 20.f);
    float peak = 0.f;
    for (float v : frame) peak = std::max(peak, std::fabs(v) * g);
    const float lg = peak > limit ? g * limit / peak : g;
    for (float& v : frame) v *= lg;
}

// ------------------------------------------------------------------ chain
CaptureChain::CaptureChain(CaptureSettings s) { apply(s); }

void CaptureChain::apply(const CaptureSettings& s) {
    settings_ = s;
    ns_.setStrengthDb(s.denoiseDb);
    vad_.setThresholdDb(s.vadThresholdDb);
}

void CaptureChain::reset() {
    hp_.reset();
    ns_.reset();
    vad_.reset();
    agc_.reset();
}

bool CaptureChain::process(std::span<float> frame) {
    if (settings_.highPass) hp_.process(frame);
    if (settings_.denoise) ns_.process(frame);
    const bool speech = vad_.process(frame);
    if (settings_.agc) agc_.process(frame, speech);
    return speech;
}

} // namespace aiverse::voice
