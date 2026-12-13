#pragma once
// SHATTER D3/D4: GPU twins of the area damage kernel, load paths (engine/destruction/Load.h) and the debris
// integrator (engine/destruction/Debris.h) vs the CPU references, bit for bit.
#include "engine/destruction/GpuDestructionDebris.h"
#include "engine/destruction/GpuDestructionLoad.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace aiverse::computegpu::test {
inline void destructionRequire(bool ok, const char* why, const gfx::Device& d) {
    if (!ok) throw std::runtime_error(std::string(why) + ": " + d.lastError());
}
inline gfx::BufferHandle destructionBuffer(gfx::Device& d, std::size_t size, const void* data = nullptr) {
    gfx::BufferDesc bd{};
    bd.type = gfx::BufferType::Storage;
    bd.size = std::max<std::size_t>(size, 64);
    bd.data = data;
    auto h = d.createBuffer(bd);
    destructionRequire(h.valid(), "allocate destruction buffer", d);
    return h;
}
inline void runDestructionArea(gfx::Device& d, destruction::GpuDestructionLoad& k, std::uint32_t n, std::uint32_t requests,
                               std::uint32_t seed) {
    using namespace destruction;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<AreaChunk> chunks(n);
    for (auto& c : chunks) {
        const int x = int(next() % 40000) - 20000, y = int(next() % 4000), z = int(next() % 40000) - 20000;
        c.lo = {x, y, z, int(next() % 3 == 0 ? next() % 5000 : 0)};
        c.hi = {x + int(next() % 2000), y + int(next() % 2000), z + int(next() % 2000), next() % 10 == 0 ? 0 : 1};
    }
    if (n > 2) {  // extremes: the far corner of the largest radius, and a chunk at the +-2^30 limit
        chunks[0].lo = {32767, 32767, 32767, 0};
        chunks[0].hi = {40000, 40000, 40000, 1};
        chunks[1].lo = {-kMaxQuantized, -kMaxQuantized, -kMaxQuantized, 0};
        chunks[1].hi = {kMaxQuantized, kMaxQuantized, kMaxQuantized, 1};
    }
    std::vector<AreaRequest> reqs(requests);
    for (auto& r : reqs) {
        r.centre = {int(next() % 40000) - 20000, int(next() % 4000), int(next() % 40000) - 20000, int(1 + next() % kMaxAreaRadius)};
        r.amount = {1 + next() % kMaxAreaAmount, 0, 0, 0};
    }
    if (requests) reqs[0].centre = {0, 0, 0, int(kMaxAreaRadius)};
    const auto expected = areaDamageReference(chunks, reqs);
    d.beginFrame(8, 8);
    GpuAreaDamageBuffers b{destructionBuffer(d, chunks.size() * sizeof(AreaChunk), chunks.data()),
                           destructionBuffer(d, reqs.size() * sizeof(AreaRequest), reqs.empty() ? nullptr : reqs.data()),
                           destructionBuffer(d, std::size_t(n) * 4)};
    auto aliased = b;
    aliased.hits = b.chunks;
    destructionRequire(!k.areaDamage(d, aliased, n, requests), "reject aliased area buffers", d);
    destructionRequire(k.areaDamage(d, b, n, requests), "encode area damage", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<std::uint32_t> got(n);
    destructionRequire(d.readBuffer(b.hits, got.data(), got.size() * 4), "read area hits", d);
    for (std::size_t i = 0; i < n; ++i)
        if (got[i] != expected[i]) {
            std::cerr << "area damage mismatch chunk=" << i << " gpu=" << got[i] << " cpu=" << expected[i] << '\n';
            break;
        }
    destructionRequire(got == expected, "GPU area damage equals CPU reference bit for bit", d);
    for (auto h : {b.chunks, b.requests, b.hits}) d.destroyBuffer(h);
}
inline destruction::LoadGraph destructionGraph(std::uint32_t n, std::uint32_t degree, std::uint32_t anchors, std::uint32_t seed) {
    destruction::LoadGraph g;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<std::vector<std::uint32_t>> adj(n);
    for (std::uint32_t i = 1; i < n; ++i) {  // a mostly local lattice-like graph with a few long links
        for (std::uint32_t e = 0; e < degree; ++e) {
            const std::uint32_t span = next() % 16 == 0 ? n : 8;
            const std::uint32_t j = (i + n - 1 - next() % std::min(span, i)) % n;
            if (j == i || next() % 7 == 0) continue;
            adj[i].push_back(j);
            adj[j].push_back(i);
        }
    }
    g.offsets.push_back(0);
    for (std::uint32_t i = 0; i < n; ++i) {
        auto& v = adj[i];
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        g.adjacency.insert(g.adjacency.end(), v.begin(), v.end());
        g.offsets.push_back(std::uint32_t(g.adjacency.size()));
        g.mass.push_back(next() % (destruction::kMaxChunkMass + 1));
        g.anchor.push_back(i < anchors || next() % 97 == 0 ? 1u : 0u);
    }
    return g;
}
inline void runDestructionLoad(gfx::Device& d, destruction::GpuDestructionLoad& k, const destruction::LoadGraph& g, bool exactDepth) {
    using namespace destruction;
    destructionRequire(validLoadGraph(g), "valid test graph", d);
    const auto expected = loadPathsReference(g);
    const std::uint32_t n = g.size();
    std::vector<std::uint32_t> massAnchor(n), graph(g.offsets);
    for (std::uint32_t i = 0; i < n; ++i) massAnchor[i] = g.mass[i] | (g.anchor[i] << 31);
    graph.insert(graph.end(), g.adjacency.begin(), g.adjacency.end());
    const std::uint32_t zero = 0;
    d.beginFrame(8, 8);
    GpuLoadBuffers b{destructionBuffer(d, std::size_t(n) * 4, massAnchor.data()), destructionBuffer(d, graph.size() * 4, graph.data()),
                     destructionBuffer(d, std::size_t(n) * 4), destructionBuffer(d, std::size_t(n) * 4),
                     destructionBuffer(d, std::size_t(n) * 4), destructionBuffer(d, 4, &zero)};
    const std::uint32_t depth = exactDepth ? expected.depth : n;  // any upper bound gives the same result
    destructionRequire(!k.loadPaths(d, b, n, std::uint32_t(g.adjacency.size()), n + 1), "reject depth above count", d);
    destructionRequire(k.loadPaths(d, b, n, std::uint32_t(g.adjacency.size()), depth), "encode load paths", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<std::uint32_t> level(n), parent(n), load(n), counter(1);
    destructionRequire(d.readBuffer(b.level, level.data(), n * 4) && d.readBuffer(b.parent, parent.data(), n * 4) &&
                           d.readBuffer(b.load, load.data(), n * 4) && d.readBuffer(b.counter, counter.data(), 4),
                       "read load paths", d);
    std::uint32_t supported = 0;
    for (std::uint32_t i = 0; i < n; ++i) supported += expected.level[i] != kNone && expected.level[i] > 0;
    for (std::uint32_t i = 0; i < n; ++i)
        if (level[i] != expected.level[i] || parent[i] != expected.parent[i] || load[i] != expected.load[i]) {
            std::cerr << "load paths mismatch n=" << n << " chunk=" << i << " gpu=" << level[i] << "/" << parent[i] << "/"
                      << load[i] << " cpu=" << expected.level[i] << "/" << expected.parent[i] << "/" << expected.load[i] << '\n';
            break;
        }
    destructionRequire(level == expected.level && parent == expected.parent && load == expected.load,
                       "GPU load paths equal CPU reference bit for bit", d);
    destructionRequire(counter[0] == supported, "BFS counter counts every supported non-anchor chunk", d);
    for (auto h : {b.massAnchor, b.graph, b.level, b.parent, b.load, b.counter}) d.destroyBuffer(h);
}
inline void runDestructionDebris(gfx::Device& d, destruction::GpuDestructionDebris& k, std::uint32_t n, std::uint32_t ticks,
                                 std::uint32_t seed) {
    using namespace destruction;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<DebrisState> bodies(n);
    for (auto& b : bodies) {
        b.half = {int(1 + next() % 2000), int(1 + next() % 2000), int(1 + next() % 2000), 0};
        b.pos = {int(next() % 400000) - 200000, int(next() % 20000) - 2000, int(next() % 400000) - 200000,
                 next() % 9 == 0 ? kDebrisResting : 0};
        b.sub = {int(next() % 256), int(next() % 256), int(next() % 256), int(next() % 50)};
        b.vel = {int(next() % 200000) - 100000, int(next() % 200000) - 100000, int(next() % 200000) - 100000, 0};
    }
    if (n > 3) {  // extremes: full speed, near the +-2^30 limit, already expired
        bodies[0].vel = {kMaxDebrisSpeed, -kMaxDebrisSpeed, kMaxDebrisSpeed, 0};
        bodies[1].pos = {(1 << 30) - 3000, 0, -(1 << 30) + 3000, 0};
        bodies[1].vel = {4000000, 0, -4000000, 0};
        bodies[2].pos[3] = kDebrisExpired;
    }
    DebrisParams p;
    p.motion = {int(65536 * 98 / 10 / 3600), int(next() % 2000) - 1000, int(next() % 256), int(next() % 257)};
    p.limits = {1500, int(30 + next() % 200), int(n), 0};
    destructionRequire(validDebrisParams(p), "valid debris params", d);
    for (auto& b : bodies) destructionRequire(validDebrisState(b), "valid debris state", d);
    auto expected = bodies;
    for (std::uint32_t t = 0; t < ticks; ++t) debrisStepReference(expected, p);
    d.beginFrame(8, 8);
    const auto buf = destructionBuffer(d, bodies.size() * sizeof(DebrisState), bodies.data());
    auto bad = p;
    bad.motion[2] = 256;
    destructionRequire(!k.step(d, buf, bad), "reject invalid debris params", d);
    destructionRequire(k.step(d, buf, p, ticks), "encode debris steps", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<DebrisState> got(n);
    destructionRequire(d.readBuffer(buf, got.data(), got.size() * sizeof(DebrisState)), "read debris bodies", d);
    std::size_t resting = 0, expired = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::memcmp(&got[i], &expected[i], sizeof(DebrisState)) != 0) {
            std::cerr << "debris mismatch body=" << i << " gpu pos=" << got[i].pos[0] << "," << got[i].pos[1] << ","
                      << got[i].pos[2] << " flags=" << got[i].pos[3] << " cpu pos=" << expected[i].pos[0] << ","
                      << expected[i].pos[1] << "," << expected[i].pos[2] << " flags=" << expected[i].pos[3] << '\n';
            break;
        }
        resting += (expected[i].pos[3] & kDebrisResting) != 0;
        expired += (expected[i].pos[3] & kDebrisExpired) != 0;
    }
    destructionRequire(std::memcmp(got.data(), expected.data(), got.size() * sizeof(DebrisState)) == 0,
                       "GPU debris integrator equals CPU reference bit for bit", d);
    destructionRequire(n < 64 || (resting > 0 && expired > 0), "debris run covers resting and expired bodies", d);
    d.destroyBuffer(buf);
}
inline void runDestruction(gfx::Device& d) {
    destruction::GpuDestructionLoad k;
    if (!destruction::GpuDestructionLoad::supported(d)) {
        std::cout << "SHATTER GPU destruction load SKIP (unsupported)\n";
        return;
    }
    destructionRequire(k.initialize(d), "compile destruction kernels", d);
    runDestructionArea(d, k, 1, 1, 3);
    runDestructionArea(d, k, 300, 0, 5);
    runDestructionArea(d, k, 4096, 64, 7);
    runDestructionArea(d, k, 10000, 17, 11);
    runDestructionLoad(d, k, destructionGraph(1, 0, 1, 1), true);
    runDestructionLoad(d, k, destructionGraph(64, 2, 1, 3), false);
    runDestructionLoad(d, k, destructionGraph(1000, 3, 4, 5), true);
    runDestructionLoad(d, k, destructionGraph(4096, 3, 16, 9), true);
    runDestructionLoad(d, k, destructionGraph(500, 1, 0, 13), true);  // anchors only from the random 1/97 draw
    k.shutdown(d);
    destruction::GpuDestructionDebris debris;
    if (!destruction::GpuDestructionDebris::supported(d)) {
        std::cout << "SHATTER GPU debris SKIP (unsupported)\n";
        return;
    }
    destructionRequire(debris.initialize(d), "compile debris kernel", d);
    runDestructionDebris(d, debris, 1, 1, 17);
    runDestructionDebris(d, debris, 100, 60, 19);
    runDestructionDebris(d, debris, 4096, 240, 23);
    debris.shutdown(d);
    std::cout << "SHATTER GPU destruction twins parity PASS (area damage, load paths, debris integrator: bit-exact)\n";
}
}  // namespace aiverse::computegpu::test
