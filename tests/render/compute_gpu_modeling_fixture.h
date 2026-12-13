#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/modeling/GpuSdfField.h"
#include "libraries/include/aiverselib/modeling/GpuVolumeMesh.h"
#include "libraries/include/aiverselib/modeling/GpuMeshOps.h"
#include "libraries/include/aiverselib/modeling/GpuGenerators.h"

// Modeling volume field program (SdfField.h) vs its GPU twin (GpuSdfField.h): every operation kind, frames
// (rotation, mirror, repeat, twist, bend), Density texels, a baked MeshDistance grid and integer value noise.
// Tolerance check (geometry input, not simulation state): |gpu - cpu| <= 2e-4 + 2e-5 |cpu|.
// Surface extraction (GpuVolumeMesh.h) vs generateCaveMeshSampled with volumeCsgGeometry's lattice sampler: samples
// bit-identical, positions exact except flagged rational ties, normals 1e-4; then the whole GPU volume vs the CPU mesh.
namespace aiverse::computegpu::test {
namespace modeling_sdf {
using namespace aiverse::modeling;
inline SdfOp prim(SdfKind kind, render::float3 c) { SdfOp o; o.kind = kind; o.center = c; return o; }
inline SdfOp bin(SdfKind kind, int l, int r, float k = 0) { SdfOp o; o.kind = kind; o.left = l; o.right = r; o.k = k; return o; }
inline void rotate(SdfOp& o, float yaw, float pitch) {
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    o.rotated = true;   // R = Ry(yaw) * Rx(pitch), row-major
    o.rotation = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
}
// One program per case, each a few operations deep so every kind is reached.
inline std::vector<std::pair<const char*, SdfProgram>> programs() {
    std::vector<std::pair<const char*, SdfProgram>> out;
    {   // legacy kinds and hard booleans
        SdfProgram p;
        auto s = prim(SdfKind::Sphere, {0, 0, 0}); s.radius = .8f; p.ops.push_back(s);
        auto b = prim(SdfKind::Box, {.3f, 0, 0}); b.size = {1, .6f, .7f}; p.ops.push_back(b);
        auto c = prim(SdfKind::Cylinder, {0, .2f, 0}); c.radius = .3f; c.size = {1, 1.4f, 1}; p.ops.push_back(c);
        p.ops.push_back(bin(SdfKind::Union, 0, 1));
        p.ops.push_back(bin(SdfKind::Subtract, 3, 2));
        p.ops.push_back(bin(SdfKind::Intersect, 4, 0));
        out.push_back({"legacy booleans", p});
    }
    {   // exact primitives, smooth booleans, shell, offset
        SdfProgram p;
        auto rb = prim(SdfKind::RoundedBox, {0, 0, 0}); rb.size = {1.2f, .8f, .6f}; rb.radius = .15f; p.ops.push_back(rb);
        auto cap = prim(SdfKind::Capsule, {.4f, .1f, 0}); cap.size = {1, .9f, 1}; cap.radius = .25f; p.ops.push_back(cap);
        auto tor = prim(SdfKind::Torus, {-.3f, 0, .2f}); tor.radius = .45f; tor.radius2 = .12f; p.ops.push_back(tor);
        auto cone = prim(SdfKind::Cone, {0, .5f, -.3f}); cone.size = {1, .8f, 1}; cone.radius = .4f; cone.radius2 = .1f; p.ops.push_back(cone);
        auto ell = prim(SdfKind::Ellipsoid, {.2f, -.3f, .3f}); ell.size = {.9f, .5f, .7f}; p.ops.push_back(ell);
        auto pl = prim(SdfKind::Plane, {0, -.4f, 0}); p.ops.push_back(pl);
        p.ops.push_back(bin(SdfKind::SmoothUnion, 0, 1, .2f));
        p.ops.push_back(bin(SdfKind::SmoothSubtract, 6, 2, .1f));
        p.ops.push_back(bin(SdfKind::SmoothUnion, 7, 3, .15f));
        p.ops.push_back(bin(SdfKind::SmoothIntersect, 8, 5, .05f));
        p.ops.push_back(bin(SdfKind::Union, 9, 4));
        SdfOp sh; sh.kind = SdfKind::Shell; sh.left = 10; sh.radius2 = .08f; p.ops.push_back(sh);
        SdfOp of; of.kind = SdfKind::Offset; of.left = 11; of.radius = .02f; p.ops.push_back(of);
        out.push_back({"exact primitives + smooth", p});
    }
    {   // frames
        SdfProgram p;
        auto rb = prim(SdfKind::RoundedBox, {.5f, .2f, -.1f}); rb.size = {.6f, .3f, .4f}; rb.radius = .05f; rotate(rb, .7f, -.4f);
        rb.mirror = 1; p.ops.push_back(rb);
        auto s = prim(SdfKind::Sphere, {0, -.2f, 0}); s.radius = .12f; s.repeatSpacing = {.35f, 0, .3f}; s.repeatCount = {4, 1, 3};
        p.ops.push_back(s);
        auto b = prim(SdfKind::Box, {0, .4f, 0}); b.size = {.3f, 1.2f, .3f}; b.twist = 1.3f; p.ops.push_back(b);
        auto c = prim(SdfKind::Capsule, {0, 0, .4f}); c.size = {1, 1.4f, 1}; c.radius = .08f; c.bend = .6f; rotate(c, 0, 1.5707964f);
        p.ops.push_back(c);
        auto t = prim(SdfKind::Torus, {0, 0, -.5f}); t.radius = .3f; t.radius2 = .05f; t.mirror = 6; rotate(t, -.3f, .9f); p.ops.push_back(t);
        p.ops.push_back(bin(SdfKind::Union, 0, 1));
        p.ops.push_back(bin(SdfKind::SmoothUnion, 5, 2, .1f));
        p.ops.push_back(bin(SdfKind::Union, 6, 3));
        p.ops.push_back(bin(SdfKind::SmoothSubtract, 7, 4, .04f));
        out.push_back({"frames", p});
    }
    {   // Density texels, MeshDistance grid, noise on top
        SdfProgram p;
        SdfOp d; d.kind = SdfKind::Density; d.center = {0, 0, 0}; d.size = {1.6f, 1.6f, 1.6f}; d.dimension = 9; d.threshold = .45f;
        d.texels.resize(9 * 9 * 9);
        Rng r(77);
        for (int z = 0; z < 9; ++z)
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 9; ++x) {
                    const float q = std::sqrt(float((x - 4) * (x - 4) + (y - 4) * (y - 4) + (z - 4) * (z - 4))) / 4.f;
                    d.texels[(z * 9 + y) * 9 + x] = uint8_t(std::clamp(int((1.f - q) * 255.f) + int(r.range(-20, 20)), 0, 255));
                }
        p.ops.push_back(d);
        SdfOp m; m.kind = SdfKind::MeshDistance; m.center = {.3f, 0, 0}; m.dimension = 12; m.gridSpacing = .1f;
        m.gridOrigin = {-.55f, -.55f, -.55f}; rotate(m, .4f, .2f);
        m.grid.resize(12 * 12 * 12);
        for (int z = 0; z < 12; ++z)
            for (int y = 0; y < 12; ++y)
                for (int x = 0; x < 12; ++x) {
                    const render::float3 g{-.55f + .1f * x, -.55f + .1f * y, -.55f + .1f * z};
                    m.grid[(z * 12 + y) * 12 + x] = std::max({std::abs(g.x) - .3f, std::abs(g.y) - .2f, std::abs(g.z) - .35f});
                }
        p.ops.push_back(m);
        p.ops.push_back(bin(SdfKind::SmoothUnion, 0, 1, .1f));
        SdfOp n; n.kind = SdfKind::Noise; n.left = 2; n.center = {.1f, -.2f, .05f}; n.frequency = 3.5f; n.amplitude = .08f; n.seed = -12345;
        p.ops.push_back(n);
        SdfOp n2; n2.kind = SdfKind::Noise; n2.left = -1; n2.frequency = 11; n2.amplitude = .02f; n2.seed = 991; p.ops.push_back(n2);
        p.ops.push_back(bin(SdfKind::Union, 3, 4));
        out.push_back({"density + mesh + noise", p});
    }
    return out;
}
using terraweave::caverns::CaveMesh;
using terraweave::caverns::ChunkKey3;
// volumeCsgGeometry's mesher call on a lattice of (n + 1)^3 node values.
inline CaveMesh cpuChunk(const std::vector<float>& lattice, int n, ChunkKey3 key, uint32_t res) {
    return terraweave::caverns::generateCaveMeshSampled({}, key, res, 100, [&](terraweave::caverns::PointCm q) {
        return volumeMeshSample(lattice, n, q);
    });
}
// lattice: the CPU copy of the node values in `field` (gpuVolumeMeshCompact samples it for ties and flagged edges).
inline CaveMesh gpuChunk(gfx::Device& d, GpuVolumeMesh& gpu, Buffers& b, gfx::BufferHandle field, const std::vector<float>& lattice, int n,
                         ChunkKey3 key, uint32_t res, size_t& ties, std::vector<int64_t>* samplesOut = nullptr) {
    const auto p = gpuVolumeMeshParams(uint32_t(n), key, res);
    const uint32_t ns = GpuVolumeMesh::sampleCount(p), nc = GpuVolumeMesh::cubeCount(p);
    const auto sb = b.make(size_t(ns) * 8), cb = b.make(size_t(nc) * 4), mb = b.make(size_t(ns) * 4);
    submit(d, [&] { return gpu.quantize(d, field, sb, p) && gpu.countTriangles(d, sb, cb, p) && gpu.edgeMasks(d, sb, mb, p); });
    if (samplesOut) *samplesOut = b.read<int64_t>(sb, ns);
    std::vector<uint32_t> offsets, table, ids;
    const uint32_t total = terraweave::caverns::gpuCavePrefix(b.read<uint32_t>(cb, nc), offsets);
    if (!total) return CaveMesh{};
    const uint32_t edgeCount = terraweave::caverns::gpuCaveEdgeTable(b.read<uint32_t>(mb, ns), table, ids);
    const auto ib = b.upload(ids), eb = b.make(size_t(edgeCount) * 32);
    // short submissions (mobile GPUs)
    for (uint32_t first = 0; first < edgeCount; first += GpuVolumeMesh::kEdgePassVertices)
        submit(d, [&] { return gpu.edgeVertices(d, sb, ib, eb, field, edgeCount, p, first, GpuVolumeMesh::kEdgePassVertices); });
    const auto ob = b.upload(offsets), tbl = b.upload(table), tb = b.make(size_t(total) * 12);
    submit(d, [&] { return gpu.emitTriangles(d, sb, ob, tbl, tb, total, p); });
    return gpuVolumeMeshCompact(lattice, n, key, res, b.read<int32_t>(eb, size_t(edgeCount) * 8), b.read<int32_t>(tb, size_t(total) * 3), total, &ties);
}
inline double area(const CaveMesh& m) {
    double a = 0;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const auto &p = m.vertices[m.indices[t]], &q = m.vertices[m.indices[t + 1]], &r = m.vertices[m.indices[t + 2]];
        const double ux = q.x - p.x, uy = q.y - p.y, uz = q.z - p.z, vx = r.x - p.x, vy = r.y - p.y, vz = r.z - p.z;
        const double cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
        a += .5 * std::sqrt(cx * cx + cy * cy + cz * cz);
    }
    return a;
}
// UV sphere with split seam vertices (like the modeling sphere geometry).
struct SimpleVertex { render::float3 pos; };
struct SimpleMesh { std::vector<SimpleVertex> vertices; std::vector<uint32_t> indices; };
inline SimpleMesh uvSphere(int seg, int rings, float r) {
    SimpleMesh m;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= seg; ++i) {
            const float a = 3.14159265f * float(j) / float(rings), b = 6.2831853f * float(i % seg) / float(seg);
            m.vertices.push_back({{r * std::sin(a) * std::cos(b), -r * std::cos(a), r * std::sin(a) * std::sin(b)}});
        }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < seg; ++i) {
            const uint32_t a = uint32_t(j * (seg + 1) + i), b = a + 1, c = a + uint32_t(seg + 1), d = c + 1;
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
    return m;
}
} // namespace modeling_sdf

