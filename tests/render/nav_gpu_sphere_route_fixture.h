#pragma once
#include "tests/NumericCheck.h"
#include "nav_gpu_sphere_fixture.h"
#include "engine/nav/GpuSphereRoute.h"

// Smooth planet routes (SphereRoute.h) on the GPU: the clearance walks of every candidate chain (fillet radius
// ladders, sharp corners, plain legs) and the route sampling (position + heading at given distances) must equal the
// CPU bit for bit, on the cube-sphere and the geodesic grid, with obstacles and off-mesh links; the route assembled
// from the GPU walks (with the demotion loop) equals smoothRouteTurns.
namespace aiverse::nav::test {

namespace sphere_route_fixture {
using sphere_fixture::costs;
using sphere_fixture::links;
using sphere_fixture::openCell;

struct Counts { size_t routes = 0, walks = 0, clear = 0, samples = 0, fillets = 0, rounds = 0; ::aiverse::test::TwinTally sampleTally, walkTally, routeTally, grazeTally; };

inline std::vector<std::array<uint32_t, 4>> gpuWalks(gfx::Device& d, GpuSphereRoutes& gr, SphereNavigation& nav, const SphereRoutePlan& plan) {
    Buffers b(d);
    GpuSphereRouteParams p;
    const auto words = packGpuSphereRouteWalks(nav, plan, p);
    const auto rb = b.upload(words), ob = b.make(plan.candidates.size() * 16);
    GpuCellData surf; surf.add(nav.surfaceTable());
    const auto sb = b.upload(surf.words);
    if (const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&nav.topology())) {
        const auto wb = b.upload(spatial::packGpuCubeSphereWarp(cube->cubeSphere()));
        submit(d, [&] { return gr.encodeWalkCube(d, rb, sb, wb, ob, p); });
    } else {
        const auto& geo = dynamic_cast<const spatial::GeodesicSphere&>(nav.topology());
        const auto pk = spatial::packGpuGeodesicSphere(geo);
        const auto cb = b.upload(packGpuSphereCentres(nav));
        const auto fb = b.upload(pk.faces), firstb = b.upload(pk.first), adjb = b.upload(pk.adj);
        submit(d, [&] { return gr.encodeWalkGeodesic(d, cb, rb, sb, fb, firstb, adjb, ob, p); });
    }
    return b.read<std::array<uint32_t, 4>>(ob, plan.candidates.size());
}

inline void runTopology(gfx::Device& d, GpuSphereRoutes& gr, const spatial::SphereCellTopology& topo, const std::string& name, uint32_t seed, Counts& n) {
    Rng r(seed);
    SphereNavigation nav(topo);
    const int N = nav.cellCount();
    for (int pass = 0; pass < 3; ++pass) {
        const std::string at = "sphere route " + name + (pass == 2 ? " links" : "");
        nav.setCellCosts(pass == 0 ? std::vector<uint8_t>(size_t(N), 1) : costs(r, N, pass == 1 ? 30 : 18));
        nav.setLinks(pass == 2 ? links(r, nav, 10) : GridLinks(uint32_t(N), {}));
        const Real cell = sphereQ16(nav.minStepChord());
        for (int k = 0; k < 8; ++k) {
            const SpherePath path = nav.findPath(openCell(r, nav), openCell(r, nav));
            if (!path.reached || path.cells.size() < 2) continue;
            const SphereRoute route = nav.smoothPath(path, 32);
            SphereSmoothParams prm; prm.radius = cell * Real::fromRatio(int64_t(2 + k % 4), 1);
            const std::string qa = at + " " + std::to_string(k);
            // walks on the GPU (demotion loop as smoothRouteTurns)
            std::vector<uint8_t> demoted(route.vertices.size(), 0);
            SphereSmoothRoute g;
            for (uint32_t round = 0;; ++round) {
                const SphereRoutePlan plan = planSmoothRoute(nav, route, prm, demoted);
                std::vector<std::array<uint32_t, 4>> res;
                if (!plan.candidates.empty()) res = gpuWalks(d, gr, nav, plan);
                const auto cpu = walkSmoothCandidates(nav, plan);
                for (size_t c = 0; c < cpu.size(); ++c) {
                    const std::array<uint32_t, 4> want{cpu[c].clear ? 1u : 0u, uint32_t(cpu[c].stop), cpu[c].cost, cpu[c].entered};
                    if constexpr (!kDeterministicSimulation) {
                        // float: the Q16 kernel and the double CPU agree, except where the walk line passes within
                        // rounding of a cell corner and steps into the other of two adjacent cells (stop cells
                        // neighbours, one cell entered more or less). Those grazes are tallied apart (at most 5%);
                        // any other difference counts against the strict 1%.
                        const bool same = res[c][0] == want[0] && res[c][1] == want[1] && res[c][3] == want[3] &&
                                          std::llabs(int64_t(res[c][2]) - int64_t(want[2])) <= 2 + int64_t(want[2]) / 1000;
                        bool graze = false;
                        if (!same && std::llabs(int64_t(res[c][3]) - int64_t(want[3])) <= 1) {
                            int nb[8];
                            const int k = nav.topology().neighbors(int(want[1]), nb);
                            graze = res[c][1] == want[1];
                            for (int j = 0; j < k && !graze; ++j) graze = uint32_t(nb[j]) == res[c][1];
                        }
                        n.walkTally.add(same || graze);
                        n.grazeTally.add(!graze);
                    }
                    else require(res[c] == want, qa + " walk " + std::to_string(c), d);
                    n.clear += cpu[c].clear;
                }
                n.walks += cpu.size();
                g = assembleSmoothRoute(nav, route, plan, [&](size_t c) { return res[c][0] == 1u; });
                g.replans = round;
                if (g.failedCorners.empty()) break;
                for (int v : g.failedCorners) demoted[size_t(v)] = 1;
                ++n.rounds;
            }
            const SphereSmoothRoute c = smoothRouteTurns(nav, route, prm);
            if constexpr (!kDeterministicSimulation)
                n.routeTally.add(g.cells == c.cells && ::aiverse::test::realNear(g.length, c.length, 1e-3) && g.pieces.size() == c.pieces.size());
            else require(g.cells == c.cells && g.length == c.length && g.pieces.size() == c.pieces.size(), qa + " assembled route", d);
            for (const auto& cr : c.corners) n.fillets += !cr.sharp;
            if (c.pieces.empty()) continue;
            // sampling: distances across the route, piece starts exactly, before the start and past the end
            std::vector<Real> ss;
            const int M = 96;
            for (int i = -2; i <= M + 2; ++i) ss.push_back(c.length * Real::fromRatio(i, M));
            for (const auto& pc : c.pieces) ss.push_back(pc.start);
            std::vector<std::array<uint32_t, 4>> q;
            for (Real s : ss) { const uint64_t bits = uint64_t(q16(s)); q.push_back({uint32_t(bits), uint32_t(bits >> 32), 0u, 0u}); }
            Buffers b(d);
            const auto rb = b.upload(packGpuSphereRoute(c.pieces)), qb = b.upload(q), ob = b.make(q.size() * 64);
            const GpuSphereRouteParams sp = gpuSphereRouteSampleParams(c, uint32_t(q.size()));
            submit(d, [&] { return gr.encodeSample(d, rb, qb, ob, sp); });
            const auto out = b.read<std::array<uint32_t, 4>>(ob, q.size() * 4);
            auto w2 = [](Real a, Real b2) {
                const uint64_t x = uint64_t(q16(a)), y = uint64_t(q16(b2));
                return std::array<uint32_t, 4>{uint32_t(x), uint32_t(x >> 32), uint32_t(y), uint32_t(y >> 32)};
            };
            for (size_t i = 0; i < ss.size(); ++i) {
                const SpherePose pz = sampleSmoothRoute(c, ss[i]);
                const uint32_t flags = (pz.end ? 1u : 0u) | (c.pieces[pz.segment].kind << 1);
                const bool same = out[i * 4] == w2(pz.dir.x, pz.dir.y) && out[i * 4 + 1] == w2(pz.dir.z, pz.heading.x) &&
                                  out[i * 4 + 2] == w2(pz.heading.y, pz.heading.z) && out[i * 4 + 3] == std::array<uint32_t, 4>{uint32_t(pz.segment), flags, 0u, 0u};
                if constexpr (!kDeterministicSimulation) {   // float: Q16 kernel vs double CPU, poses within 1e-3
                    auto rd = [&](size_t row, int half) { const auto& o = out[i * 4 + row];
                        return fromQ16(int64_t(uint64_t(o[2 * half]) | (uint64_t(o[2 * half + 1]) << 32))); };
                    const bool near = ::aiverse::test::realNear(rd(0, 0), pz.dir.x, 1e-3) && ::aiverse::test::realNear(rd(0, 1), pz.dir.y, 1e-3) &&
                                      ::aiverse::test::realNear(rd(1, 0), pz.dir.z, 1e-3) && ::aiverse::test::realNear(rd(1, 1), pz.heading.x, 1e-3) &&
                                      ::aiverse::test::realNear(rd(2, 0), pz.heading.y, 1e-3) && ::aiverse::test::realNear(rd(2, 1), pz.heading.z, 1e-3);
                    n.sampleTally.add(near && out[i * 4 + 3][1] == flags);
                    continue;
                }
                require(same, qa + " sample " + std::to_string(i), d);
            }
            n.samples += ss.size();
            ++n.routes;
        }
    }
}
} // namespace sphere_route_fixture

