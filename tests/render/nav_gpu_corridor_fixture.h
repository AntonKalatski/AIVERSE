#pragma once
#include "nav_gpu_grid_fixture.h"
#include "engine/nav/GpuNavCorridor.h"
#include "tests/libraries/nav_generation_scenes.h"
#include "tests/NumericCheck.h"

// NAV stage 2c GPU twins: raycast / moveAlongSurface (with visited rectangles and portals), smoothing and
// steering must equal Mesh::raycast, Mesh::moveAlongSurface, smoothPath and steerAgents bit for bit.
// Float numeric mode: the Q16 kernels against the double CPU; values within 1e-3, discrete outcomes (rectangle,
// reached, visited list, point count) equal for at least 99% of the queries (tests/NumericCheck.h TwinTally).
namespace aiverse::nav::test {

inline void runCorridor(gfx::Device& d) {
    if (!GpuNavCorridor::supported(d)) { std::cout << "NAV GPU corridor SKIP\n"; return; }
    GpuNavCorridor g;
    require(g.initialize(d), "compile corridor kernels", d);
    auto s = genscene::courtyard(9, 1);
    NavMeshBuilder b;
    std::string err;
    require(b.build(s.cfg, s.tris, s.areas, &err), "navmesh build " + err, d);
    const Mesh& m = b.mesh();
    uint32_t pbase = 0;
    const auto meshWords = gpuCorridorMesh(m, pbase);
    Rng r(21);
    auto rp = [&] { return genscene::q(int32_t(r.next() % 161)); };
    // --- rays and moves ---
    struct Q { uint32_t start; Vec2 from, to; };
    std::vector<Q> qs;
    while (qs.size() < 1500) {
        const Vec3 a{rp(), Real{}, rp()};
        auto st = m.locate(a, Real::fromInt(1));
        if (!st) continue;
        qs.push_back({*st, a.xz(), {rp(), rp()}});
    }
    const uint32_t cap = 64;
    std::vector<std::array<uint32_t, 4>> qw;
    for (size_t i = 0; i < qs.size(); ++i) {
        qw.push_back({qs[i].start, 1, cap, uint32_t(i) * cap * 2});
        qw.push_back(gpuVec2(qs[i].from)); qw.push_back(gpuVec2(qs[i].to));
    }
    Buffers bf(d);
    const auto mb = bf.upload(meshWords), qb = bf.upload(qw), rb = bf.make(qs.size() * 48), vb = bf.make(qs.size() * cap * 8);
    GpuCorridorParams p;
    p.info = {uint32_t(qs.size()), pbase, 256, 0};
    submit(d, [&] { return g.encodeRays(d, mb, qb, rb, vb, p); });
    const auto res = bf.read<std::array<uint32_t, 4>>(rb, qs.size() * 3);
    const auto vis = bf.read<uint32_t>(vb, qs.size() * cap * 2);
    uint32_t reached = 0, steps = 0;
    ::aiverse::test::TwinTally rays, smooths, steers;
    for (size_t i = 0; i < qs.size(); ++i) {
        std::vector<uint32_t> cv, cvia;
        const auto h = m.raycast(qs[i].start, qs[i].from, qs[i].to, &cv, &cvia);
        Vec2 moved;
        m.moveAlongSurface(qs[i].start, qs[i].from, qs[i].to, moved);
        const auto& r0 = res[3 * i];
        const std::string at = "ray " + std::to_string(i);
        if constexpr (!kDeterministicSimulation) {
            bool same = r0[0] == (h.reached ? 1u : 0u) && r0[1] == h.rect && r0[2] == cv.size() && (r0[3] & 0xff) == h.side &&
                        ::aiverse::test::realNear(fromQ16(int64_t(uint64_t(res[3 * i + 1][0]) | (uint64_t(res[3 * i + 1][1]) << 32))), h.t, 1e-3) &&
                        ::aiverse::test::vecNear(gpuVec2Read(res[3 * i + 2]), moved, 1e-3);
            for (size_t k = 0; same && k < cv.size(); ++k) same = vis[i * cap * 2 + 2 * k] == cv[k] && vis[i * cap * 2 + 2 * k + 1] == cvia[k];
            rays.add(same);
            reached += h.reached;
            steps += uint32_t(cv.size());
            continue;
        }
        require(r0[0] == (h.reached ? 1u : 0u) && r0[1] == h.rect && r0[2] == cv.size() && (r0[3] & 0xff) == h.side && !(r0[3] >> 8), at + " head", d);
        require(int64_t(uint64_t(res[3 * i + 1][0]) | (uint64_t(res[3 * i + 1][1]) << 32)) == q16(h.t), at + " t", d);
        require(gpuVec2Read(res[3 * i + 2]) == moved, at + " moved point", d);
        for (size_t k = 0; k < cv.size(); ++k)
            require(vis[i * cap * 2 + 2 * k] == cv[k] && vis[i * cap * 2 + 2 * k + 1] == cvia[k], at + " visited", d);
        reached += h.reached;
        steps += uint32_t(cv.size());
    }
    // --- smoothing: polylines of reachable segments ---
    std::vector<std::vector<Vec2>> paths;
    std::vector<uint32_t> starts;
    while (paths.size() < 200) {
        const Vec3 a{rp(), Real{}, rp()};
        auto st = m.locate(a, Real::fromInt(1));
        if (!st) continue;
        std::vector<Vec2> pts{a.xz()};
        uint32_t rect = *st;
        for (int k = 0; k < 6; ++k) {
            const Vec2 nxt{rp(), rp()};
            const auto h = m.raycast(rect, pts.back(), nxt);
            if (!h.reached) continue;
            pts.push_back(nxt);
            rect = h.rect;
        }
        if (pts.size() < 3) continue;
        paths.push_back(pts);
        starts.push_back(*st);
    }
    const uint32_t iters = 3, pcap = 8 * 8;
    std::vector<std::array<uint32_t, 4>> pw, points;
    for (size_t i = 0; i < paths.size(); ++i) {
        pw.push_back({starts[i], uint32_t(points.size()), uint32_t(paths[i].size()), uint32_t(i) * pcap * 2});
        for (auto v : paths[i]) points.push_back(gpuVec2(v));
    }
    const uint32_t pointBase = uint32_t(pw.size());
    pw.insert(pw.end(), points.begin(), points.end());
    const auto pb = bf.upload(pw), ob = bf.make(paths.size() * pcap * 2 * 16), sb = bf.make(paths.size() * 16);
    GpuCorridorParams sp;
    sp.info = {uint32_t(paths.size()), pbase, 256, iters};
    sp.more = {pointBase, pcap, 0, 0};
    submit(d, [&] { return g.encodeSmooth(d, mb, pb, ob, sb, sp); });
    const auto outPts = bf.read<std::array<uint32_t, 4>>(ob, paths.size() * pcap * 2);
    const auto outHead = bf.read<uint32_t>(sb, paths.size() * 4);
    uint32_t smoothed = 0;
    for (size_t i = 0; i < paths.size(); ++i) {
        const auto cpu = smoothPath(m, starts[i], paths[i], iters);
        const std::string at = "smooth " + std::to_string(i);
        if constexpr (!kDeterministicSimulation) {
            bool same = outHead[4 * i + 3] == 0 && outHead[4 * i] == cpu.size();
            const size_t base = i * pcap * 2 + outHead[4 * i + 1] * pcap;
            for (size_t k = 0; same && k < cpu.size(); ++k) same = ::aiverse::test::vecNear(gpuVec2Read(outPts[base + k]), cpu[k], 1e-3);
            smooths.add(same);
            smoothed += uint32_t(cpu.size());
            continue;
        }
        require(outHead[4 * i + 3] == 0 && outHead[4 * i] == cpu.size(), at + " count", d);
        const size_t base = i * pcap * 2 + outHead[4 * i + 1] * pcap;
        for (size_t k = 0; k < cpu.size(); ++k) require(gpuVec2Read(outPts[base + k]) == cpu[k], at + " point", d);
        smoothed += uint32_t(cpu.size());
    }
    // --- steering: 256 agents, neighbours within 3 units, 8 ticks fed back ---
    std::vector<SteerAgent> ag(256);
    for (auto& a : ag) {
        a.pos = {rp() / Real::fromInt(4), rp() / Real::fromInt(4)};
        a.vel = {fromQ16(int32_t(r.next() % 40000) - 20000), fromQ16(int32_t(r.next() % 40000) - 20000)};
        a.corners = r.next() % 3;
        a.corner[0] = {rp() / Real::fromInt(4), rp() / Real::fromInt(4)};
        a.corner[1] = {rp() / Real::fromInt(4), rp() / Real::fromInt(4)};
        a.lastIsEnd = r.next() % 2;
        a.p.maxSpeed = Real::fromRatio(1 + r.next() % 8, 4);
        a.p.maxAccel = Real::fromRatio(1 + r.next() % 8, 2);
        a.p.slowRadius = Real::fromRatio(r.next() % 9, 2);
        a.p.separationDist = Real::fromRatio(r.next() % 7, 2);
        a.p.separationWeight = Real::fromRatio(r.next() % 5, 2);
    }
    const Real dt = Real::fromRatio(1, 10);
    uint64_t pairs = 0;
    for (int tick = 0; tick < 8; ++tick) {
        std::vector<uint32_t> first{0}, list;
        for (size_t i = 0; i < ag.size(); ++i) {
            for (size_t j = 0; j < ag.size(); ++j)
                if (j != i && (ag[j].pos - ag[i].pos).lengthSq() < Real::fromInt(9)) list.push_back(uint32_t(j));
            first.push_back(uint32_t(list.size()));
        }
        pairs += list.size();
        std::vector<std::array<uint32_t, 4>> aw;
        for (const auto& a : ag) gpuSteerAgent(a, aw);
        std::vector<uint32_t> nb = first;
        const uint32_t nbBase = uint32_t(nb.size());
        nb.insert(nb.end(), list.begin(), list.end());
        Buffers tb(d);
        const auto ab = tb.upload(aw), nbb = tb.upload(nb), outb = tb.make(ag.size() * 32);
        const auto stp = GpuNavCorridor::steerParams(uint32_t(ag.size()), nbBase, dt);
        submit(d, [&] { return g.encodeSteer(d, ab, nbb, outb, stp); });
        const auto out = tb.read<std::array<uint32_t, 4>>(outb, ag.size() * 2);
        steerAgents(ag, first, list, dt);
        for (size_t i = 0; i < ag.size(); ++i) {
            if constexpr (!kDeterministicSimulation) {
                steers.add(::aiverse::test::vecNear(gpuVec2Read(out[2 * i]), ag[i].pos, 1e-3) && ::aiverse::test::vecNear(gpuVec2Read(out[2 * i + 1]), ag[i].vel, 1e-3));
                continue;
            }
            require(gpuVec2Read(out[2 * i]) == ag[i].pos && gpuVec2Read(out[2 * i + 1]) == ag[i].vel, "steer agent " + std::to_string(i) +  " tick " + std::to_string(tick), d);
        }
    }
    if constexpr (!kDeterministicSimulation) {
        std::cout << "  corridor float mode: rays " << rays.differ << "/" << rays.compared << ", smoothing " << smooths.differ << "/"
                  << smooths.compared << ", steering " << steers.differ << "/" << steers.compared << " differ (tolerance 1e-3, 1%)\n";
        require(rays.ok() && smooths.ok() && steers.ok(), "corridor twins within the float tolerance", d);
    }
    std::cout << "NAV GPU corridor parity PASS (" << qs.size() << " rays/moves, " << reached << " reached, " << steps << " visited rectangles; "
              << paths.size() << " smoothed paths, " << smoothed << " points; 256 agents x 8 steering ticks, " << pairs << " neighbour pairs)\n";
}
} // namespace aiverse::nav::test
