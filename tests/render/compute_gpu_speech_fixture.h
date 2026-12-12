#pragma once
#include "compute_gpu_common.h"
#include "engine/audio/speech/GpuSpeechRender.h"

// VOCE speech renderer (engine/audio/speech, renderSample) vs its GPU twin (GpuSpeechRender.h): whole Russian and
// English lines for every voice preset, rendered in two dispatches (the second starts mid-frame). Tolerance
// (presentation audio): max abs error <= 2e-3 and PSNR >= 70 dB per line.
namespace aiverse::computegpu::test {
inline void runSpeech(gfx::Device& d) {
    namespace sp = aiverse::audio::speech;
    if (!sp::GpuSpeechRender::supported(d)) { std::cout << "COMPUTE GPU speech SKIP\n"; return; }
    sp::GpuSpeechRender gpu;
    require(gpu.initialize(d), "compile speech kernel", d);
    struct Line { const char* preset; const char* text; };
    const Line lines[] = {{"male", "Привет, путник! Сегодня двенадцать торговцев."}, {"female", "Careful, enemies ahead. Are you ready?"},
                          {"child", "Мама, смотри!"}, {"elder", "Давным-давно здесь жили великаны."}, {"robot", "Система готова."},
                          {"giant", "Who dares to enter my cave?"}, {"whisper", "Тише, он рядом."}};
    double worst = 0, worstPsnr = 1e9;
    for (const auto& l : lines) {
        sp::Voice v;
        sp::voicePreset(l.preset, v);
        const auto u = sp::plan(l.text, v);
        const auto t = sp::controls(u, v);
        std::vector<float> cpu(t.samples);
        sp::render(t, cpu);
        Buffers b(d);
        const auto fr = b.upload(sp::gpuPackFrames(t)), harm = b.upload(t.harm), noise = b.upload(t.noise);
        const size_t split = t.samples / 2 + 17;   // second dispatch starts inside a frame
        const auto out1 = b.make(split * 4), out2 = b.make((t.samples - split) * 4);
        submit(d, [&] { return gpu.render(d, t, fr, harm, noise, out1, 0, split) && gpu.render(d, t, fr, harm, noise, out2, split, t.samples - split); });
        auto g = b.read<float>(out1, split);
        const auto g2 = b.read<float>(out2, t.samples - split);
        g.insert(g.end(), g2.begin(), g2.end());
        double err = 0, se = 0, peak = 0;
        for (size_t i = 0; i < cpu.size(); ++i) {
            const double e = std::abs(double(g[i]) - cpu[i]);
            err = std::max(err, e);
            se += e * e;
            peak = std::max(peak, double(std::abs(cpu[i])));
        }
        const double mse = se / double(std::max<size_t>(1, cpu.size()));
        const double psnr = mse > 0 ? 10 * std::log10(peak * peak / mse) : 200;
        std::cout << "  speech " << l.preset << ": " << cpu.size() << " samples, max error " << err << ", PSNR " << psnr << " dB\n";
        if (!(err <= 2e-3) || !(psnr >= 70)) throw std::runtime_error(std::string("speech ") + l.preset + " beyond tolerance");
        worst = std::max(worst, err);
        worstPsnr = std::min(worstPsnr, psnr);
    }
    std::cout << "COMPUTE GPU speech PASS (max error " << worst << ", min PSNR " << worstPsnr << " dB)\n";
}
} // namespace aiverse::computegpu::test
