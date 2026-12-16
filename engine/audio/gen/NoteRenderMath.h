// Sound generation: the closed-form voice of NoteRender.h, written once in C++ and mirrored line by line by the GPU
// kernel in GpuNoteRender.h (keep the two in step: same operations in the same order).
#pragma once
#include "NoteRender.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aiverse::audio::gen {

// GPU layout of an Instrument (std430, 112 bytes): partial amplitudes are computed here once (normalised to a sum
// of 1, zero above the instrument's partial count), so both sides use the same bits.
struct alignas(16) PackedInstrument {
    std::array<float, 4> adsr{};      // attack, decay, sustain, release
    std::array<float, 4> motion{};    // pitchDrop, dropTime, vibratoRate, vibratoDepth
    std::array<float, 4> mix{};       // noise, volume, partial step (1 or 2), partial count
    std::array<float, 16> amps{};     // amplitude of partial k (index k - 1, step applied)
};
static_assert(sizeof(PackedInstrument) == 112);

inline PackedInstrument packInstrument(const Instrument& in) {
    PackedInstrument p;
    p.adsr = {std::max(0.0f, in.attack), std::max(0.0f, in.decay), std::clamp(in.sustain, 0.0f, 1.0f), std::max(0.0f, in.release)};
    p.motion = {std::max(0.0f, in.pitchDrop), std::max(1e-4f, in.dropTime), std::max(0.0f, in.vibratoRate), std::max(0.0f, in.vibratoDepth)};
    const uint32_t count = std::clamp<uint32_t>(in.harmonics, 1, kMaxHarmonics);
    const uint32_t step = in.oddOnly ? 2u : 1u;
    float sum = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const float k = float(1 + i * step);
        p.amps[i] = float(std::pow(double(k), -double(in.rolloff)));
        sum += p.amps[i];
    }
    for (uint32_t i = 0; i < count; ++i) p.amps[i] /= sum;
    p.mix = {std::clamp(in.noise, 0.0f, 1.0f), std::max(0.0f, in.volume), float(step), float(count)};
    return p;
}

namespace math {

inline constexpr float kTwoPi = 6.28318530718f;

// White noise from (note seed, local frame): integer hash, exact on both sides.
inline float hashNoise(uint32_t seed, uint32_t local) {
    uint32_t h = seed ^ (local * 0x9E3779B9u);
    h ^= h >> 16; h *= 0x7FEB352Du;
    h ^= h >> 15; h *= 0x846CA68Bu;
    h ^= h >> 16;
    return float(h >> 8) * (1.0f / 8388608.0f) - 1.0f;
}

inline float envelopeAt(const PackedInstrument& p, float t) {
    const float a = p.adsr[0], d = p.adsr[1], s = p.adsr[2];
    if (t < a) return t / a;
    if (t < a + d) return 1.0f - (1.0f - s) * ((t - a) / d);
    return s;
}

// One turn is 2^32. Compute the nearest increment once on the host. A uint
// product wraps by definition, so late frames and chunk boundaries do not lose
// the fractional cycle to a large floating-point product or GPU reassociation.
// Pitch error is at most sampleRate / 2^33 Hz, below 0.000012 Hz at 96 kHz.
inline uint32_t phaseIncrement(float freq, int sampleRate) {
    if (!std::isfinite(freq) || sampleRate <= 0) return 0;
    const double turns = double(freq) / double(sampleRate);
    return uint32_t(uint64_t((turns - std::floor(turns)) * 4294967296.0 + 0.5));
}

// One voice at `local` frames after its start; gate in frames.
inline float voiceSample(const PackedInstrument& p, uint32_t local, uint32_t gate, uint32_t seed, float freq, float velocity, float sr, uint32_t increment) {
    const float t = float(local) / sr;
    const float gateT = float(gate) / sr;
    float env;
    if (t < gateT) {
        env = envelopeAt(p, t);
    } else {
        const float rel = p.adsr[3] > 0.0f ? (t - gateT) / p.adsr[3] : 1.0f;
        const float k = std::max(0.0f, 1.0f - rel);
        env = envelopeAt(p, gateT) * k * k;
    }
    float cycles = float(local * increment) * 0x1p-32f;
    if (p.motion[0] > 0.0f) cycles += freq * p.motion[0] * p.motion[1] * (1.0f - std::exp(-t / p.motion[1]));
    if (p.motion[2] > 0.0f) {
        const float w = kTwoPi * p.motion[2];
        cycles += freq * p.motion[3] * (1.0f - std::cos(w * t)) / w;
    }
    const float ph = cycles - std::floor(cycles);
    float tone = 0.0f;
    const float step = p.mix[2];
    const int count = int(p.mix[3]);
    const float nyquist = 0.45f * sr;
    for (int i = 0; i < count; ++i) {
        const float k = 1.0f + float(i) * step;
        if (k * freq >= nyquist) break;
        const float q = k * ph;
        tone += p.amps[size_t(i)] * std::sin(kTwoPi * (q - std::floor(q)));
    }
    const float n = p.mix[0];
    const float raw = n > 0.0f ? (1.0f - n) * tone + n * hashNoise(seed, local) : tone;
    return raw * env * velocity * p.mix[1];
}

} // namespace math
} // namespace aiverse::audio::gen
