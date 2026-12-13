#pragma once
#include "compute_gpu_common.h"
#include "engine/game/gen/GpuGen.h"

namespace aiverse::computegpu::test {
namespace gen {
using namespace aiverse::gen;
struct Pt { int64_t x, y, z; };
inline std::vector<Pt> points(uint64_t seed, size_t count) {
    Rng r(seed);
    std::vector<Pt> out(count);
    const int64_t edge = kGpuGenCoordinateLimit - 1;
    auto one = [&]() -> int64_t {
        const auto pick = r.next() % 16;
        if (pick < 9) return r.range(-3000 * int64_t(kOne), 3000 * int64_t(kOne));       // map scale
        if (pick < 11) return r.range(-4, 4) * kOne + r.range(-2, 2);                     // lattice boundaries
        if (pick < 13) return r.range(-kOne, kOne) * 7;                                   // planet directions * freq
        if (pick < 15) return r.range(edge - 64 * int64_t(kOne), edge);                   // coordinate limit
        return -r.range(edge - 64 * int64_t(kOne), edge);
    };
    for (auto& p : out) p = {one(), one(), one()};
    return out;
}
inline void runCase(gfx::Device& d, GpuGenNoise& gpu, const GpuGenNoiseRequest& req, const char* name, size_t count,
                    size_t& total) {
    const auto params = gpuGenNoiseParams(req, uint32_t(count));
    require(params.has_value(), std::string("valid options for ") + name, d);
    const auto pts = points(req.seed ^ 0x9eull ^ count, count);
    std::vector<int64_t> packed;
    packed.reserve(count * 3);
    for (const auto& p : pts) { require(gpuGenNoiseFits(p.x, p.y, p.z), "point inside limits", d); packed.insert(packed.end(), {p.x, p.y, p.z}); }
    Buffers b(d);
    const auto pb = b.upload(packed), ob = b.make(count * 4);
    submit(d, [&] { return gpu.dispatch(d, pb, ob, *params); });
    const auto got = b.read<int32_t>(ob, count);
    for (size_t i = 0; i < count; ++i) {
        const int32_t want = gpuGenNoiseReference(req, pts[i].x, pts[i].y, pts[i].z);
        if (got[i] != want)
            require(false, std::string("GPU gen noise ") + name + " point " + std::to_string(i) + " gpu " +
                               std::to_string(got[i]) + " cpu " + std::to_string(want), d);
    }
    total += count;
    std::cout << "  gen noise " << name << ": " << count << " points bit-identical\n";
}
inline void runDistance(gfx::Device& d, GpuGenDistance& gpu, int w, int h, int cap, uint64_t seed, int density) {
    Rng r(seed);
    std::vector<uint8_t> src(size_t(w * h));
    // blobs of water like a generated map: noise threshold plus scattered single cells
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            src[size_t(y * w + x)] = (fbm2(int64_t(x) << 13, int64_t(y) << 13, uint32_t(seed), Fbm{}) < -density) ||
                                     r.next() % 997 == 0;
    std::vector<uint32_t> src32(src.begin(), src.end());
    Buffers b(d);
    const size_t n = size_t(w * h);
    const auto sb = b.upload(src32), ab = b.make(n * 4), bb = b.make(n * 4);
    submit(d, [&] { return gpu.run(d, w, h, cap, sb, ab, bb); });
    const auto got = b.read<int32_t>(GpuGenDistance::resultInB(cap) ? bb : ab, n);
    const auto want = distanceToSources(w, h, src, cap);
    size_t sources = 0;
    for (size_t i = 0; i < n; ++i) {
        sources += src[i] != 0;
        if (got[i] != want[i])
            require(false, "GPU gen distance " + std::to_string(w) + "x" + std::to_string(h) + " cap " + std::to_string(cap) +
                               " cell " + std::to_string(i) + " gpu " + std::to_string(got[i]) + " cpu " + std::to_string(want[i]), d);
    }
    std::cout << "  gen distance " << w << "x" << h << " cap " << cap << " (" << sources << " sources): bit-identical\n";
}
} // namespace gen

inline void runGen(gfx::Device& d) {
    using namespace aiverse::gen;
    if (!GpuGenNoise::supported(d) || !GpuGenDistance::supported(d)) { std::cout << "COMPUTE GPU map generation SKIP\n"; return; }
    GpuGenNoise noise; require(noise.initialize(d), "compile map generator noise kernel", d);
    size_t total = 0;
    GpuGenNoiseRequest r; r.seed = 0x5eed1234u;
    r.kind = GpuGenNoiseKind::Value2; gen::runCase(d, noise, r, "value2", 4096, total);
    r.kind = GpuGenNoiseKind::Gradient2; gen::runCase(d, noise, r, "gradient2", 4096, total);
    r.kind = GpuGenNoiseKind::Gradient3; gen::runCase(d, noise, r, "gradient3", 4096, total);
    r.kind = GpuGenNoiseKind::Fbm2; r.fbm = Fbm{}; gen::runCase(d, noise, r, "fbm2 default", 2048, total);
    r.fbm.value = true; gen::runCase(d, noise, r, "fbm2 value", 2048, total);
    r.fbm = Fbm{}; r.fbm.octaves = 6; r.fbm.ridged = 40000; r.fbm.warp = 3 * kOne; r.fbm.gain = 30000;
    gen::runCase(d, noise, r, "fbm2 ridged warp", 1024, total);
    r.fbm.value = true; gen::runCase(d, noise, r, "fbm2 value ridged warp", 1024, total);
    r.fbm = Fbm{}; r.fbm.octaves = 30; r.fbm.gain = kOne; gen::runCase(d, noise, r, "fbm2 30 octaves gain 1", 256, total);
    r.fbm = Fbm{}; r.fbm.octaves = 0; gen::runCase(d, noise, r, "fbm2 no octaves", 256, total);
    r.fbm = Fbm{}; r.fbm.gain = -20000; gen::runCase(d, noise, r, "fbm2 negative gain", 256, total);
    r.fbm = Fbm{}; r.fbm.ridged = kOne * 2; gen::runCase(d, noise, r, "fbm2 ridged over 1", 512, total);
    r.kind = GpuGenNoiseKind::Fbm3; r.fbm = Fbm{}; gen::runCase(d, noise, r, "fbm3 default", 2048, total);
    r.fbm.octaves = 4; r.fbm.ridged = 65536; r.fbm.warp = kOne / 2; gen::runCase(d, noise, r, "fbm3 ridged warp", 512, total);
    r.seed = 0xffffffffu; r.fbm = Fbm{}; gen::runCase(d, noise, r, "fbm3 seed max", 512, total);
    noise.shutdown(d);

    GpuGenDistance dist; require(dist.initialize(d), "compile map generator distance kernels", d);
    gen::runDistance(d, dist, 64, 64, 16, 7, 20000);
    gen::runDistance(d, dist, 257, 129, 16, 11, 30000);
    gen::runDistance(d, dist, 96, 200, 7, 13, 50000);
    gen::runDistance(d, dist, 40, 30, 0, 17, 10000);
    gen::runDistance(d, dist, 1, 50, 5, 19, 0);
    gen::runDistance(d, dist, 128, 128, 33, 23, 70000);   // few sources: many cells stay capped
    dist.shutdown(d);
    std::cout << "COMPUTE GPU map generation PASS (" << total << " noise points)\n";
}
} // namespace aiverse::computegpu::test
