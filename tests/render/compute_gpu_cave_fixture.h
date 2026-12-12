#pragma once
#include "compute_gpu_common.h"
#include "engine/render/TerraWeaveCavernsGpuMesh.h"

namespace aiverse::computegpu::test {
namespace cave {
using namespace aiverse::terraweave::caverns;
inline void runField(gfx::Device& d, GpuCaveMesh& gpu, const Settings& s, size_t count, uint64_t seed, const char* name) {
    Rng r(seed);
    std::vector<PointCm> pts(count);
    for (auto& p : pts) {
        const auto pick = r.next() % 8;
        if (pick < 5) p = {r.range(-60000, 60000), r.range(s.minYcm - 500, s.maxYcm + 500), r.range(-60000, 60000)};
        else if (pick < 7) p = {r.range(-kLimitCm, kLimitCm), r.range(s.minYcm, s.maxYcm - 1), r.range(-kLimitCm, kLimitCm)};
        else p = {r.range(-kLimitCm, kLimitCm), r.range(-kLimitCm, kLimitCm), r.range(-kLimitCm, kLimitCm)};
    }
    std::vector<int64_t> packed;
    for (const auto& p : pts) packed.insert(packed.end(), {p.x, p.y, p.z});
    const auto params = gpuCaveParams(s, uint32_t(count));
    Buffers b(d);
    const auto pb = b.upload(packed), vb = b.make(count * 8);
    submit(d, [&] { return gpu.field(d, pb, vb, params); });
    const auto got = b.read<int64_t>(vb, count);
    size_t open = 0;
    for (size_t i = 0; i < count; ++i) {
        const int64_t want = caveFieldCmUnchecked(s, pts[i]);
        if (got[i] != want)
            require(false, std::string("GPU cave field ") + name + " point " + std::to_string(i) + " gpu " + std::to_string(got[i]) +
                               " cpu " + std::to_string(want), d);
        open += want > 0;
    }
    std::cout << "  cave field " << name << ": " << count << " points bit-identical (" << open << " in a cave)\n";
}
inline void runMesh(gfx::Device& d, GpuCaveMesh& gpu, const Settings& s, ChunkKey3 key, uint32_t res, int32_t spacing,
                    const char* name, size_t& tiesTotal) {
    const auto p = gpuCaveChunkParams(s, key, res, spacing);
    const uint32_t ns = GpuCaveMesh::sampleCount(p), nc = GpuCaveMesh::cubeCount(p);
    Buffers b(d);
    const auto sb = b.make(size_t(ns) * 8), cb = b.make(size_t(nc) * 4);
    submit(d, [&] { return gpu.gridValues(d, sb, p) && gpu.countTriangles(d, sb, cb, p); });
    // samples are the authoritative field: bit-identical
    const auto samples = b.read<int64_t>(sb, ns);
    const int64_t span = int64_t(res) * spacing;
    const PointCm origin{key.x * span, key.y * span, key.z * span};
    const uint32_t n = res + 1;
    for (uint32_t i = 0; i < ns; ++i) {
        const PointCm q{origin.x + int64_t(i % n) * spacing, origin.y + int64_t((i / n) % n) * spacing, origin.z + int64_t(i / (n * n)) * spacing};
        const int64_t want = caveFieldCmUnchecked(s, q);
        if (samples[i] != want) require(false, std::string("GPU cave grid ") + name + " node " + std::to_string(i), d);
    }
    std::vector<uint32_t> offsets;
    const uint32_t total = gpuCavePrefix(b.read<uint32_t>(cb, nc), offsets);
    const CaveMesh cpu = generateCaveMesh(s, key, res, spacing);
    if (!total) {
        require(cpu.indices.empty(), std::string("empty GPU cave mesh ") + name, d);
        std::cout << "  cave mesh " << name << ": empty chunk, " << ns << " samples bit-identical\n";
        return;
    }
    const auto ob = b.upload(offsets), vb = b.make(size_t(total) * 72), tb = b.make(size_t(total) * 40);
    submit(d, [&] { return gpu.emitTriangles(d, sb, ob, vb, tb, total, p); });
    size_t ties = 0;
    const CaveMesh got = gpuCaveCompact(key, b.read<float>(vb, size_t(total) * 18), b.read<int32_t>(tb, size_t(total) * 10), total, &ties);
    tiesTotal += ties;
    if (got.vertices.size() != cpu.vertices.size())
        require(false, std::string("GPU cave mesh ") + name + " triangles " + std::to_string(got.vertices.size() / 3) + " cpu " +
                           std::to_string(cpu.vertices.size() / 3) + " (ties " + std::to_string(ties) + ")", d);
    double maxPos = 0, maxNormal = 0;
    size_t cmDiff = 0;
    for (size_t i = 0; i < cpu.vertices.size(); ++i) {
        const auto& a = got.vertices[i]; const auto& c = cpu.vertices[i];
        const double dp = std::max({std::abs(double(a.x) - c.x), std::abs(double(a.y) - c.y), std::abs(double(a.z) - c.z)});
        maxPos = std::max(maxPos, dp);
        cmDiff += dp > 0.005;
        maxNormal = std::max({maxNormal, std::abs(double(a.nx) - c.nx), std::abs(double(a.ny) - c.ny), std::abs(double(a.nz) - c.nz)});
    }
    require(got.indices == cpu.indices, std::string("cave mesh index layout ") + name, d);
    if (maxPos > 0.0101 || cmDiff > 3 * ties || maxNormal > 1e-4)
        require(false, std::string("GPU cave mesh ") + name + " max position error " + std::to_string(maxPos) + " m, " +
                           std::to_string(cmDiff) + " vertices off by a centimetre (ties " + std::to_string(ties) + "), normal error " +
                           std::to_string(maxNormal), d);
    std::cout << "  cave mesh " << name << ": " << ns << " samples bit-identical, " << cpu.indices.size() / 3 << " triangles, max position error "
              << maxPos << " m (" << cmDiff << " vertices on ties), normal error " << maxNormal << "\n";
}
} // namespace cave

inline void runCaves(gfx::Device& d) {
    using namespace aiverse::terraweave::caverns;
    if (!GpuCaveMesh::supported(d)) { std::cout << "COMPUTE GPU caves SKIP\n"; return; }
    GpuCaveMesh gpu; require(gpu.initialize(d), "compile cave kernels", d);
    Settings s;
    cave::runField(d, gpu, s, 4096, 1, "default");
    Settings dense = s; dense.seed = 0xfeedfacecafebeefull; dense.tunnelChance = 900; dense.chamberChance = 600; dense.cellCm = 1800;
    dense.tunnelRadiusCm = 600; dense.chamberRadiusCm = 900; dense.minYcm = -20000; dense.maxYcm = 20000;
    cave::runField(d, gpu, dense, 4096, 2, "dense");
    if (!GpuCaveMesh::meshSupported(d)) {
        // Adreno: chunk meshes stay on the CPU (see GpuCaveMesh::meshSupported); the kernels refuse to encode there.
        std::cout << "COMPUTE GPU caves PASS (point density only; chunk mesh SKIP on " << d.info().name << ": CPU caves)\n";
        gpu.shutdown(d);
        return;
    }
    size_t ties = 0;
    // Chunks that cross caves: chunk (0, -1, 0) at the default 16 x 100 cm spans y -1600..0 (top band edge).
    for (int64_t k = 0; k < 4; ++k) cave::runMesh(d, gpu, dense, {k - 2, k - 1, 1 - k}, 16, 100, "dense 16^3", ties);
    cave::runMesh(d, gpu, dense, {0, 0, 0}, 32, 75, "dense 32^3", ties);
    cave::runMesh(d, gpu, s, {3, -2, -1}, 24, 200, "default 24^3", ties);
    cave::runMesh(d, gpu, s, {1, -1, 0}, 16, 100, "default band edge", ties);
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU caves PASS (" << ties << " candidate triangles touch a rounding tie)\n";
}
} // namespace aiverse::computegpu::test
