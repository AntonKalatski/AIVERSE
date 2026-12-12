#pragma once
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuSparseVolumeFlowField.h"
#include <cstdlib>

// Sparse 3D flow fields (NAV stage 3b): the GPU relaxation over the candidate bricks of a region must equal the CPU
// SparseVolumeFlowField (values and direction codes, with off-mesh links, corridors, radii, a field repaired by
// update(), and bricks of a 4096^3 volume) bit for bit.
namespace aiverse::nav::test {

inline void runSparseFlow(gfx::Device& d) {
    if (!GpuSparseVolumeFlowField::supported(d)) { std::cout << "NAV GPU sparse flow SKIP\n"; return; }
    GpuSparseVolumeFlowField gf;
    require(gf.initialize(d), "compile sparse flow kernels", d);
    size_t fields = 0, voxels = 0, reached = 0, linkCodes = 0;
    uint32_t maxSweeps = 0;
    // GPU field for (vol, goals, region, links) against the CPU field f.
    auto compare = [&](const SparseNavVolume& vol, const std::vector<NavVoxel>& goals, const SparseFlowRegion& region, const SparseFlowLinks& links,
                       const SparseVolumeFlowField& f, const std::string& at) {
        const auto slots = sparseFlowCandidateBricks(vol, goals, region);
        require(slots.has_value() && !slots->empty(), at + " candidate bricks", d);
        const auto words = gpuSparseFlowWords(vol, *slots, links);
        auto gl = gpuSparseFlowGoals(vol, *slots, goals);
        const GpuSparseFlowParams p = gpuSparseFlowParams(words, uint32_t(gl.size()));
        if (gl.empty()) gl.push_back(0);
        const uint32_t V = p.info[0];
        Buffers b(d);
        const auto wb = b.upload(words), gb = b.upload(gl), vb = b.make(size_t(V) * 4), cb = b.make(16), db = b.make(size_t(V) * 4);
        // AIVERSE_GPU_DUMP=1: progress, the state after init and per batch, the first mismatches (device runs)
        const bool dump = std::getenv("AIVERSE_GPU_DUMP") != nullptr;
        if (dump) std::cout << "DUMP " << at << " slots " << slots->size() << " voxels " << V << " edges " << p.info[1] << " goals " << p.info[2] << std::endl;
        submit(d, [&] { return gf.encodeInit(d, gb, vb, cb, p); });
        if (dump) {
            const auto iv = b.read<uint32_t>(vb, V);
            size_t zero = 0, inf = 0;
            for (uint32_t v : iv) { zero += v == 0; inf += v == kSparseFlowInfinity; }
            std::cout << "DUMP " << at << " init: " << zero << " zero, " << inf << " INF, " << (V - zero - inf) << " other" << std::endl;
        }
        uint32_t sweeps = 0;
        for (int batch = 0;; ++batch) {
            require(batch < 20000, at + " convergence", d);
            submit(d, [&] { return gf.encodeSweeps(d, wb, vb, cb, p, 8); });   // short submits (mobile)
            sweeps += 8;
            const uint32_t improved = b.read<uint32_t>(cb, 1)[0];
            if (dump && batch < 64) std::cout << "DUMP " << at << " batch " << batch << " improvements " << improved << std::endl;
            if (improved == 0) break;
        }
        submit(d, [&] { return gf.encodeDirections(d, wb, vb, db, p); });
        const auto gv = b.read<uint32_t>(vb, V), gd = b.read<uint32_t>(db, V);
        if (dump) {
            int shown = 0;
            for (uint32_t s = 0; s < slots->size() && shown < 12; ++s)
                for (uint32_t l = 0; l < kNavBrickVoxels && shown < 12; ++l) {
                    const NavVoxel v = navVoxelOf((*slots)[s], l);
                    const uint32_t i = s * kNavBrickVoxels + l;
                    const bool solid = vol.solid(v);
                    const uint32_t wantV = solid ? kSparseFlowInfinity : f.value(v), wantD = solid ? kSparseFlowNone : f.direction(v);
                    if (gv[i] == wantV && gd[i] == wantD) continue;
                    ++shown;
                    std::cout << "DUMP " << at << " voxel " << i << " (" << v[0] << ',' << v[1] << ',' << v[2] << ") value cpu " << wantV << " gpu " << gv[i]
                              << " dir cpu " << wantD << " gpu " << gd[i] << std::endl;
                }
        }
        for (uint32_t s = 0; s < slots->size(); ++s)
            for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
                const NavVoxel v = navVoxelOf((*slots)[s], l);
                const uint32_t i = s * kNavBrickVoxels + l;
                const bool solid = vol.solid(v);
                const uint32_t wantV = solid ? kSparseFlowInfinity : f.value(v), wantD = solid ? kSparseFlowNone : f.direction(v);
                require(gv[i] == wantV, at + " value voxel " + std::to_string(i), d);
                require(gd[i] == wantD, at + " direction voxel " + std::to_string(i), d);
                reached += wantV != kSparseFlowInfinity;
                linkCodes += wantD != kSparseFlowNone && wantD >= kSparseFlowLink;
            }
        voxels += V;
        maxSweeps = std::max(maxSweeps, sweeps);
        ++fields;
    };
    for (uint32_t sc = 0; sc < 5; ++sc) {
        Rng r(9300 + sc);
        VolumeGrid g;
        g.nx = 13 + int32_t(sc * 5); g.ny = 9 + int32_t(sc * 2); g.nz = 11 + int32_t(sc * 3);
        g.cell = Fixed::fromRatio(5, 4);
        g.origin = {Fixed::fromInt(int64_t(sc)), Fixed::fromRatio(-3, 2), Fixed{}};
        g.blocked.assign(size_t(g.nx) * g.ny * g.nz, 0);
        for (auto& c : g.blocked) c = r.next() % 100 < 18;
        for (int32_t z = 0; z < g.nz; ++z) for (int32_t y = 0; y < g.ny; ++y) if (r.next() % 10) g.blocked[g.index(g.nx / 2, y, z)] = 1;
        auto open = [&] {
            for (;;) { NavVoxel v{int32_t(r.next() % uint32_t(g.nx)), int32_t(r.next() % uint32_t(g.ny)), int32_t(r.next() % uint32_t(g.nz))}; if (!g.solid(v[0], v[1], v[2])) return v; }
        };
        std::vector<NavVoxel> goals;
        for (uint32_t k = 0; k <= sc % 3; ++k) goals.push_back(open());
        std::vector<NavVoxel> lv;
        std::vector<GridLink> ls;
        if (sc % 2 == 1 || sc == 4) {
            while (lv.size() < 10) { const NavVoxel v = open(); if (std::find(lv.begin(), lv.end(), v) == lv.end()) lv.push_back(v); }
            for (uint32_t k = 0; k < 5; ++k) {
                GridLink l; l.from = 2 * k; l.to = 2 * k + 1; l.cost = 12 + r.next() % 50; l.bidirectional = k % 2 == 0; l.enabled = k != 2;
                ls.push_back(l);
            }
        }
        GridLinks links(uint32_t(lv.size()), ls);
        const SparseFlowLinks sl{lv, links.empty() ? nullptr : &links};
        SparseNavVolume vol = sparseNavFromGrid(g);
        for (int rv = 0; rv < 3; ++rv) {
            SparseFlowRegion region;
            if (rv == 0) region.brickRadius = 16;   // covers the scene
            else if (rv == 1) region.brickRadius = 1;
            else { region.useCorridor = true; const NavVoxel route[] = {open(), goals[0]}; region.corridor = sparseFlowCorridor(route, 0); }
            SparseVolumeFlowField f;
            const std::string at = "sparse flow scene " + std::to_string(sc) + " region " + std::to_string(rv);
            require(f.build(vol, goals, region, sl), at + " cpu build", d);
            compare(vol, goals, region, sl, f, at);
            if (rv == 0) {
                // change two bricks and switch a link, repair on the CPU, compare with a GPU field of the new volume
                std::vector<NavVoxel> changed{{0, 0, 0}, {int32_t((g.nx - 1) / 8), 0, int32_t((g.nz - 1) / 8)}};
                for (const auto& k : changed)
                    for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
                        const NavVoxel v = navVoxelOf(k, l);
                        if (g.inside(v[0], v[1], v[2])) g.blocked[g.index(v[0], v[1], v[2])] = r.next() % 100 < 40;
                    }
                std::vector<uint32_t> switched;
                if (sl.links) { links.setEnabled(1, !links.link(1).enabled); switched.push_back(1); }
                vol = sparseNavFromGrid(g);
                require(f.update(vol, changed, switched), at + " cpu update", d);
                compare(vol, goals, region, sl, f, at + " updated");
            }
        }
    }
    // a 4096^3 open volume with obstacle bricks (radius region) and a rock tunnel (no region needed on the CPU)
    {
        SparseNavVolume vol;
        vol.lo = {0, 0, 0}; vol.hi = {4096, 4096, 4096};
        std::array<uint32_t, kNavBrickMaskWords> wall{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if ((l & 7u) == 2u && ((l >> 3) & 7u) != 5u) wall[l >> 5] |= 1u << (l & 31u);
        for (int32_t k = 255; k <= 257; ++k) sparse_nav_detail::appendBrick(vol, {k, 300, 300}, wall);
        const std::vector<NavVoxel> goals{{2060, 2403, 2404}};
        SparseFlowRegion region; region.brickRadius = 2;
        SparseVolumeFlowField f;
        require(f.build(vol, goals, region), "4096^3 open cpu build", d);
        compare(vol, goals, region, {}, f, "4096^3 open");
    }
    {
        SparseNavVolume vol;
        vol.lo = {0, 0, 0}; vol.hi = {4096, 4096, 4096}; vol.backgroundSolid = true;
        std::array<uint32_t, kNavBrickMaskWords> freeM{}, pillar{};
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) if ((l & 7u) == 4u && ((l >> 3) & 7u) < 6u) pillar[l >> 5] |= 1u << (l & 31u);
        for (int32_t x = 400; x < 424; ++x) sparse_nav_detail::appendBrick(vol, {x, 100, 100}, x % 8 == 3 ? pillar : freeM);
        const std::vector<NavVoxel> goals{{3390, 803, 805}};
        const std::vector<NavVoxel> lv{{3201, 801, 801}, {3300, 806, 806}};
        GridLinks links(2, {GridLink{0, 1, 40}});
        const SparseFlowLinks sl{lv, &links};
        SparseFlowRegion corridor;
        corridor.useCorridor = true;
        const NavVoxel route[] = {{3200, 800, 800}, {3391, 800, 800}};
        corridor.corridor = sparseFlowCorridor(route, 1);
        SparseVolumeFlowField f;
        require(f.build(vol, goals, corridor, sl), "rock tunnel cpu build", d);
        require(f.brickCount() == 24, "rock tunnel bricks", d);
        compare(vol, goals, corridor, sl, f, "4096^3 rock tunnel");
    }
    require(reached > 0 && linkCodes > 0, "sparse flow coverage", d);
    std::cout << "NAV GPU sparse flow parity PASS (" << fields << " fields, " << voxels << " voxels, " << reached << " reached, " << linkCodes
              << " link codes, up to " << maxSweeps << " sweeps; bit-identical)\n";
    gf.shutdown(d);
}

} // namespace aiverse::nav::test
