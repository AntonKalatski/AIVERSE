#pragma once
#include "compute_gpu_common.h"
#include "engine/bake/GpuMeshDistanceGrid.h"
#include <algorithm>
#include <cmath>

namespace aiverse::computegpu::test {
namespace bakesdf {
using render::float3;
struct Mesh { std::vector<float3> pos; std::vector<uint32_t> idx; };
inline Mesh cube(float3 c, float s) {
    Mesh m;   // same cube as tests/vfx_graph_runtime_test.cpp
    const float3 p[8]{{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    for (auto v : p) m.pos.push_back(c + v * s);
    m.idx = {0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,3,7,6,3,6,2,0,4,7,0,7,3,1,2,6,1,6,5};
    return m;
}
inline void append(Mesh& a, const Mesh& b, bool flip = false) {
    const uint32_t o = uint32_t(a.pos.size());
    a.pos.insert(a.pos.end(), b.pos.begin(), b.pos.end());
    for (size_t i = 0; i < b.idx.size(); i += 3) {
        a.idx.push_back(o + b.idx[i]);
        a.idx.push_back(o + b.idx[i + (flip ? 2 : 1)]);
        a.idx.push_back(o + b.idx[i + (flip ? 1 : 2)]);
    }
}
// Torus with u x v quads, CCW outward.
inline Mesh torus(float R, float r, uint32_t nu, uint32_t nv) {
    Mesh m;
    for (uint32_t i = 0; i < nu; ++i)
        for (uint32_t j = 0; j < nv; ++j) {
            const float u = 6.2831853f * float(i) / float(nu), v = 6.2831853f * float(j) / float(nv);
            m.pos.push_back({(R + r * std::cos(v)) * std::cos(u), (R + r * std::cos(v)) * std::sin(u), r * std::sin(v)});
        }
    auto at = [&](uint32_t i, uint32_t j) { return (i % nu) * nv + (j % nv); };
    for (uint32_t i = 0; i < nu; ++i)
        for (uint32_t j = 0; j < nv; ++j) {
            const uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            m.idx.insert(m.idx.end(), {a, b, c, a, c, d});
        }
    return m;
}
// UV sphere with split seam vertices (exercises the exact weld).
inline Mesh sphere(float r, uint32_t rings, uint32_t segs) {
    Mesh m;
    for (uint32_t i = 0; i <= rings; ++i)
        for (uint32_t j = 0; j <= segs; ++j) {
            const float t = 3.14159265f * float(i) / float(rings), p = 6.2831853f * float(j % segs) / float(segs);
            float3 v{r * std::sin(t) * std::cos(p), r * std::sin(t) * std::sin(p), r * std::cos(t)};
            if (i == 0) v = {0, 0, r};
            if (i == rings) v = {0, 0, -r};
            m.pos.push_back(v);
        }
    auto at = [&](uint32_t i, uint32_t j) { return i * (segs + 1) + j; };
    for (uint32_t i = 0; i < rings; ++i)
        for (uint32_t j = 0; j < segs; ++j) {
            const uint32_t a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            if (i != 0) m.idx.insert(m.idx.end(), {a, b, d});
            if (i + 1 != rings) m.idx.insert(m.idx.end(), {b, c, d});
        }
    return m;
}
inline void runCase(gfx::Device& d, bake::GpuMeshDistanceGrid& gpu, const Mesh& m, uint32_t dim, const render::mat4& xf,
                    const char* name, double& worstRatio) {
    bake::MeshDistanceGrid cpu; std::string error;
    require(bake::bakeMeshDistanceGrid(m.pos, m.idx, dim, xf, cpu, error), std::string("CPU bake ") + name + ": " + error, d);
    bake::GpuMeshDistanceJob job;
    require(bake::GpuMeshDistanceGrid::prepare(m.pos, m.idx, dim, xf, job, error), std::string("GPU prepare ") + name, d);
    require(job.grid.origin.x == cpu.origin.x && job.grid.origin.y == cpu.origin.y && job.grid.origin.z == cpu.origin.z &&
                job.grid.spacing == cpu.spacing && job.grid.dimension == cpu.dimension, std::string("same lattice ") + name, d);
    auto b = bake::GpuMeshDistanceGrid::upload(d, job);
    require(b.nodes.valid() && b.order.valid() && b.triangles.valid() && b.values.valid(), "allocate SDF buffers", d);
    for (uint32_t pass = 0; pass < bake::GpuMeshDistanceGrid::passCount(job); ++pass)
        submit(d, [&] { return gpu.encode(d, job, b, pass); });
    std::vector<float> values(job.sampleCount());
    require(d.readBuffer(b.values, values.data(), values.size() * 4), "read SDF values", d);
    bake::GpuMeshDistanceGrid::release(d, b);
    bake::MeshDistanceGrid out;
    require(bake::GpuMeshDistanceGrid::finish(job, std::move(values), out, error), std::string("GPU finish ") + name + ": " + error, d);
    const double extent = double(cpu.spacing) * double(dim - 1), tol = 2e-6 * extent;
    double maxErr = 0; size_t exact = 0, signFlips = 0;
    for (size_t i = 0; i < cpu.samples.size(); ++i) {
        const double e = std::abs(double(out.samples[i]) - double(cpu.samples[i]));
        maxErr = std::max(maxErr, e);
        exact += out.samples[i] == cpu.samples[i];
        signFlips += (out.samples[i] < 0) != (cpu.samples[i] < 0);
    }
    if (maxErr > tol)
        require(false, std::string("GPU SDF bake ") + name + " max error " + std::to_string(maxErr) + " > " + std::to_string(tol), d);
    worstRatio = std::max(worstRatio, maxErr / tol);
    std::cout << "  bake " << name << " " << dim << "^3: max error " << maxErr << " (" << maxErr / extent
              << " of extent), " << exact << "/" << cpu.samples.size() << " samples exact, " << signFlips << " sign flips\n";
}
} // namespace bakesdf

inline void runBakeSdf(gfx::Device& d) {
    using namespace bakesdf;
    if (!bake::GpuMeshDistanceGrid::supported(d)) { std::cout << "COMPUTE GPU SDF bake SKIP\n"; return; }
    bake::GpuMeshDistanceGrid gpu; require(gpu.initialize(d), "compile SDF bake kernels", d);
    double worst = 0;
    const render::mat4 id{};
    const Mesh c = cube({0, 0, 0}, 1);
    runCase(d, gpu, c, 7, id, "cube", worst);
    runCase(d, gpu, c, 32, id, "cube", worst);
    Mesh shell = c; append(shell, cube({0, 0, 0}, .5f), true);
    runCase(d, gpu, shell, 11, id, "nested reversed shell", worst);
    runCase(d, gpu, shell, 40, id, "nested reversed shell", worst);
    Mesh many;
    for (unsigned z = 0; z < 4; ++z) for (unsigned y = 0; y < 4; ++y) for (unsigned x = 0; x < 4; ++x)
        append(many, cube({float(x) * 2, float(y) * 2, float(z) * 2}, .4f));
    runCase(d, gpu, many, 32, id, "64 cubes", worst);
    runCase(d, gpu, torus(2, .6f, 48, 24), 48, id, "torus", worst);
    render::mat4 xf = render::mat4{};
    {   // rotation about z by 30 degrees, non-uniform scale, translation (affine)
        const float cs = std::cos(.5235988f), sn = std::sin(.5235988f);
        xf.at(0, 0) = 1.5f * cs; xf.at(0, 1) = -sn; xf.at(1, 0) = 1.5f * sn; xf.at(1, 1) = cs; xf.at(2, 2) = .75f;
        xf.at(0, 3) = 10; xf.at(1, 3) = -4; xf.at(2, 3) = 2.5f;
    }
    runCase(d, gpu, sphere(1.3f, 24, 40), 40, xf, "transformed sphere (welded seam)", worst);
    runCase(d, gpu, torus(3, 1, 64, 32), 64, xf, "transformed torus", worst);
    // Rejections are the CPU's own (shared validation).
    {
        bake::GpuMeshDistanceJob job; std::string error;
        auto open = c; open.idx.resize(open.idx.size() - 3);
        require(!bake::GpuMeshDistanceGrid::prepare(open.pos, open.idx, 16, id, job, error) &&
                    error.find("open mesh") != std::string::npos, "open mesh rejected like the CPU bake", d);
        require(!bake::GpuMeshDistanceGrid::prepare(c.pos, c.idx, 129, id, job, error), "dimension limit like the CPU bake", d);
    }
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU SDF bake PASS (tolerance 2e-6 x extent; worst " << worst << " of it)\n";
}
} // namespace aiverse::computegpu::test
