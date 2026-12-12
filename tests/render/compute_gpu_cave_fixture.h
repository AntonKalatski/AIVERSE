#pragma once
#include "compute_gpu_common.h"
#include "engine/render/TerraWeaveCavernsGpuMesh.h"
#include <chrono>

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
        else if (pick < 8 && (r.next() & 1)) p = {r.range(-kLimitCm, kLimitCm), r.range(-kLimitCm, kLimitCm), r.range(-kLimitCm, kLimitCm)};
        // beyond int32 on x / z (the unchecked field accepts them): the int64 fallback paths
        else p = {r.range(-4000000000000LL, 4000000000000LL), r.range(s.minYcm - 500, s.maxYcm + 500), r.range(-4000000000000LL, 4000000000000LL)};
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
// perPass 0: whole chunk in one dispatch per stage; otherwise the mobile windows (several submissions).
inline void runMesh(gfx::Device& d, GpuCaveMesh& gpu, const Settings& s, ChunkKey3 key, uint32_t res, int32_t spacing,
                    const char* name, size_t& tiesTotal, bool passes = true) {
    const auto start = std::chrono::steady_clock::now();
    const auto p = gpuCaveChunkParams(s, key, res, spacing);
    const uint32_t ns = GpuCaveMesh::sampleCount(p), nc = GpuCaveMesh::cubeCount(p);
    Buffers b(d);
    const auto sb = b.make(size_t(ns) * 8), cb = b.make(size_t(nc) * 4), mb = b.make(size_t(ns) * 4);
    const uint32_t gridPer = passes ? GpuCaveMesh::kGridPassSamples : 0, edgePer = passes ? GpuCaveMesh::kEdgePassVertices : 0;
    for (uint32_t pass = 0; pass < GpuCaveMesh::passCount(ns, gridPer); ++pass)
        submit(d, [&] { return gpu.gridValues(d, sb, p, pass * gridPer, gridPer); });
    submit(d, [&] { return gpu.countTriangles(d, sb, cb, p) && gpu.edgeMasks(d, sb, mb, p); });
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
    std::vector<uint32_t> offsets, table, ids;
    const uint32_t total = gpuCavePrefix(b.read<uint32_t>(cb, nc), offsets);
    const uint32_t edgeCount = gpuCaveEdgeTable(b.read<uint32_t>(mb, ns), table, ids);
    const CaveMesh cpu = generateCaveMesh(s, key, res, spacing);
    if (!total) {
        require(cpu.indices.empty() && !edgeCount, std::string("empty GPU cave mesh ") + name, d);
        std::cout << "  cave mesh " << name << ": empty chunk, " << ns << " samples bit-identical\n";
        return;
    }
    const auto ob = b.upload(offsets), tab = b.upload(table), ib = b.upload(ids);
    const auto eb = b.make(size_t(edgeCount) * 32), tb = b.make(size_t(total) * 12);
    const uint32_t edgePasses = GpuCaveMesh::passCount(edgeCount, edgePer);
    for (uint32_t pass = 0; pass < edgePasses; ++pass)
        submit(d, [&] { return gpu.edgeVertices(d, sb, ib, eb, edgeCount, p, pass * edgePer, edgePer); });
    submit(d, [&] { return gpu.emitTriangles(d, sb, ob, tab, tb, total, p); });
    size_t ties = 0;
    const CaveMesh got = gpuCaveCompact(s, key, res, spacing, b.read<int32_t>(eb, size_t(edgeCount) * 8), b.read<int32_t>(tb, size_t(total) * 3),
                                        total, &ties);
    tiesTotal += ties;
    if (got.vertices.size() != cpu.vertices.size())
        require(false, std::string("GPU cave mesh ") + name + " triangles " + std::to_string(got.vertices.size() / 3) + " cpu " +
                           std::to_string(cpu.vertices.size() / 3), d);
    require(got.indices == cpu.indices, std::string("cave mesh index layout ") + name, d);
    for (size_t i = 0; i < cpu.vertices.size(); ++i)
        if (std::memcmp(&got.vertices[i], &cpu.vertices[i], sizeof(MeshVertex)) != 0) {
            const auto& a = got.vertices[i]; const auto& c = cpu.vertices[i];
            require(false, std::string("GPU cave mesh ") + name + " vertex " + std::to_string(i) + " gpu (" + std::to_string(a.x) + " " +
                               std::to_string(a.y) + " " + std::to_string(a.z) + " n " + std::to_string(a.nx) + " " + std::to_string(a.ny) + " " +
                               std::to_string(a.nz) + ") cpu (" + std::to_string(c.x) + " " + std::to_string(c.y) + " " + std::to_string(c.z) +
                               " n " + std::to_string(c.nx) + " " + std::to_string(c.ny) + " " + std::to_string(c.nz) + ")", d);
        }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::cout << "  cave mesh " << name << ": " << ns << " samples, " << edgeCount << " edge vertices (" << edgePasses << " passes), "
              << cpu.indices.size() / 3 << " triangles bit-identical (" << ties << " tie vertices finished on the CPU), " << ms << " ms\n";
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
    size_t ties = 0;
    // Chunks that cross caves: chunk (0, -1, 0) at the default 16 x 100 cm spans y -1600..0 (top band edge).
    for (int64_t k = 0; k < 4; ++k) cave::runMesh(d, gpu, dense, {k - 2, k - 1, 1 - k}, 16, 100, "dense 16^3", ties);
    cave::runMesh(d, gpu, dense, {0, 0, 0}, 32, 75, "dense 32^3", ties);
    cave::runMesh(d, gpu, s, {3, -2, -1}, 24, 200, "default 24^3", ties);
    cave::runMesh(d, gpu, s, {1, -1, 0}, 16, 100, "default band edge", ties);
    // a different chunk from {0, 0, 0} above, whole stages in one dispatch each
    cave::runMesh(d, gpu, dense, {1, 0, -1}, 32, 75, "dense 32^3 {1,0,-1} one dispatch", ties, false);
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU caves PASS (" << ties << " tie vertices finished on the CPU)\n";
}
} // namespace aiverse::computegpu::test
