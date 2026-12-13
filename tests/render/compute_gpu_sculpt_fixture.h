#pragma once
#include "compute_gpu_common.h"
#include "compute_gpu_modeling_fixture.h"
#include "libraries/include/aiverselib/modeling/GpuSculpt.h"

// Modeling sculpt brushes (Sculpt.h) vs their GPU twin (GpuSculpt.h): every brush, pressure ramps and mirrored
// strokes, applied as one dab sequence in one submission. Tolerance check (authoring geometry, not simulation state):
// |gpu - cpu| <= 1e-5 + 1e-5 |p| per coordinate, mask within 1e-5.
namespace aiverse::computegpu::test {
inline std::vector<aiverse::modeling::SculptStroke> sculptFixtureStrokes() {
    using namespace aiverse::modeling;
    std::vector<SculptStroke> out;
    auto arc = [](float y0, float y1, int n, float pressureFrom, float pressureTo) {
        std::vector<SculptPoint> p;
        for (int k = 0; k < n; ++k) {
            const float t = float(k) / float(n - 1), a = .3f + 1.1f * t, y = y0 + (y1 - y0) * t;
            const float r = std::sqrt(std::max(0.f, 1.3f * 1.3f - y * y));
            const render::float3 pos{r * std::cos(a), y, r * std::sin(a)};
            p.push_back({pos, render::normalize(pos), pressureFrom + (pressureTo - pressureFrom) * t});
        }
        return p;
    };
    auto stroke = [&](SculptBrush b, float sign, float radius, float strength, uint32_t sym, std::vector<SculptPoint> pts) {
        SculptStroke s; s.brush = b; s.sign = sign; s.radius = radius; s.strength = strength; s.symmetry = sym; s.points = std::move(pts);
        out.push_back(s);
    };
    stroke(SculptBrush::Draw, 1, .25f, .8f, 0, arc(-.4f, .5f, 9, .2f, 1));           // pull
    stroke(SculptBrush::Draw, -1, .18f, .6f, 1, arc(.6f, .1f, 7, 1, .5f));            // push, x mirror
    stroke(SculptBrush::Mask, 1, .3f, 1, 0, arc(-.9f, -.6f, 4, 1, 1));                // mask the bottom band
    stroke(SculptBrush::Draw, 1, .4f, 1, 0, arc(-.9f, -.2f, 6, 1, 1));                // pull over the masked band
    stroke(SculptBrush::Smooth, 1, .3f, .7f, 5, arc(-.3f, .4f, 8, 1, .7f));            // smooth, x+z mirror
    stroke(SculptBrush::Flatten, 1, .22f, .9f, 2, arc(.2f, .8f, 6, .6f, 1));          // flatten, y mirror
    stroke(SculptBrush::Mask, -1, .2f, .5f, 0, arc(-.8f, -.7f, 3, 1, 1));             // erase part of the mask
    stroke(SculptBrush::MaskInvert, 1, .1f, .5f, 0, {});
    stroke(SculptBrush::Draw, -1, .3f, .5f, 7, arc(-.2f, .3f, 5, 1, 1));              // push, x+y+z mirror, masked
    stroke(SculptBrush::MaskClear, 1, .1f, .5f, 0, {});
    stroke(SculptBrush::Smooth, 1, .5f, 1, 0, arc(-.5f, .5f, 6, 1, 1));
    return out;
}

inline void runModelingSculpt(gfx::Device& d) {
    using namespace aiverse::modeling;
    if (!GpuSculpt::supported(d)) { std::cout << "COMPUTE GPU modeling sculpt SKIP\n"; return; }
    GpuSculpt gpu;
    require(gpu.initialize(d), "compile modeling sculpt kernel", d);
    const auto sphere = modeling_sdf::uvSphere(96, 64, 1.3f);
    const auto t = meshTopology(sphere);
    const uint32_t n = uint32_t(t.positions.size());
    std::vector<SculptDab> dabs;
    for (const auto& s : sculptFixtureStrokes()) {
        const auto x = sculptDabs(s);
        dabs.insert(dabs.end(), x.begin(), x.end());
    }
    const auto start = sculptState(t.positions);
    Buffers b(d);
    const auto ba = b.upload(gpuSculptPack(start)), bb = b.make(size_t(n) * 16);
    const auto offb = b.upload(t.offsets), nbr = b.upload(t.neighbors);
    // Dabs in submissions of 64 (one parameter block per dispatch); returns the buffer holding the result.
    auto run = [&](gfx::BufferHandle x, gfx::BufferHandle y, const std::vector<SculptDab>& list) {
        for (size_t first = 0; first < list.size(); first += 64) {
            const std::vector<SculptDab> chunk(list.begin() + long(first), list.begin() + long(std::min(list.size(), first + 64)));
            gfx::BufferHandle r{};
            submit(d, [&] { r = gpu.apply(d, x, y, offb, nbr, n, chunk); return r.valid(); });
            if (r.id != x.id) std::swap(x, y);
        }
        return x;
    };
    const auto got = b.read<std::array<float, 4>>(run(ba, bb, dabs), n);
    const auto want = sculptApply(t, start, dabs);
    float worst = 0, worstMask = 0;
    size_t moved = 0;
    for (uint32_t k = 0; k < n; ++k) {
        const render::float3 w{want[k].x, want[k].y, want[k].z};
        const float e = std::max({std::abs(got[k][0] - w.x), std::abs(got[k][1] - w.y), std::abs(got[k][2] - w.z)});
        const float em = std::abs(got[k][3] - want[k].w);
        worst = std::max(worst, e);
        worstMask = std::max(worstMask, em);
        moved += render::length(w - t.positions[k]) > 1e-4f;
        if (!(e <= 1e-5f + 1e-5f * render::length(w)) || !(em <= 1e-5f))
            require(false, "GPU sculpt vertex " + std::to_string(k) + " error " + std::to_string(e) + " mask error " + std::to_string(em), d);
    }
    require(moved > n / 50, "GPU sculpt fixture strokes move the surface", d);
    for (const auto& s : sculptFixtureStrokes()) {   // each stroke alone from the start state
        const auto x = sculptDabs(s);
        const auto g = b.read<std::array<float, 4>>(run(b.upload(gpuSculptPack(start)), bb, x), n);
        const auto c = sculptApply(t, start, x);
        for (uint32_t k = 0; k < n; ++k) {
            const float e = std::max({std::abs(g[k][0] - c[k].x), std::abs(g[k][1] - c[k].y), std::abs(g[k][2] - c[k].z), std::abs(g[k][3] - c[k].w)});
            if (!(e <= 1e-5f + 1e-5f * render::length(render::float3{c[k].x, c[k].y, c[k].z})))
                require(false, "GPU sculpt single stroke brush " + std::to_string(int(s.brush)) + " vertex " + std::to_string(k) + " error " + std::to_string(e), d);
        }
    }
    gpu.shutdown(d);
    std::cout << "  modeling sculpt: " << n << " vertices, " << dabs.size() << " dabs, " << moved << " moved, max error " << worst
              << ", mask error " << worstMask << "\n";
    std::cout << "COMPUTE GPU modeling sculpt PASS\n";
}
} // namespace aiverse::computegpu::test
