#include "NoteRender.h"
#include "NoteRenderMath.h"
#include <algorithm>
#include <cmath>

namespace aiverse::audio::gen {

uint32_t noteSpan(const Score& s, const Note& n) {
    if (n.start >= s.frames || n.instrument >= s.instruments.size()) return 0;
    const auto& in = s.instruments[n.instrument];
    const double rel = std::max(0.0f, in.release) * double(s.sampleRate);
    const uint64_t span = uint64_t(n.gate) + uint64_t(std::ceil(rel));
    return uint32_t(std::min<uint64_t>(span, uint64_t(s.frames - n.start)));
}

NoteBlocks bucketNotes(const Score& s) {
    NoteBlocks b;
    const uint32_t blocks = (s.frames + kNoteBlockFrames - 1) / kNoteBlockFrames;
    std::vector<uint32_t> count(blocks, 0);
    for (const auto& n : s.notes) {
        const uint32_t span = noteSpan(s, n);
        if (!span) continue;
        const uint32_t first = n.start / kNoteBlockFrames, last = (n.start + span - 1) / kNoteBlockFrames;
        for (uint32_t k = first; k <= last && k < blocks; ++k) ++count[k];
    }
    b.offsets.assign(size_t(blocks) + 1, 0);
    for (uint32_t k = 0; k < blocks; ++k) b.offsets[k + 1] = b.offsets[k] + count[k];
    b.notes.resize(b.offsets.back());
    std::vector<uint32_t> fill(b.offsets.begin(), b.offsets.end() - 1);
    for (uint32_t i = 0; i < s.notes.size(); ++i) {
        const auto& n = s.notes[i];
        const uint32_t span = noteSpan(s, n);
        if (!span) continue;
        const uint32_t first = n.start / kNoteBlockFrames, last = (n.start + span - 1) / kNoteBlockFrames;
        for (uint32_t k = first; k <= last && k < blocks; ++k) b.notes[fill[k]++] = i;
    }
    return b;
}

bool validateScore(const Score& s, std::string& error) {
    if (s.sampleRate < 8000 || s.sampleRate > 96000) { error = "sample rate must be 8000..96000"; return false; }
    if (s.frames == 0 || s.frames > kMaxScoreFrames) { error = "score length must be 1.." + std::to_string(kMaxScoreFrames) + " frames"; return false; }
    if (s.instruments.empty() || s.instruments.size() > kMaxInstruments) { error = "1..32 instruments"; return false; }
    for (const auto& in : s.instruments)
        if (in.harmonics < 1 || in.harmonics > kMaxHarmonics) { error = "instrument harmonics must be 1..16"; return false; }
    for (const auto& n : s.notes)
        if (n.instrument >= s.instruments.size()) { error = "note refers to a missing instrument"; return false; }
    return true;
}

void renderFrame(const Score& s, const NoteBlocks& blocks, uint32_t frame, float& left, float& right) {
    left = right = 0;
    const uint32_t block = frame / kNoteBlockFrames;
    if (block + 1 >= blocks.offsets.size()) return;
    const float sr = float(s.sampleRate);
    for (uint32_t k = blocks.offsets[block]; k < blocks.offsets[block + 1]; ++k) {
        const Note& n = s.notes[blocks.notes[k]];
        if (frame < n.start) continue;
        const uint32_t local = frame - n.start;
        if (local >= noteSpan(s, n)) continue;
        const PackedInstrument pi = packInstrument(s.instruments[n.instrument]);
        const float v = math::voiceSample(pi, local, n.gate, n.seed, n.freq, n.velocity, sr, math::phaseIncrement(n.freq, s.sampleRate));
        left += v * std::min(1.0f, 1.0f - n.pan);
        right += v * std::min(1.0f, 1.0f + n.pan);
    }
}

std::vector<float> renderScore(const Score& s) { return renderScore(s, bucketNotes(s)); }

std::vector<float> renderScore(const Score& s, const NoteBlocks& blocks) {
    std::string why;
    if (!validateScore(s, why)) return {};
    std::vector<PackedInstrument> packed;
    packed.reserve(s.instruments.size());
    for (const auto& in : s.instruments) packed.push_back(packInstrument(in));
    std::vector<uint32_t> spans(s.notes.size());
    std::vector<uint32_t> increments(s.notes.size());
    for (size_t i = 0; i < s.notes.size(); ++i) {
        spans[i] = noteSpan(s, s.notes[i]);
        increments[i] = math::phaseIncrement(s.notes[i].freq, s.sampleRate);
    }
    std::vector<float> out(size_t(s.frames) * 2, 0.0f);
    const float sr = float(s.sampleRate);
    for (uint32_t f = 0; f < s.frames; ++f) {
        const uint32_t block = f / kNoteBlockFrames;
        float l = 0, r = 0;
        for (uint32_t k = blocks.offsets[block]; k < blocks.offsets[block + 1]; ++k) {
            const uint32_t idx = blocks.notes[k];
            const Note& n = s.notes[idx];
            if (f < n.start) continue;
            const uint32_t local = f - n.start;
            if (local >= spans[idx]) continue;
            const float v = math::voiceSample(packed[n.instrument], local, n.gate, n.seed, n.freq, n.velocity, sr, increments[idx]);
            l += v * std::min(1.0f, 1.0f - n.pan);
            r += v * std::min(1.0f, 1.0f + n.pan);
        }
        out[size_t(f) * 2] = l;
        out[size_t(f) * 2 + 1] = r;
    }
    return out;
}

std::vector<int16_t> toPcm16(const std::vector<float>& stereo, float peak) {
    float m = 0;
    for (float v : stereo) m = std::max(m, std::fabs(v));
    const float g = (peak > 0 && m > 1e-9f) ? peak / m : 1.0f;
    std::vector<int16_t> out(stereo.size());
    for (size_t i = 0; i < stereo.size(); ++i) out[i] = int16_t(std::lrint(std::clamp(stereo[i] * g, -1.0f, 1.0f) * 32767.0f));
    return out;
}

std::string encodeWav(const std::vector<int16_t>& pcm, int channels, int sampleRate) {
    const uint32_t bytes = uint32_t(pcm.size() * 2);
    std::string s;
    s.reserve(44 + bytes);
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 0xFF); };
    auto u16 = [&](uint32_t v) { s += char(v & 0xFF); s += char((v >> 8) & 0xFF); };
    s += "RIFF"; u32(36 + bytes); s += "WAVEfmt "; u32(16); u16(1); u16(uint32_t(channels)); u32(uint32_t(sampleRate));
    u32(uint32_t(sampleRate * channels * 2)); u16(uint32_t(channels * 2)); u16(16); s += "data"; u32(bytes);
    for (int16_t v : pcm) u16(uint32_t(uint16_t(v)));
    return s;
}

} // namespace aiverse::audio::gen
