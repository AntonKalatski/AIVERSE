#pragma once
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuSparseVolumeAnyAngle.h"
#include <algorithm>
#include <cstdlib>

// Sparse volume any-angle GPU twins (NAV stage 3c): the brick-skipping and plain line walks and Theta* / Lazy Theta*
// (with and without off-mesh links, full and partial) must equal sparseLineWalk and sparseAnyAngleSearch bit for
// bit, on free and solid backgrounds, negative coordinates and a 4096^3 sparse volume.
namespace aiverse::nav::test {

namespace sparse_any_fixture {
// Dense occupancy with brick structure (free / solid / mixed 8^3 bricks), as a sparse volume at offset `lo`,
// stored over a free background (every brick classified) or a solid one (only bricks holding a free voxel).
inline SparseNavVolume randomSparse(Rng& r, NavVoxel lo, NavVoxel size, bool solidBackground, uint32_t density) {
    spatial::SparseBrickVolume<uint8_t> b;
    const NavVoxel hi{lo[0] + size[0], lo[1] + size[1], lo[2] + size[2]};
    const NavVoxel b0 = navBrickOf(lo), b1 = navBrickOf({hi[0] - 1, hi[1] - 1, hi[2] - 1});
    for (int32_t bx = b0[0]; bx <= b1[0]; ++bx) for (int32_t by = b0[1]; by <= b1[1]; ++by) for (int32_t bz = b0[2]; bz <= b1[2]; ++bz) {
        const uint32_t k = r.next() % 100;
        const int type = k < 50 ? 0 : k < 62 ? 1 : 2;
        if (solidBackground && type == 1) continue;
        if (!solidBackground && type == 0) continue;
        for (uint32_t l = 0; l < kNavBrickVoxels; ++l) {
            const NavVoxel v = navVoxelOf({bx, by, bz}, l);
            b.set({v[0], v[1], v[2]}, uint8_t(type == 1 ? 1 : type == 2 ? (r.next() % 100 < density) : 0));
        }
    }
    return *sparseNavFromBricks(b, [](uint8_t x) { return x != 0; }, solidBackground, lo, hi);
}
inline NavVoxel anyVoxel(Rng& r, const SparseNavVolume& v) {
    return {v.lo[0] + int32_t(r.next() % uint32_t(v.hi[0] - v.lo[0])), v.lo[1] + int32_t(r.next() % uint32_t(v.hi[1] - v.lo[1])),
            v.lo[2] + int32_t(r.next() % uint32_t(v.hi[2] - v.lo[2]))};
}
inline NavVoxel freeVoxel(Rng& r, const SparseNavVolume& v) { for (;;) { const auto p = anyVoxel(r, v); if (!v.solid(p)) return p; } }
inline std::array<uint32_t, 4> vox4(NavVoxel p, uint32_t w) { return {uint32_t(p[0]), uint32_t(p[1]), uint32_t(p[2]), w}; }

inline constexpr uint32_t kSparseAnyPops = 128;
struct Counts { size_t resumes = 0, lines = 0, clear = 0, jumps = 0, searches = 0, reached = 0, partial = 0, linkSteps = 0, lazy = 0; };

inline void checkLines(gfx::Device& d, GpuSparseVolumeAnyAngle& gk, Buffers& b, gfx::BufferHandle vb, const SparseNavVolume& v,
                       const std::vector<std::pair<NavVoxel, NavVoxel>>& segs, const std::string& at, Counts& n) {
    std::vector<std::array<uint32_t, 4>> sw;
    for (size_t k = 0; k < segs.size(); ++k) { sw.push_back(vox4(segs[k].first, uint32_t(k % 2))); sw.push_back(vox4(segs[k].second, 0)); }
    const auto sb = b.upload(sw), ob = b.make(segs.size() * 16);
    GpuSparseAnyParams p;
    p.info[0] = uint32_t(segs.size());
    if (std::getenv("AIVERSE_GPU_DUMP")) std::cout << "DUMP " << at << " lines " << segs.size() << std::endl;
    submit(d, [&] { return gk.encodeLines(d, vb, sb, ob, p); });
    const auto out = b.read<std::array<uint32_t, 4>>(ob, segs.size());
    for (size_t k = 0; k < segs.size(); ++k) {
        const auto c = sparseLineWalk(v, segs[k].first, segs[k].second, k % 2 == 1);
        const std::array<uint32_t, 4> want{c.clear ? 1u : 0u, c.crossings, c.steps, c.skips};
        require(out[k] == want, at + " line " + std::to_string(k), d);
        n.clear += c.clear; n.jumps += c.skips;
    }
    n.lines += segs.size();
}

struct Query { NavVoxel s, t; uint32_t maxE; SparseAnyAngleMode mode; };
inline void checkSearches(gfx::Device& d, GpuSparseVolumeAnyAngle& gk, const SparseNavVolume& v, const SparseVolumeLinks* L,
                          const std::vector<Query>& qs, uint32_t table, uint32_t heapCap, uint32_t pathCap, const std::string& at, Counts& n) {
    for (auto mode : {SparseAnyAngleMode::ThetaStar, SparseAnyAngleMode::LazyThetaStar}) {
        std::vector<Query> sel;
        for (const auto& q : qs) if (q.mode == mode) sel.push_back(q);
        if (sel.empty()) continue;
        Buffers b(d);
        uint32_t lb = 0;
        const auto vb = b.upload(gpuSparseAnyWords(v, L, &lb));
        // short submissions (mobile): 4 searches per submit
        std::vector<std::array<uint32_t, 4>> res(sel.size());
        std::vector<uint32_t> path(size_t(pathCap) * sel.size() * 2);
        for (size_t c0 = 0; c0 < sel.size(); c0 += 4) {
            const size_t m = std::min<size_t>(4, sel.size() - c0);
            std::vector<std::array<uint32_t, 4>> qw;
            for (size_t i = c0; i < c0 + m; ++i) { qw.push_back(vox4(sel[i].s, sel[i].maxE)); qw.push_back(vox4(sel[i].t, 0)); }
            GpuSparseAnyParams p = gpuSparseAnyParams(uint32_t(m), mode, table, heapCap, pathCap, lb, L);
            p.step = {kSparseAnyPops, 1, 0, 0};   // resumable: a bounded number of heap pops per submission (mobile)
            const auto qb = b.upload(qw), sb = b.make(size_t(p.extra[3]) * m * 4), hb = b.make(size_t(heapCap) * m * 16);
            const auto rb = b.make(m * 16), pb = b.make(size_t(pathCap) * m * 8);
            if (std::getenv("AIVERSE_GPU_DUMP")) std::cout << "DUMP " << at << " searches " << c0 << "+" << m << std::endl;
            submit(d, [&] { return gk.encodeSearch(d, vb, qb, sb, hb, rb, pb, p); });
            auto r = b.read<std::array<uint32_t, 4>>(rb, m);
            p.step[1] = 0;
            for (uint32_t rounds = 0; std::any_of(r.begin(), r.end(), [](const auto& x) { return (x[0] & kGpuSparsePending) != 0; }); ++rounds) {
                require(rounds < 100000, at + " resumable search rounds", d);
                submit(d, [&] { return gk.encodeSearch(d, vb, qb, sb, hb, rb, pb, p); });
                r = b.read<std::array<uint32_t, 4>>(rb, m);
                ++n.resumes;
            }
            const auto pp = b.read<uint32_t>(pb, size_t(pathCap) * m * 2);
            std::copy(r.begin(), r.end(), res.begin() + std::ptrdiff_t(c0));
            std::copy(pp.begin(), pp.end(), path.begin() + std::ptrdiff_t(size_t(pathCap) * c0 * 2));
        }
        for (size_t i = 0; i < sel.size(); ++i) {
            SparseAnyAngleOptions o;
            o.mode = mode; o.maxExpanded = sel[i].maxE; o.links = L;
            const auto c = sparseAnyAngleSearch(v, sel[i].s, sel[i].t, o);
            const std::string w = at + (mode == SparseAnyAngleMode::ThetaStar ? " theta " : " lazy ") + std::to_string(i);
            require(!(res[i][0] & (kGpuSparseHeapOverflow | kGpuSparsePathOverflow | kGpuSparseTableFull)), w + " overflow", d);
            const uint32_t status = c.vertices.empty() ? kGpuSparseInvalid : (c.reached ? kGpuSparseReached : kGpuSparsePartial);
            require(res[i][0] == status && res[i][1] == c.expanded && res[i][2] == c.vertices.size() && (c.vertices.empty() || res[i][3] == c.cost),
                    w + " status / expanded / length / cost (gpu " + std::to_string(res[i][0]) + " " + std::to_string(res[i][1]) + " " +
                        std::to_string(res[i][2]) + " " + std::to_string(res[i][3]) + ", cpu " + std::to_string(c.expanded) + " " +
                        std::to_string(c.vertices.size()) + " " + std::to_string(c.cost) + ")",
                    d);
            for (size_t k = 0; k < c.vertices.size(); ++k) {
                const uint64_t key = sparseVoxelKey(v, c.vertices[k]);
                const bool via = L && c.viaLink[k];
                const size_t at2 = 2 * (i * pathCap + k);
                require(path[at2] == uint32_t(key) && path[at2 + 1] == (uint32_t(key >> 32) | (via ? kGpuSparseViaLink : 0u)), w + " vertex " + std::to_string(k), d);
                n.linkSteps += via;
            }
            ++n.searches; n.reached += c.reached; n.partial += c.partial; n.lazy += mode == SparseAnyAngleMode::LazyThetaStar;
        }
    }
}
} // namespace sparse_any_fixture

inline void runSparseAnyAngle(gfx::Device& d) {
    using namespace sparse_any_fixture;
    if (!GpuSparseVolumeAnyAngle::supported(d)) { std::cout << "NAV GPU sparse any-angle SKIP\n"; return; }
    GpuSparseVolumeAnyAngle gk;
    require(gk.initialize(d), "compile sparse any-angle kernels", d);
    Counts n;
    for (uint32_t sc = 0; sc < 4; ++sc) {
        Rng r(9300 + sc);
        const NavVoxel lo = sc % 2 ? NavVoxel{-37, 5, -100} : NavVoxel{0, 0, 0};
        const NavVoxel size{18 + int32_t(sc * 3), 10 + int32_t(sc), 14 + int32_t(sc * 2)};
        const SparseNavVolume v = randomSparse(r, lo, size, sc >= 2, 12 + 4 * sc);
        const uint32_t N = uint32_t(size[0] * size[1] * size[2]);
        // links in scenes 1..3
        std::vector<NavVoxel> ends;
        std::vector<GridLink> ls;
        if (sc) for (uint32_t k = 0; k < 3 + sc; ++k) {
            const NavVoxel a = freeVoxel(r, v), c = freeVoxel(r, v);
            if (a == c || std::find(ends.begin(), ends.end(), a) != ends.end() || std::find(ends.begin(), ends.end(), c) != ends.end()) continue;
            GridLink l; l.from = uint32_t(ends.size()); ends.push_back(a); l.to = uint32_t(ends.size()); ends.push_back(c);
            l.cost = 20 + r.next() % 60; l.bidirectional = k % 2 == 0; l.enabled = k % 4 != 3;
            ls.push_back(l);
        }
        const SparseVolumeLinks links = makeSparseVolumeLinks(v, ends, ls);
        const SparseVolumeLinks* L = links.empty() ? nullptr : &links;
        std::vector<Query> qs;
        for (int k = 0; k < 48; ++k)
            qs.push_back({k % 7 == 6 ? anyVoxel(r, v) : freeVoxel(r, v), freeVoxel(r, v), k % 5 == 2 ? 10u + r.next() % 40 : 1u << 20,
                          k % 2 ? SparseAnyAngleMode::LazyThetaStar : SparseAnyAngleMode::ThetaStar});
        const std::string at = "sparse any-angle scene " + std::to_string(sc);
        checkSearches(d, gk, v, L, qs, 2 * N + 64, 16 * N + 64, N + 1, at, n);
        // lines: random segments, both walks
        Buffers b(d);
        const auto vb = b.upload(gpuSparseAnyWords(v, nullptr));
        std::vector<std::pair<NavVoxel, NavVoxel>> segs;
        for (int k = 0; k < 600; ++k) segs.push_back({k % 3 ? freeVoxel(r, v) : anyVoxel(r, v), anyVoxel(r, v)});
        checkLines(d, gk, b, vb, v, segs, at, n);
    }
    {
        // 4096^3 bounds, free background, a slab with a gap and a few mixed bricks: long lines and short searches
        Rng r(9399);
        spatial::SparseBrickVolume<uint8_t> sb;
        for (int y = 0; y < 64; ++y) for (int z = 0; z < 64; ++z) if (y >= 40 || z >= 40) for (int x = 2048; x < 2056; ++x) sb.set({x, 1000 + y, 1000 + z}, 1);
        for (int k = 0; k < 6; ++k) for (int i = 0; i < 512; i += 3) sb.set({2000 + 8 * k + (i & 7), 1040 + ((i >> 3) & 7), 1030 + (i >> 6)}, 1);
        const auto v = *sparseNavFromBricks(sb, [](uint8_t x) { return x != 0; }, false, {0, 0, 0}, {4096, 4096, 4096});
        Buffers b(d);
        const auto vb = b.upload(gpuSparseAnyWords(v, nullptr));
        std::vector<std::pair<NavVoxel, NavVoxel>> segs;
        for (int k = 0; k < 64; ++k) {
            const NavVoxel a{int32_t(r.next() % 4096), int32_t(r.next() % 4096), int32_t(r.next() % 4096)};
            const NavVoxel c{1980 + int32_t(r.next() % 120), 990 + int32_t(r.next() % 80), 990 + int32_t(r.next() % 80)};
            segs.push_back(k % 4 == 0 ? std::pair{a, NavVoxel{int32_t(r.next() % 4096), int32_t(r.next() % 4096), int32_t(r.next() % 4096)}} : std::pair{a, c});
        }
        checkLines(d, gk, b, vb, v, segs, "sparse any-angle 4096^3", n);
        std::vector<Query> qs;
        for (int k = 0; k < 8; ++k)
            qs.push_back({{2040 - int32_t(r.next() % 8), 1045 + int32_t(r.next() % 15), 1010 + int32_t(r.next() % 20)},
                          {2064 + int32_t(r.next() % 8), 1045 + int32_t(r.next() % 15), 1010 + int32_t(r.next() % 20)}, k % 4 == 3 ? 40u : 1u << 20,
                          k % 2 ? SparseAnyAngleMode::LazyThetaStar : SparseAnyAngleMode::ThetaStar});
        checkSearches(d, gk, v, nullptr, qs, 1u << 16, 1u << 19, 4096, "sparse any-angle 4096^3", n);
    }
    require(n.partial > 0 && n.reached > 0 && n.linkSteps > 0 && n.jumps > 0 && n.clear > 0 && n.clear < n.lines && n.lazy > 0,
            "sparse any-angle coverage", d);
    std::cout << "NAV GPU sparse any-angle parity PASS (" << n.searches << " Theta* / Lazy Theta* searches, " << n.reached << " reached, " << n.partial
              << " partial, " << n.linkSteps << " link steps; " << n.lines << " line walks, " << n.clear << " clear, " << n.jumps << " brick jumps; " << n.resumes << " resumed submissions)\n";
    gk.shutdown(d);
}

} // namespace aiverse::nav::test
