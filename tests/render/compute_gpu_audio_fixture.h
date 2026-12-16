#pragma once
#include "compute_gpu_common.h"
#include "engine/audio/gen/GpuNoteRender.h"
#include "engine/audio/gen/MusicCompose.h"
#include <algorithm>
#include <cstdio>

// Sound generation note renderer (NoteRender.h, CPU reference) vs its GPU twin (GpuNoteRender.h): every stem of
// composed music in several moods / styles (additive partials, odd partials, pitch drop, vibrato, noise drums, swing),
// plus a synthetic score with chunked dispatch. Tolerance check (presentation audio): per stem
// max |gpu - cpu| <= 2e-3 and PSNR >= 70 dB against the stem's peak.
namespace aiverse::computegpu::test {
namespace audio_notes {
using namespace aiverse::audio::gen;

struct Stats { double maxErr = 0, psnr = 999; };

inline std::vector<float> renderGpu(gfx::Device& d, GpuNoteRender& gpu, const Score& s, uint32_t chunk) {
    const GpuScorePack pk = gpuPackScore(s);
    Buffers b(d);
    const auto nb = b.upload(pk.notes), sb = b.upload(pk.spans), ib = b.upload(pk.instruments), ob = b.upload(pk.offsets),
               bb = b.upload(pk.blockNotes), out = b.make(size_t(s.frames) * 8);
    const uint32_t blocks = uint32_t(pk.offsets.size() - 1);
    for (uint32_t first = 0; first < s.frames; first += chunk) {
        const uint32_t count = std::min(chunk, s.frames - first);
        submit(d, [&] { return gpu.render(d, nb, sb, ib, ob, bb, out, s.frames, blocks, s.sampleRate, first, count); });
    }
    return b.read<float>(out, size_t(s.frames) * 2);
}

inline Stats compare(const std::vector<float>& cpu, const std::vector<float>& gpu) {
    Stats st;
    double peak = 1e-9, se = 0;
    for (size_t k = 0; k < cpu.size(); ++k) {
        // NaN would leave maxErr unchanged and take the zero-MSE branch below.
        if (!std::isfinite(cpu[k]) || !std::isfinite(gpu[k]))
            throw std::runtime_error("audio note render: non-finite sample");
        peak = std::max(peak, double(std::fabs(cpu[k])));
        const double e = double(gpu[k]) - double(cpu[k]);
        st.maxErr = std::max(st.maxErr, std::fabs(e));
        se += e * e;
    }
    const double mse = se / double(std::max<size_t>(1, cpu.size()));
    st.psnr = mse > 0 ? 10.0 * std::log10(peak * peak / mse) : 999.0;
    return st;
}

} // namespace audio_notes

inline void runAudioNotes(gfx::Device& d) {
    using namespace audio_notes;
    GpuNoteRender gpu;
    if (!GpuNoteRender::supported(d)) { std::cout << "audio note render: GPU kernel unsupported, skipped\n"; return; }
    require(gpu.initialize(d), "audio note render: initialize", d);
    double worstErr = 0, worstPsnr = 999;
    auto check = [&](const char* what, const Score& s, uint32_t chunk) {
        std::string why;
        require(validateScore(s, why), std::string("audio note render: ") + what + ": " + why, d);
        const auto cpu = renderScore(s);
        const auto g = renderGpu(d, gpu, s, chunk);
        require(g.size() == cpu.size(), std::string("audio note render: size ") + what, d);
        const Stats st = compare(cpu, g);
        worstErr = std::max(worstErr, st.maxErr);
        worstPsnr = std::min(worstPsnr, st.psnr);
        char line[200];
        std::snprintf(line, sizeof line, "audio note render %-28s frames %8u notes %5zu  max err %.3g  PSNR %.1f dB\n", what, s.frames, s.notes.size(),
                      st.maxErr, st.psnr);
        std::cout << line;
        if (!(st.maxErr <= 2e-3 && st.psnr >= 70.0)) throw std::runtime_error(std::string("audio note render tolerance: ") + what);
    };
    struct Case { const char* text; uint32_t seed; };
    const Case cases[] = {{"happy adventure", 1}, {"tense battle electronic 150 bpm", 2}, {"calm retro waltz", 3}, {"epic orchestral", 4},
                          {"sad lofi", 5}, {"mysterious ambient", 6}};
    for (const auto& c : cases) {
        SoundRequest q;
        q.kind = SoundKind::Music;
        q.text = c.text;
        q.bars = 4;
        q.seed = c.seed;
        const MusicPlan plan = planMusic(q);
        const MusicScore ms = composeMusic(plan, c.seed, 32000);
        for (const auto& st : ms.stems) check((std::string(c.text).substr(0, 18) + "/" + st.name).c_str(), st.score, spatial::kMaxGpuQueryEntries);
    }
    {   // A high non-integral note across many chunk boundaries.
        Score s;
        s.sampleRate = 48000;
        s.frames = 48000 * 6;
        Instrument inst;
        inst.harmonics = 7;
        inst.sustain = 1;
        s.instruments = {inst};
        Note n;
        n.start = 19;
        n.gate = s.frames - n.start;
        n.freq = 2731.25f;
        s.notes = {n};
        check("long/chunked", s, 32767);
    }
    {   // synthetic: every instrument feature, dispatched in small chunks
        Score s;
        s.sampleRate = 48000;
        s.frames = 48000 * 3;
        Instrument a; a.harmonics = 16; a.rolloff = 0.8f; a.vibratoRate = 6; a.vibratoDepth = 0.01f;
        Instrument b; b.harmonics = 9; b.oddOnly = 1; b.pitchDrop = 2; b.dropTime = 0.04f; b.attack = 0; b.decay = 0.2f; b.sustain = 0;
        Instrument c; c.noise = 1; c.release = 0.3f;
        Instrument e; e.noise = 0.4f; e.harmonics = 3; e.attack = 0.3f; e.decay = 0.4f; e.sustain = 0.5f; e.release = 0.8f;
        s.instruments = {a, b, c, e};
        Rng r(99);
        for (int k = 0; k < 400; ++k) {
            Note n;
            n.start = uint32_t(r.range(0, int64_t(s.frames) - 1000));
            n.gate = uint32_t(r.range(200, 30000));
            n.instrument = uint32_t(r.range(0, 3));
            n.seed = uint32_t(r.next());
            n.freq = float(r.range(40, 3000));
            n.velocity = float(r.range(10, 100)) / 100.0f;
            n.pan = float(r.range(-100, 100)) / 100.0f;
            s.notes.push_back(n);
        }
        std::sort(s.notes.begin(), s.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
        check("synthetic/chunked", s, 50000);
    }
    char line[160];
    std::snprintf(line, sizeof line, "audio note render: worst max err %.3g, worst PSNR %.1f dB (bound 2e-3, 70 dB)\n", worstErr, worstPsnr);
    std::cout << line;
    gpu.shutdown(d);
}
} // namespace aiverse::computegpu::test
