#pragma once
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuNavGeneration.h"
#include "tests/libraries/nav_generation_scenes.h"

// NAV stage 2b GPU twin: navigation-mesh generation (raster, filters, open spans, connections, erosion,
// regions, contours) must equal NavMeshBuilder's field word for word: a full build for three agent
// radii, then a dynamic obstacle, its move and a geometry edit rebuilt in the same windows on the GPU.
namespace aiverse::nav::test {

inline void compareGenField(const GenField& cpu, const std::vector<uint32_t>& gpu, const std::string& what, const gfx::Device& d) {
    const auto& L = cpu.L;
    const std::pair<uint64_t, uint64_t> parts[] = {{0, L.dist(0)}, {L.dist(0), L.S()}, {L.reg(0), L.S()}, {L.enext(), L.E()},
                                                   {L.lead(0), L.E()}, {L.evtx(), 4 * L.E()}};
    for (const auto& [a, n] : parts)
        for (uint64_t i = a; i < a + n; ++i)
            if (cpu.w[i] != gpu[i])
                require(false, what + ": word " + std::to_string(i) + " cpu " + std::to_string(cpu.w[i]) + " gpu " + std::to_string(gpu[i]), d);
}

inline void runGeneration(gfx::Device& d) {
    if (!GpuNavGeneration::supported(d)) { std::cout << "NAV GPU navmesh generation SKIP\n"; return; }
    GpuNavGeneration g;
    require(g.initialize(d), "compile navmesh generation kernels", d);
    uint64_t spans = 0, contours = 0, words = 0;
    uint32_t batches = 0, updates = 0;
    for (int radius = 0; radius < 3; ++radius) {
        auto s = genscene::courtyard(5, radius);
        NavMeshBuilder cpu;
        std::string err;
        require(cpu.build(s.cfg, s.tris, s.areas, &err), "CPU navmesh build " + err, d);
        Buffers b(d);
        const auto& L = cpu.field().L;
        GpuNavGenBuffers gb{b.upload(GpuNavGeneration::geoWords(cpu.input())), b.make(L.total() * 4), b.make(16)};
        auto submitFn = [&](auto&& enc) { submit(d, enc); return true; };
        auto readFn = [&](std::array<uint32_t, 4>& out) { auto v = b.read<uint32_t>(gb.ctr, 4); for (int i = 0; i < 4; ++i) out[size_t(i)] = v[size_t(i)]; };
        uint32_t rb = 0;
        require(gpuNavGenerate(d, g, gb, cpu.config(), cpu.input(), cpu.lastWindows(), submitFn, readFn, &rb), "GPU navmesh generation", d);
        batches += rb;
        compareGenField(cpu.field(), b.read<uint32_t>(gb.hf, L.total()), "build radius " + std::to_string(radius), d);
        words += L.total();
        for (uint32_t c = 0; c < L.N(); ++c) spans += cpu.field().openCount(c);
        contours += cpu.contours().size();
        if (radius != 1) continue;
        // dynamic rebuilds in the CPU windows
        auto step = [&](const std::string& what) {
            require(cpu.update(&err), "CPU update " + what + " " + err, d);
            gb.geo = b.upload(GpuNavGeneration::geoWords(cpu.input()));
            require(gpuNavGenerate(d, g, gb, cpu.config(), cpu.input(), cpu.lastWindows(), submitFn, readFn), "GPU update " + what, d);
            compareGenField(cpu.field(), b.read<uint32_t>(gb.hf, L.total()), what, d);
            ++updates;
        };
        const uint32_t id = cpu.addObstacle({{genscene::q(78), genscene::q(-4), genscene::q(16)}, {genscene::q(100), genscene::q(12), genscene::q(56)}, kGenNullArea});
        step("obstacle");
        cpu.moveObstacle(id, {{genscene::q(30), genscene::q(-4), genscene::q(90)}, {genscene::q(44), genscene::q(12), genscene::q(120)}, 3});
        step("obstacle move");
        cpu.addObstacle({{genscene::q(100), genscene::q(-4), genscene::q(100)}, {genscene::q(110), genscene::q(12), genscene::q(110)}, kGenNullArea});
        step("second obstacle");
        cpu.setTriangles(s.withoutBuilding, {19, 19, 33, 41});
        step("geometry edit");
    }
    std::cout << "NAV GPU navmesh generation parity PASS (3 agent radii + " << updates << " tiled rebuilds, " << spans << " open spans, "
              << contours << " contours, " << words << " words, " << batches << " region batches)\n";
}
} // namespace aiverse::nav::test
