#pragma once
#include "tests/NumericCheck.h"
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuVolumeNavigation.h"

// Volume navigation GPU twins: the 26-neighbour A* (with and without off-mesh links, full and partial) and the
// quarter-cell line test must equal findVolumePath and volumeLineClear bit for bit.
namespace aiverse::nav::test {

inline void runVolume(gfx::Device& d) {
    if (!GpuVolumeNavigation::supported(d)) { std::cout << "NAV GPU volume SKIP\n"; return; }
    GpuVolumeNavigation gv;
    require(gv.initialize(d), "compile volume kernels", d);
    ::aiverse::test::TwinTally lineTally;
    size_t searches = 0, partial = 0, linkSteps = 0, lines = 0, clear = 0;
    for (uint32_t sc = 0; sc < 4; ++sc) {
        Rng r(8100 + sc);
        VolumeGrid g;
        g.nx = 14 + int32_t(sc * 3); g.ny = 8 + int32_t(sc); g.nz = 12 + int32_t(sc * 2);
        g.cell = sc % 2 ? Real::fromRatio(3, 2) : Real::fromInt(2);
        g.origin = {Real::fromRatio(-int64_t(sc) * 7, 3), Real::fromInt(int64_t(sc)), Real::fromRatio(5, 4)};
        g.blocked.assign(size_t(g.nx) * g.ny * g.nz, 0);
        for (auto& c : g.blocked) c = r.next() % 5 == 0;
        const uint32_t N = uint32_t(g.blocked.size());
        auto openCell = [&] { for (;;) { const uint32_t c = r.next() % N; if (!g.blocked[c]) return c; } };
        std::vector<GridLink> ls;
        if (sc) for (uint32_t k = 0; k < 3 + sc; ++k) {
            GridLink l; l.from = openCell(); do l.to = openCell(); while (l.to == l.from);
            l.cost = 20 + r.next() % 60; l.bidirectional = k % 2 == 0; l.enabled = k % 4 != 3;
            ls.push_back(l);
        }
        const GridLinks links(N, ls);
        const GridLinks* L = links.empty() ? nullptr : &links;
        // queries: cell centres, some with a small budget (partial paths)
        struct Q { uint32_t s, t, maxE; };
        std::vector<Q> qs;
        for (int k = 0; k < 40; ++k) qs.push_back({openCell(), openCell(), k % 5 == 2 ? 15u + r.next() % 40 : 200000u});
        const uint32_t E = uint32_t(links.edgeCount()), stride = gpuVolumeScratchStride(N, E), heapCap = 27 * N + 16 * E + 64, pathCap = N + 1;
        std::vector<std::array<uint32_t, 4>> qw;
        for (const auto& q : qs) qw.push_back({q.s, q.t, q.maxE, 0});
        Buffers b(d);
        const auto vb = b.upload(gpuVolumeWords(g, L)), qb = b.upload(qw);
        const auto sb = b.make(size_t(stride) * qs.size() * 4), hb = b.make(size_t(heapCap) * qs.size() * 16);
        const auto rb = b.make(qs.size() * 16), pb = b.make(size_t(pathCap) * qs.size() * 4);
        const GpuVolumeParams p = gpuVolumeParams(g, uint32_t(qs.size()), L ? uint32_t(links.linkCount()) : 0u, stride, heapCap, pathCap);
        submit(d, [&] { return gv.encodeSearch(d, vb, qb, sb, hb, rb, pb, p); });
        const auto res = b.read<std::array<uint32_t, 4>>(rb, qs.size());
        const auto path = b.read<uint32_t>(pb, size_t(pathCap) * qs.size());
        std::vector<std::pair<Vec3, Vec3>> segs;
        for (size_t i = 0; i < qs.size(); ++i) {
            const Vec3 a = volumeCenter(g, volumeCellAt(g, qs[i].s)), t = volumeCenter(g, volumeCellAt(g, qs[i].t));
            const auto c = findVolumePath(g, a, t, qs[i].maxE, true, L);
            const std::string at = "volume scene " + std::to_string(sc) + " query " + std::to_string(i);
            require(c.has_value(), at + " cpu", d);
            require(!(res[i][3] & 6u), at + " overflow", d);
            require(res[i][0] == (c->partial ? 0u : 1u) && res[i][1] == c->expanded && res[i][2] == c->cells.size(), at + " found / expanded / length", d);
            for (size_t k = 0; k < c->cells.size(); ++k) {
                const uint32_t want = c->cells[k] | (L && c->viaLink[k] ? kGpuVolumeViaLink : 0u);
                require(path[i * pathCap + k] == want, at + " cell " + std::to_string(k), d);
                linkSteps += L && c->viaLink[k];
            }
            // smoothing tests: from the start to every raw cell centre, and random segments
            for (size_t k = 1; k < c->cells.size(); k += 3) segs.push_back({a, volumeCenter(g, volumeCellAt(g, c->cells[k]))});
            ++searches; partial += c->partial;
        }
        auto rp = [&](int span) { return fromQ16(int64_t(r.next() % uint32_t(span * 65536)) - int64_t(span) * 8192); };
        for (int k = 0; k < 300; ++k) segs.push_back({{rp(40), rp(20), rp(40)}, {rp(40), rp(20), rp(40)}});
        std::vector<std::array<uint32_t, 4>> sw;
        for (auto& [a, e] : segs) {
            auto w = [](Real f) { const uint64_t x = uint64_t(q16(f)); return std::array<uint32_t, 2>{uint32_t(x), uint32_t(x >> 32)}; };
            const auto ax = w(a.x), ay = w(a.y), az = w(a.z), ex = w(e.x), ey = w(e.y), ez = w(e.z);
            sw.push_back({ax[0], ax[1], ay[0], ay[1]}); sw.push_back({az[0], az[1], 0, 0});
            sw.push_back({ex[0], ex[1], ey[0], ey[1]}); sw.push_back({ez[0], ez[1], 0, 0});
        }
        const auto segb = b.upload(sw), ob = b.make(segs.size() * 4);
        GpuVolumeParams lp = p; lp.info[0] = uint32_t(segs.size());
        submit(d, [&] { return gv.encodeLines(d, vb, segb, ob, lp); });
        const auto lo = b.read<uint32_t>(ob, segs.size());
        for (size_t k = 0; k < segs.size(); ++k) {
            const bool want = volumeLineClear(g, segs[k].first, segs[k].second);
            if constexpr (!kDeterministicSimulation) {   // float: a segment grazing a solid cell may flip
                lineTally.add(lo[k] == (want ? 1u : 0u));
                clear += want;
                continue;
            }
            require(lo[k] == (want ? 1u : 0u), "volume line " + std::to_string(sc) + "/" + std::to_string(k), d);
            clear += want;
        }
        lines += segs.size();
    }
    if constexpr (!kDeterministicSimulation) {
        std::cout << "  volume float mode: " << lineTally.differ << "/" << lineTally.compared << " line tests differ (tolerance 1%)\n";
        require(lineTally.ok(), "volume line twin within the float tolerance", d);
    }
    require(partial > 0 && linkSteps > 0 && clear > 0 && clear < lines, "volume coverage", d);
    std::cout << "NAV GPU volume parity PASS (" << searches << " 26-neighbour searches, " << partial << " partial, " << linkSteps
              << " link steps; " << lines << " line tests, " << clear << " clear)\n";
    gv.shutdown(d);
}

} // namespace aiverse::nav::test
