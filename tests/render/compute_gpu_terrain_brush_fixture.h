#pragma once
#include "compute_gpu_common.h"
#include "engine/world/GpuTerrainBrush.h"

// Terrain brushes (engine/world/TerrainBrush.h) vs their GPU twin (GpuTerrainBrush.h): every sculpt op as a stroke of
// dabs on a rough 129 x 97 grid (k = 4), then material paint. Tolerance (authoring data): every height sample within
// one step (1/16 unit) of the CPU after the whole stroke, every splat byte within one step; most samples identical.
namespace aiverse::computegpu::test {
inline void runTerrainBrush(gfx::Device& d) {
    namespace tb = aiverse::world::terrain_brush;
    if (!tb::GpuTerrainBrush::supported(d)) { std::cout << "COMPUTE GPU terrain brush SKIP\n"; return; }
    tb::GpuTerrainBrush gpu;
    require(gpu.initialize(d), "compile terrain brush kernels", d);
    const int W = 32, H = 24, k = 4, SW = W * k + 1, SH = H * k + 1;
    const size_t n = size_t(SW) * size_t(SH);
    std::vector<int16_t> base(n);
    Rng rng(41);
    for (int j = 0; j < SH; ++j)
        for (int i = 0; i < SW; ++i)
            base[size_t(j) * size_t(SW) + size_t(i)] = int16_t(std::lround((std::sin(i * 0.11f) * 3 + std::cos(j * 0.07f) * 2) * 16) + rng.range(-6, 6));
    const auto stamp = tb::builtinStamp("crater", 3);
    struct Case { tb::Op op; float strength, hardness; };
    const Case cases[] = {{tb::Op::Raise, 0.8f, 0.2f}, {tb::Op::Lower, 1.3f, 0.0f}, {tb::Op::Set, 4.5f, 0.5f}, {tb::Op::Flatten, 0.7f, 0.3f},
                          {tb::Op::Noise, 1.1f, 0.1f}, {tb::Op::Smooth, 0.9f, 0.4f}, {tb::Op::Erode, 1.0f, 0.2f}, {tb::Op::Stamp, 2.5f, 0.0f}};
    int worst = 0;
    size_t differing = 0, total = 0;
    for (const auto& c : cases) {
        std::vector<int16_t> cpu = base;
        std::vector<tb::Dab> dabs;
        for (int s = 0; s < 6; ++s) {   // a stroke across the map, partly off its edge
            tb::Dab dab;
            dab.op = c.op; dab.strength = c.strength; dab.hardness = c.hardness; dab.seed = 7u + uint32_t(s);
            dab.x = -1.5f + float(s) * 6.7f; dab.z = 3.0f + float(s) * 3.9f; dab.radius = 2.5f + float(s % 3); dab.angle = 0.4f * float(s);
            dabs.push_back(dab);
            const tb::Stamp image{stamp.data(), tb::kBuiltinStampSize, tb::kBuiltinStampSize};
            tb::applyDab({cpu.data(), SW, SH, k}, dab, &image);
        }
        Buffers b(d);
        const auto grid = b.upload(tb::gpuPackHeights(base.data(), n)), scratch = b.make(n * 4), st = b.upload(stamp), tg = b.make(16);
        for (const auto& dab : dabs)
            submit(d, [&] { return gpu.dab(d, grid, scratch, st, tg, SW, SH, k, dab, tb::kBuiltinStampSize, tb::kBuiltinStampSize); });
        const auto out = b.read<int32_t>(grid, n);
        int caseWorst = 0;
        for (size_t s = 0; s < n; ++s) {
            const int e = std::abs(out[s] - int32_t(cpu[s]));
            caseWorst = std::max(caseWorst, e);
            differing += e != 0;
        }
        total += n;
        worst = std::max(worst, caseWorst);
        std::cout << "  terrain sculpt " << tb::opName(c.op) << ": max error " << caseWorst << " step(s)\n";
        if (caseWorst > 1) throw std::runtime_error(std::string("terrain sculpt ") + tb::opName(c.op) + " beyond one height step");
    }
    {   // material paint
        std::vector<uint8_t> cpu(n * 4, 0);
        for (size_t s = 0; s < n; ++s) cpu[s * 4 + size_t(s % 3)] = 255;
        const auto packed = tb::gpuPackSplat(cpu.data(), n);
        Buffers b(d);
        const auto sp = b.upload(packed);
        for (int s = 0; s < 5; ++s) {
            const float x = 2.0f + float(s) * 6.1f, z = 20.0f - float(s) * 3.3f, radius = 3.0f + float(s), strength = 0.35f + 0.15f * float(s);
            const int layer = s % 4;
            const float hardness = 0.1f * float(s);
            tb::paintSplat({cpu.data(), SW, SH, k}, x, z, radius, layer, strength, hardness);
            submit(d, [&] { return gpu.paint(d, sp, SW, SH, k, x, z, radius, layer, strength, hardness); });
        }
        const auto out = b.read<uint32_t>(sp, n);
        int splatWorst = 0;
        for (size_t s = 0; s < n; ++s)
            for (int l = 0; l < 4; ++l) splatWorst = std::max(splatWorst, std::abs(int((out[s] >> (8 * l)) & 255u) - int(cpu[s * 4 + size_t(l)])));
        std::cout << "  terrain splat paint: max error " << splatWorst << " step(s)\n";
        if (splatWorst > 1) throw std::runtime_error("terrain splat paint beyond one step");
    }
    std::cout << "COMPUTE GPU terrain brush PASS (max " << worst << " height step, " << differing << " of " << total
              << " samples differ)\n";
}
} // namespace aiverse::computegpu::test