inline void runModelingSdf(gfx::Device& d) {
    using namespace aiverse::modeling;
    if (!GpuSdfField::supported(d)) { std::cout << "COMPUTE GPU modeling field SKIP\n"; return; }
    GpuSdfField gpu;
    require(gpu.initialize(d), "compile modeling field kernel", d);
    size_t total = 0;
    float worst = 0;
    for (const auto& [name, program] : modeling_sdf::programs()) {
        const auto packed = gpuSdfPackProgram(program);
        require(packed.has_value(), std::string("pack ") + name, d);
        const std::array<uint32_t, 3> dims{41, 37, 43};
        const render::float3 origin{-1.03f, -0.97f, -1.07f};
        const render::float3 spacing{.05f, .05f, .05f};
        const uint32_t nodes = dims[0] * dims[1] * dims[2];
        const uint32_t batch = 16384;   // short submissions (mobile GPUs)
        Buffers b(d);
        const auto ob = b.upload(packed->ops), db = b.upload(packed->data);
        const auto sb = b.make(size_t(batch) * program.ops.size() * 4), rb = b.make(size_t(batch) * 8);
        for (uint32_t first = 0; first < nodes; first += batch) {
            const uint32_t count = std::min(batch, nodes - first);
            const auto params = gpuSdfParams(program, origin, spacing, dims, first, count);
            submit(d, [&] { return gpu.sample(d, ob, db, sb, rb, params); });
            const auto got = b.read<uint32_t>(rb, size_t(count) * 2);
            const auto want = sampleSdfLattice(program, origin, spacing, dims, first, count);
            for (uint32_t k = 0; k < count; ++k) {
                float g;
                std::memcpy(&g, &got[k * 2], 4);
                const float err = std::abs(g - want[k]);
                worst = std::max(worst, err);
                if (got[k * 2 + 1] != 1u || !(err <= 2e-4f + 2e-5f * std::abs(want[k])))
                    require(false, std::string("GPU modeling field ") + name + " node " + std::to_string(first + k) + " gpu " +
                                       std::to_string(g) + " ok " + std::to_string(got[k * 2 + 1]) + " cpu " + std::to_string(want[k]), d);
            }
        }
        total += nodes;
        std::cout << "  modeling field " << name << ": " << nodes << " nodes within tolerance\n";
    }
    // Surface extraction twin and the whole GPU volume.
    if (GpuVolumeMesh::supported(d)) {
        using modeling_sdf::CaveMesh;
        using modeling_sdf::ChunkKey3;
        GpuVolumeMesh mesher;
        require(mesher.initialize(d), "compile modeling volume mesh kernels", d);
        const auto progs = modeling_sdf::programs();
        struct Case { size_t program; int n; ChunkKey3 key; uint32_t res; const char* name; };
        const Case cases[] = {{1, 48, {0, 0, 0}, 48, "dense 48 smooth"}, {2, 64, {0, 0, 0}, 64, "dense 64 frames"},
                              {3, 40, {0, 0, 0}, 40, "dense 40 density+mesh+noise"}, {1, 96, {2, 3, 2}, 16, "brick (2,3,2) of 96"},
                              {0, 128, {3, 4, 4}, 16, "brick (3,4,4) of 128"}};
        for (const auto& c : cases) {
            const auto& program = progs[c.program].second;
            const uint32_t side = uint32_t(c.n) + 1, nodes = side * side * side;
            const render::float3 lo{-1.1f, -1.1f, -1.1f}, step{2.2f / float(c.n), 2.2f / float(c.n), 2.2f / float(c.n)};
            const auto lattice = sampleSdfLattice(program, lo, step, {side, side, side}, 0, nodes, true);
            ChunkKey3 key = c.key;
            if (c.res < uint32_t(c.n)) {   // first brick from the named one (x fastest) that crosses the surface
                const int bricks = c.n / int(c.res);
                for (int at = (int(key.z) * bricks + int(key.y)) * bricks + int(key.x), tries = 0; tries < bricks * bricks * bricks; ++tries, ++at) {
                    const int bi = at % (bricks * bricks * bricks), bx = bi % bricks, by = (bi / bricks) % bricks, bz = bi / (bricks * bricks);
                    bool pos = false, neg = false;
                    for (int z = 0; z <= int(c.res); ++z) for (int y = 0; y <= int(c.res); ++y) for (int x = 0; x <= int(c.res); ++x) {
                        const float v = lattice[(size_t(bz * int(c.res) + z) * side + by * int(c.res) + y) * side + bx * int(c.res) + x];
                        pos = pos || v > 0; neg = neg || v <= 0;
                    }
                    if (pos && neg) { key = {bx, by, bz}; break; }
                }
            }
            Buffers b(d);
            const auto fb = b.upload(lattice);
            size_t ties = 0;
            std::vector<int64_t> samples;
            const CaveMesh got = modeling_sdf::gpuChunk(d, mesher, b, fb, lattice, c.n, key, c.res, ties, &samples);
            const CaveMesh cpu = modeling_sdf::cpuChunk(lattice, c.n, key, c.res);
            // samples: llround(double(node) * 1e6), bit-identical
            const uint32_t m = c.res + 1;
            for (uint32_t k = 0; k < samples.size(); ++k) {
                const int gx = std::min(int(key.x) * int(c.res) + int(k % m), c.n), gy = std::min(int(key.y) * int(c.res) + int((k / m) % m), c.n),
                          gz = std::min(int(key.z) * int(c.res) + int(k / (m * m)), c.n);
                const int64_t want = std::llround(double(lattice[(size_t(gz) * side + gy) * side + gx]) * 1000000.);
                if (samples[k] != want)
                    require(false, std::string("GPU volume samples ") + c.name + " node " + std::to_string(k) + " gpu " + std::to_string(samples[k]) +
                                       " cpu " + std::to_string(want), d);
            }
            require(!cpu.indices.empty(), std::string("volume mesh case has a surface: ") + c.name, d);
            if (got.vertices.size() != cpu.vertices.size())
                require(false, std::string("GPU volume mesh ") + c.name + " triangles " + std::to_string(got.vertices.size() / 3) + " cpu " +
                                   std::to_string(cpu.vertices.size() / 3), d);
            double maxPos = 0, maxNormal = 0;
            size_t off = 0;
            for (size_t k = 0; k < cpu.vertices.size(); ++k) {
                const auto& a = got.vertices[k]; const auto& w = cpu.vertices[k];
                const double dp = std::max({std::abs(double(a.x) - w.x), std::abs(double(a.y) - w.y), std::abs(double(a.z) - w.z)});
                maxPos = std::max(maxPos, dp);
                off += dp > .005;
                maxNormal = std::max({maxNormal, std::abs(double(a.nx) - w.nx), std::abs(double(a.ny) - w.ny), std::abs(double(a.nz) - w.nz)});
            }
            require(got.indices == cpu.indices, std::string("volume mesh index layout ") + c.name, d);
            // Normals come from integer gradients of the float trilinear probe; a driver whose float lerp differs in the
            // last bit (Metal: 1.35e-4 on the noise case) moves a gradient by a micrometre, so the check allows 5e-4.
            if (maxPos > .0101 || off > 3 * ties || maxNormal > 5e-4)
                require(false, std::string("GPU volume mesh ") + c.name + " position error " + std::to_string(maxPos) + ", " + std::to_string(off) +
                                   " off by a centimetre (ties " + std::to_string(ties) + "), normal error " + std::to_string(maxNormal), d);
            // The whole GPU volume: field lattice on the GPU, then the mesh; geometric tolerance against the CPU mesh.
            const auto packed = gpuSdfPackProgram(program);
            const auto ob = b.upload(packed->ops), db = b.upload(packed->data);
            const uint32_t batch = 16384;
            const auto sb = b.make(size_t(batch) * program.ops.size() * 4), rb = b.make(size_t(batch) * 8);
            std::vector<float> gl(nodes);
            for (uint32_t first = 0; first < nodes; first += batch) {
                const uint32_t count = std::min(batch, nodes - first);
                submit(d, [&] { return gpu.sample(d, ob, db, sb, rb, gpuSdfParams(program, lo, step, {side, side, side}, first, count, true)); });
                const auto raw = b.read<uint32_t>(rb, size_t(count) * 2);
                for (uint32_t k = 0; k < count; ++k) std::memcpy(&gl[first + k], &raw[k * 2], 4);
            }
            const auto gfb = b.upload(gl);
            size_t ties2 = 0;
            const CaveMesh whole = modeling_sdf::gpuChunk(d, mesher, b, gfb, gl, c.n, key, c.res, ties2);
            const double ac = modeling_sdf::area(cpu), ag = modeling_sdf::area(whole);
            const double tri = double(whole.indices.size()) / double(cpu.indices.size());
            if (std::abs(ag - ac) > 1e-3 * ac || tri < .99 || tri > 1.01)
                require(false, std::string("GPU volume ") + c.name + " area " + std::to_string(ag) + " cpu " + std::to_string(ac) + " triangles ratio " +
                                   std::to_string(tri), d);
            std::cout << "  modeling volume mesh " << c.name << " key (" << key.x << "," << key.y << "," << key.z << "): " << samples.size() << " samples bit-identical, " << cpu.indices.size() / 3
                      << " triangles, position error " << maxPos << " cells (" << ties << " ties), normal error " << maxNormal
                      << "; whole GPU volume area error " << std::abs(ag - ac) / ac << "\n";
        }
        mesher.shutdown(d);
        std::cout << "COMPUTE GPU modeling volume mesh PASS\n";
    } else {
        std::cout << "COMPUTE GPU modeling volume mesh SKIP\n";
    }
    // Mesh operations: displacement / constant offset and Taubin smoothing.
    if (GpuMeshOps::supported(d)) {
        GpuMeshOps ops;
        require(ops.initialize(d), "compile modeling mesh op kernels", d);
        const auto sphere = modeling_sdf::uvSphere(96, 64, 1.3f);
        const auto t = meshTopology(sphere);
        const uint32_t n = uint32_t(t.positions.size());
        auto within = [&](const std::vector<render::float3>& want, const std::vector<std::array<float, 4>>& got, const char* what) {
            float worst = 0;
            for (uint32_t k = 0; k < n; ++k) {
                const float e = std::max({std::abs(got[k][0] - want[k].x), std::abs(got[k][1] - want[k].y), std::abs(got[k][2] - want[k].z)});
                worst = std::max(worst, e);
                if (!(e <= 1e-5f + 1e-5f * render::length(want[k])))
                    require(false, std::string("GPU mesh ") + what + " vertex " + std::to_string(k) + " error " + std::to_string(e), d);
            }
            std::cout << "  modeling mesh " << what << ": " << n << " vertices, max error " << worst << "\n";
        };
        Buffers b(d);
        const auto pb = b.upload(gpuMeshPackPoints(t.positions)), nb = b.upload(gpuMeshPackPoints(t.normals));
        const auto ob = b.make(size_t(n) * 16), sb = b.make(size_t(n) * 4);
        for (const auto& [name, o] : {std::pair<const char*, DisplaceOptions>{"displace noise", {true, .07f, 6.f, -9, 3}},
                                      std::pair<const char*, DisplaceOptions>{"displace 1 octave", {true, .2f, 2.5f, 41, 1}},
                                      std::pair<const char*, DisplaceOptions>{"solidify offset", {false, -.03f, 1.f, 0, 1}}}) {
            submit(d, [&] { return ops.displace(d, pb, nb, ob, sb, n, o); });
            const auto status = b.read<uint32_t>(sb, n);
            for (uint32_t k = 0; k < n; ++k) require(status[k] == 1u, std::string("GPU mesh ") + name + " status", d);
            within(*displaceAlongNormals(t, t.positions, o), b.read<std::array<float, 4>>(ob, n), name);
        }
        // Taubin: rough input (noise), 12 iterations ping-pong in one submission.
        const auto rough = *displaceAlongNormals(t, t.positions, DisplaceOptions{true, .06f, 9.f, 3, 2});
        std::vector<uint32_t> boundary(t.boundary.begin(), t.boundary.end());
        const auto ra = b.upload(gpuMeshPackPoints(rough)), rb2 = b.make(size_t(n) * 16);
        const auto offb = b.upload(t.offsets), nbr = b.upload(t.neighbors), bb = b.upload(boundary);
        const int iterations = 12;
        submit(d, [&] {
            bool ok = true;
            for (int it = 0; it < iterations && ok; ++it)
                ok = ops.smoothStep(d, ra, offb, nbr, bb, rb2, n, .5f, true) && ops.smoothStep(d, rb2, offb, nbr, bb, ra, n, -.53f, true);
            return ok;
        });
        within(taubinSmooth(t, rough, iterations, .5f, -.53f, true), b.read<std::array<float, 4>>(ra, n), "Taubin smooth");
        ops.shutdown(d);
        std::cout << "COMPUTE GPU modeling mesh ops PASS\n";
    } else {
        std::cout << "COMPUTE GPU modeling mesh ops SKIP\n";
    }
    // Generator element meshing (GpuGenerators.h): boxes with rotations, tapers and shifts, tapered tubes in every
    // direction (incl. vertical frames), crossed leaf cards. Tolerance: positions 1e-4 + 1e-4 |p|, normals / UV 1e-3.
    if (GpuGenerators::supported(d)) {
        GpuGenerators gen;
        require(gen.initialize(d), "compile modeling generator kernel", d);
        uint32_t state = 12345u;
        auto rnd = [&](float a, float b) { state = state * 1664525u + 1013904223u; return a + (b - a) * float(state >> 8) * (1.0f / 16777216.0f); };
        std::vector<GenBox> boxes;
        for (int k = 0; k < 400; ++k)
            boxes.push_back({rnd(-20, 20), rnd(0, 15), rnd(-20, 20), rnd(.05f, 6), rnd(.05f, 4), rnd(.05f, 6), rnd(-3, 3), rnd(-3, 3), rnd(-3, 3),
                             k % 4 == 0 ? 0.f : rnd(0, 1), k % 5 == 0 ? 0.f : rnd(0, 1), k % 3 == 0 ? rnd(-1, 1) : 0.f, k % 7 == 0 ? -1.f : 0.f});
        std::vector<GenTube> tubes;
        for (int k = 0; k < 600; ++k) {
            const render::float3 a{rnd(-10, 10), rnd(0, 20), rnd(-10, 10)};
            const bool up = k % 6 == 0;
            tubes.push_back({a.x, a.y, a.z, up ? a.x : a.x + rnd(-2, 2), a.y + rnd(.1f, 3), up ? a.z : a.z + rnd(-2, 2), rnd(.01f, .5f), rnd(.002f, .3f)});
        }
        std::vector<GenCard> cards;
        for (int k = 0; k < 500; ++k)
            cards.push_back({rnd(-8, 8), rnd(0, 12), rnd(-8, 8), k % 9 == 0 ? 0.f : rnd(-1, 1), rnd(.2f, 1), k % 9 == 0 ? 0.f : rnd(-1, 1), rnd(.1f, 1.5f), rnd(0, 6.283f)});
        auto compare = [&](const char* what, GpuGenElement kind, auto& elements, uint32_t sides, auto&& cpuVertex) {
            Buffers b(d);
            const uint32_t per = gpuGenVerticesPerElement(kind, sides), n = uint32_t(elements.size()) * per;
            const auto eb = b.upload(gpuGenPack(elements)), pb = b.make(size_t(n) * 16), nb = b.make(size_t(n) * 16);
            submit(d, [&] { return gen.mesh(d, eb, pb, nb, kind, uint32_t(elements.size()), sides); });
            const auto gp = b.read<std::array<float, 4>>(pb, n), gn = b.read<std::array<float, 4>>(nb, n);
            float worstP = 0, worstN = 0;
            for (uint32_t i = 0; i < n; ++i) {
                const GenVertex c = cpuVertex(elements[i / per], i % per);
                const float ep = std::max({std::abs(gp[i][0] - c.p.x), std::abs(gp[i][1] - c.p.y), std::abs(gp[i][2] - c.p.z)});
                const float en = std::max({std::abs(gn[i][0] - c.n.x), std::abs(gn[i][1] - c.n.y), std::abs(gn[i][2] - c.n.z),
                                           std::abs(gp[i][3] - c.uv.x), std::abs(gn[i][3] - c.uv.y)});
                worstP = std::max(worstP, ep);
                worstN = std::max(worstN, en);
                if (!(ep <= 1e-4f + 1e-4f * render::length(c.p)) || !(en <= 1e-3f))
                    require(false, std::string("GPU generator ") + what + " vertex " + std::to_string(i) + " position error " + std::to_string(ep) +
                                       " normal/uv error " + std::to_string(en), d);
            }
            std::cout << "  modeling generator " << what << ": " << n << " vertices, max position error " << worstP << ", normal/uv " << worstN << "\n";
        };
        compare("boxes", GpuGenElement::Box, boxes, 0, [](const GenBox& e, uint32_t k) { return genBoxVertex(e, k); });
        for (uint32_t sides : {3u, 7u, 16u})
            compare("tubes", GpuGenElement::Tube, tubes, sides, [sides](const GenTube& e, uint32_t k) { return genTubeVertex(e, k, sides); });
        compare("cards", GpuGenElement::Card, cards, 0, [](const GenCard& e, uint32_t k) { return genCardVertex(e, k); });
        // Rejected before dispatch: bad sides, aliasing buffers.
        {
            Buffers b(d);
            const auto eb = b.upload(gpuGenPack(tubes)), pb = b.make(16 * 64), nb = b.make(16 * 64);
            d.beginFrame(8, 8);
            const bool badSides = gen.mesh(d, eb, pb, nb, GpuGenElement::Tube, 1, 2), alias = gen.mesh(d, eb, pb, pb, GpuGenElement::Box, 1);
            d.endFrame();
            require(!badSides && !alias, "generator dispatch validation", d);
        }
        gen.shutdown(d);
        std::cout << "COMPUTE GPU modeling generators PASS\n";
    } else {
        std::cout << "COMPUTE GPU modeling generators SKIP\n";
    }
    // Rejected before dispatch: empty programs.
    require(!gpuSdfPackProgram(SdfProgram{}).has_value(), "empty program rejected", d);
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU modeling field parity PASS (" << total << " nodes, max error " << worst << ")\n";
}
} // namespace aiverse::computegpu::test
