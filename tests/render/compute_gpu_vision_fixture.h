#pragma once
#include "compute_gpu_common.h"
#include "engine/game/GpuVision.h"

namespace aiverse::computegpu::test {
namespace vision {
using namespace aiverse::game;
struct Map { int W, H; std::vector<int64_t> occ, base; std::vector<int8_t> level; };
// Rolling ground (corner sums in 1/64 units), cliff levels, scattered blockers and smoke discs.
inline Map makeMap(int W, int H, uint64_t seed, int64_t amplitude) {
    Rng r(seed);
    Map m{W, H, {}, {}, {}};
    const size_t n = size_t(W) * size_t(H);
    m.base.resize(n); m.level.resize(n);
    const double fx = double(r.range(2, 9)) / double(W), fy = double(r.range(2, 9)) / double(H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double h = std::sin(x * fx * 6.283) * std::cos(y * fy * 6.283) + 0.3 * std::sin((x + 2 * y) * 0.37);
            m.base[size_t(y * W + x)] = int64_t(h * double(amplitude)) + r.range(-3, 3);
            m.level[size_t(y * W + x)] = int8_t(std::max(0, int(h * 2 + 1.5)));
        }
    m.occ = m.base;
    for (size_t i = 0; i < n; ++i)
        if (r.next() % 23 == 0) m.occ[i] = m.base[i] + r.range(64, 64 * 6);   // blockers
    for (int s = 0; s < 4; ++s) {   // smoke discs
        const int cx = int(r.range(0, W - 1)), cy = int(r.range(0, H - 1)), rr = int(r.range(1, 4));
        for (int y = cy - rr; y <= cy + rr; ++y) for (int x = cx - rr; x <= cx + rr; ++x)
            if (x >= 0 && y >= 0 && x < W && y < H && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= rr * rr)
                m.occ[size_t(y * W + x)] = std::max(m.occ[size_t(y * W + x)], m.base[size_t(y * W + x)] + 64 * 8);
    }
    return m;
}
inline void runCase(gfx::Device& d, GpuVisionFlat& gpu, const Map& m, int e2, int64_t targetUp, size_t viewers,
                    uint64_t seed, int maxR, const char* name) {
    Rng r(seed);
    std::vector<VisionFlatViewer> vs(viewers);
    for (auto& v : vs) {
        v.cx = int32_t(r.range(-3, m.W + 2)); v.cy = int32_t(r.range(-3, m.H + 2));   // level-rule eyes may be off the map
        v.r = int32_t(r.range(-1, maxR));
        v.mode = r.next() % 5 == 0 ? 1u : 0u;
        if (v.mode == 0) { v.cx = std::clamp(v.cx, 0, m.W - 1); v.cy = std::clamp(v.cy, 0, m.H - 1); }   // LOS eyes are on the map
        const int ex = std::clamp(int(v.cx), 0, m.W - 1), ey = std::clamp(int(v.cy), 0, m.H - 1);
        v.eye = v.mode == 1 ? int64_t(r.range(-1, 3)) : m.base[size_t(ey * m.W + ex)] + r.range(32, 400);
    }
    std::vector<int32_t> packed;
    const auto total = gpuVisionPackViewers(vs, packed);
    require(total.has_value(), "pack viewers", d);
    if (*total == 0) return;
    const auto params = gpuVisionParams(*total, uint32_t(vs.size()), m.W, m.H, e2, targetUp);
    require(params.has_value(), "vision params", d);
    Buffers b(d);
    const auto cb = b.upload(gpuVisionPackCells(m.occ, m.base, m.level)), vb = b.upload(packed), fb = b.make(size_t(*total) * 4);
    submit(d, [&] { return gpu.dispatch(d, cb, vb, fb, *params); });
    const auto flags = b.read<uint32_t>(fb, *total);
    size_t seen = 0, offset = 0;
    std::vector<uint8_t> want;
    for (size_t v = 0; v < vs.size(); ++v) {
        visionFlatViewerCells(m.occ.data(), m.base.data(), m.level.data(), m.W, m.H, e2, targetUp, vs[v], want);
        for (size_t c = 0; c < want.size(); ++c) {
            if (flags[offset + c] != want[c])
                require(false, std::string("GPU vision ") + name + " viewer " + std::to_string(v) + " cell " + std::to_string(c) +
                                   " gpu " + std::to_string(flags[offset + c]) + " cpu " + std::to_string(want[c]), d);
            seen += want[c];
        }
        offset += want.size();
    }
    std::cout << "  vision " << name << ": " << vs.size() << " viewers, " << *total << " box cells (" << seen << " seen), bit-identical\n";
}
} // namespace vision

inline void runVision(gfx::Device& d) {
    using namespace aiverse::game;
    if (!GpuVisionFlat::supported(d)) { std::cout << "COMPUTE GPU vision SKIP\n"; return; }
    GpuVisionFlat gpu; require(gpu.initialize(d), "compile vision kernel", d);
    const auto a = vision::makeMap(96, 80, 3, 64 * 3);
    vision::runCase(d, gpu, a, 1, 32, 300, 5, 24, "96x80 circles");
    vision::runCase(d, gpu, a, 4, 0, 200, 6, 30, "96x80 ellipse e=2");
    const auto b = vision::makeMap(257, 129, 9, 64 * 40);   // steep ground: many hidden cells
    vision::runCase(d, gpu, b, 1, 64 * 2, 120, 7, 48, "257x129 steep");
    const auto c = vision::makeMap(1, 64, 11, 64);
    vision::runCase(d, gpu, c, 1, 16, 40, 8, 12, "1x64 strip");
    const auto big = vision::makeMap(64, 64, 13, int64_t(1) << 34);   // heights beyond 32 bits
    vision::runCase(d, gpu, big, 1, int64_t(1) << 33, 60, 9, 20, "64x64 huge heights");
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU flat vision PASS\n";
}
} // namespace aiverse::computegpu::test