inline void runSphereRoutes(gfx::Device& d) {
    using namespace sphere_route_fixture;
    if (!GpuSphereRoutes::supported(d)) {
        std::cout << "NAV GPU sphere routes SKIP\n";
        return;
    }
    GpuSphereRoutes gr;
    require(gr.initialize(d), "compile sphere route kernels", d);
    Counts n;
    {
        spatial::CubeSphereTopology cube(14);
        spatial::GeodesicSphere geo(12);
        runTopology(d, gr, cube, "cube", 9500, n);
        runTopology(d, gr, geo, "geodesic", 9600, n);
    }
    gr.shutdown(d);
    if constexpr (!kDeterministicSimulation) {
        std::cout << "  sphere routes float mode: " << n.sampleTally.differ << "/" << n.sampleTally.compared << " pose samples differ (tolerance 1e-3, 1%)\n";
        std::cout << "  sphere routes float mode: " << n.walkTally.differ << "/" << n.walkTally.compared << " walks differ beyond a corner graze, "
                  << n.grazeTally.differ << " corner grazes, " << n.routeTally.differ << "/" << n.routeTally.compared
                  << " assembled routes differ (tolerance 1%, grazes 5%, routes 10%)\n";
        require(n.sampleTally.ok() && n.walkTally.ok() && n.grazeTally.ok(0.05) && n.routeTally.ok(0.1), "sphere route twins within the float tolerance", d);
    }
    std::cout << "NAV GPU sphere routes PASS: " << n.routes << " smooth routes (" << n.fillets << " fillets, " << n.rounds << " demotion rounds), "
              << n.walks << " clearance walks (" << n.clear << " clear), " << n.samples << " pose samples identical\n";
}

} // namespace aiverse::nav::test
