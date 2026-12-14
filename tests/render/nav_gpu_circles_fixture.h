#pragma once
#include "nav_gpu_graph_fixture.h"
#include "engine/nav/GpuCircleNavigation.h"
#include "tests/NumericCheck.h"

// Circles algorithm GPU twin: every table slot (tangent nodes with CORDIC angles, straight candidates, crossing
// angles, arcs) must equal buildCircleTables bit for bit; routes over the GPU tables equal CircleNavigation's
// findPath, and the GPU graph twin over the packed graph with off-mesh links gives the same route costs.
// Float numeric mode (Q16 kernel vs double CPU): positions and angles within 1e-3, integer costs (1/256 units)
// within 2 + 0.1%; table entries agree for at least 99% of slots, routes for at least 90% of the queries (a route
// can take another tangent where two are within rounding).
namespace aiverse::nav::test {

inline void runCircles(gfx::Device& d) {
    if (!GpuCircleNavigation::supported(d) || !GpuGraphSearch::supported(d)) { std::cout << "NAV GPU circles SKIP\n"; return; }
    GpuCircleNavigation g;
    require(g.initialize(d), "compile circles kernels", d);
    GpuGraphSearch gs;
    require(gs.initialize(d), "compile graph search kernels", d);
    Rng r(77);
    auto coord = [&] { return fromQ16(int64_t(r.next() % (48u << 16))); };
    uint64_t slots = 0, segs = 0, arcs = 0;
    uint32_t routes = 0, unreached = 0, linkSteps = 0, scenes = 0;
    ::aiverse::test::TwinTally tableTally, routeTally;
    auto costNear = [](uint32_t a, uint32_t b) { const int64_t e = std::llabs(int64_t(a) - int64_t(b)); return e <= 2 + int64_t(b) / 1000; };
    for (int sc = 0; sc < 8; ++sc) {
        std::vector<NavCircle> cs;
        const int n = sc == 7 ? 64 : 6 + int(r.next() % 24);
        for (int i = 0; i < n; ++i) cs.push_back({{coord(), coord()}, fromQ16(int64_t(16384 + r.next() % (3u << 16)))});
        std::vector<CircleLink> links;
        for (int k = 0; k < sc % 4 + 1; ++k) links.push_back({{coord(), coord()}, {coord(), coord()}, fromQ16(int64_t(r.next() % (6u << 16))), (k & 1) == 0, k != 2});
        CircleNavigation nav;
        CircleNavConfig cfg;
        cfg.agentRadius = Real::fromRatio(int64_t(sc % 3), 4);
        require(nav.build(cs, cfg, links), "circles build", d);
        ++scenes;
        for (int q = 0; q < 6; ++q) {
            const Vec2 a{coord(), coord()}, b{coord(), coord()};
            const CircleTables cpu = nav.tables({a, b});
            CircleTables gt;
            gt.n = cpu.n; gt.m = cpu.m; gt.circles = cpu.circles; gt.points = cpu.points;
            Buffers bf(d);
            const auto sz = GpuCircleNavigation::bytes(cpu);
            const GpuCircleBuffers gb{bf.upload(GpuCircleNavigation::inputWords(cpu)), bf.make(sz[0]), bf.make(sz[1]), bf.make(sz[2]), bf.make(sz[3])};
            submit(d, [&] { return g.encode(d, gb, GpuCircleNavigation::params(cpu, cfg)); });
            GpuCircleNavigation::readTables(gt, bf.read<std::array<uint32_t, 4>>(gb.nodes, size_t(cpu.nodeCount()) * 2), bf.read<uint32_t>(gb.seg, cpu.segCount()),
                                            bf.read<std::array<uint32_t, 4>>(gb.blk, size_t(cpu.n) * cpu.n), bf.read<uint32_t>(gb.arcs, size_t(cpu.nodeCount()) * 2));
            const std::string at = "scene " + std::to_string(sc) + " query " + std::to_string(q);
            if constexpr (!kDeterministicSimulation) {
                for (uint32_t s = 0; s < cpu.nodeCount(); ++s) {
                    tableTally.add(gt.valid[s] == cpu.valid[s] && gt.circle[s] == cpu.circle[s] && ::aiverse::test::vecNear(gt.pos[s], cpu.pos[s], 1e-3) &&
                                   ::aiverse::test::realNear(gt.angle[s], cpu.angle[s], 1e-3) && gt.arcNext[s] == cpu.arcNext[s] && costNear(gt.arcCost[s], cpu.arcCost[s]));
                    arcs += cpu.arcCost[s] != 0;
                }
                for (uint32_t s = 0; s < cpu.segCount(); ++s) { tableTally.add(costNear(gt.segCost[s], cpu.segCost[s])); segs += cpu.segCost[s] != 0; }
                for (size_t k = 0; k < cpu.blockValid.size(); ++k)
                    tableTally.add(gt.blockValid[k] == cpu.blockValid[k] && (!cpu.blockValid[k] || (::aiverse::test::realNear(gt.block[2 * k], cpu.block[2 * k], 1e-3) &&
                                                                                                     ::aiverse::test::realNear(gt.block[2 * k + 1], cpu.block[2 * k + 1], 1e-3))));
                slots += cpu.nodeCount();
                const CircleRoute want = nav.findPath(a, b), got = nav.route(gt);
                routeTally.add(got.reached == want.reached && costNear(got.cost, want.cost));
                for (const auto& st : want.steps) linkSteps += st.link != kCircleNone;
                if (want.reached) ++routes; else ++unreached;
                continue;
            }
            for (uint32_t s = 0; s < cpu.nodeCount(); ++s) {
                require(gt.valid[s] == cpu.valid[s] && gt.circle[s] == cpu.circle[s], at + " node slot " + std::to_string(s), d);
                require(gt.pos[s] == cpu.pos[s] && gt.angle[s] == cpu.angle[s], at + " node position/angle " + std::to_string(s), d);
                require(gt.arcNext[s] == cpu.arcNext[s] && gt.arcCost[s] == cpu.arcCost[s], at + " arc " + std::to_string(s), d);
                arcs += cpu.arcCost[s] != 0;
            }
            for (uint32_t s = 0; s < cpu.segCount(); ++s) { require(gt.segCost[s] == cpu.segCost[s], at + " straight candidate " + std::to_string(s), d); segs += cpu.segCost[s] != 0; }
            for (size_t k = 0; k < cpu.blockValid.size(); ++k)
                require(gt.blockValid[k] == cpu.blockValid[k] && (!cpu.blockValid[k] || (gt.block[2 * k] == cpu.block[2 * k] && gt.block[2 * k + 1] == cpu.block[2 * k + 1])), at + " block " + std::to_string(k), d);
            slots += cpu.nodeCount();
            // route over the GPU tables
            const CircleRoute want = nav.findPath(a, b), got = nav.route(gt);
            require(got.reached == want.reached && got.cost == want.cost && got.steps.size() == want.steps.size(), at + " route", d);
            for (size_t k = 0; k < want.steps.size(); ++k)
                require(got.steps[k].from == want.steps[k].from && got.steps[k].to == want.steps[k].to && got.steps[k].circle == want.steps[k].circle &&
                            got.steps[k].ccw == want.steps[k].ccw && got.steps[k].link == want.steps[k].link, at + " route step", d);
            for (const auto& st : want.steps) linkSteps += st.link != kCircleNone;
            // GPU graph twin over the packed graph with the links: cost field to the goal
            CircleGraph cg;
            cg.assemble(gt);
            const uint32_t s0 = cg.idOfSlot(gt.freeBase() + gt.m - 2), t0 = cg.idOfSlot(gt.freeBase() + gt.m - 1);
            if (s0 == kCircleNone || t0 == kCircleNone) { require(!want.reached, at + " blocked end", d); ++unreached; continue; }
            std::vector<GridLink> gl;
            for (uint32_t i = 0; i < links.size(); ++i) {
                const uint32_t la = cg.idOfSlot(gt.freeBase() + 2 * i), lb = cg.idOfSlot(gt.freeBase() + 2 * i + 1);
                if (la == kCircleNone || lb == kCircleNone || la == lb) continue;
                GridLink l; l.from = la; l.to = lb;
                l.cost = circle_detail::costOf(links[i].cost > Real{} ? links[i].cost : (links[i].to - links[i].from).length());
                l.bidirectional = links[i].bidirectional; l.enabled = links[i].enabled;
                gl.push_back(l);
            }
            const GridLinks L(uint32_t(cg.size()), gl);
            const auto pk = packGpuGraph(withLinks(cg, L), {t0});
            GpuGraphBuffers gg{bf.upload(pk.first), bf.upload(pk.edges), bf.upload(pk.goals), bf.make(cg.size() * 4), bf.make(cg.size() * 4), bf.make(16)};
            GpuGraphParams gp{};
            gp.info = {uint32_t(cg.size()), uint32_t(pk.edges.size()), uint32_t(pk.goals.size()), 0};
            submit(d, [&] { return gs.encodeInit(d, gg, gp); });
            uint32_t batches = 0;
            for (; batches < 4096; ++batches) {
                submit(d, [&] { return gs.encodeSweeps(d, gg, gp, 32); });
                if (bf.read<uint32_t>(gg.counter, 1)[0] == 0) break;
            }
            require(batches < 4096, at + " GPU graph search converged", d);
            const uint32_t v = bf.read<uint32_t>(gg.values, cg.size())[s0];
            require(want.reached ? v == want.cost : v == GraphFlow::kUnreachable, at + " GPU graph route cost", d);
            if (want.reached) ++routes; else ++unreached;
        }
    }
    if constexpr (!kDeterministicSimulation) {
        std::cout << "  circles float mode: table entries " << tableTally.differ << "/" << tableTally.compared << ", routes " << routeTally.differ
                  << "/" << routeTally.compared << " differ\n";
        require(tableTally.ok() && routeTally.ok(0.1), "circles twins within the float tolerance", d);
    }
    require(routes >= 24 && arcs > 0 && linkSteps > 0, "circles GPU coverage", d);
    gs.shutdown(d);
    g.shutdown(d);
    std::cout << "NAV GPU circles parity PASS (" << scenes << " scenes, " << slots << " node slots, " << segs << " clear segments, " << arcs
              << " free arcs bit-identical; " << routes << " routes equal on GPU tables and GPU graph field, " << linkSteps << " link steps, " << unreached
              << " unreachable)\n";
}

} // namespace aiverse::nav::test
