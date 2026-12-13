#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/modeling/GpuJointSweep.h"

// Modeling joint sweep (JointSweep.h jointSweepItem) vs its GPU twin (GpuJointSweep.h): a closed box (the moving part,
// hinged off-centre) swung through a closed UV sphere and a box wall over 48 samples, so points start outside, pass
// through and leave. Tolerance check (authoring query, not simulation state): distance within 1e-5 + 1e-5 d; inside
// flags equal on at least 99.9% of the items. Catalog: modeling.joint_sweep.
namespace aiverse::computegpu::test {
namespace modeling_joints {
using Tri = std::array<float, 4>;
inline void box(std::vector<Tri>& tris, std::vector<Tri>& pts, render::float3 lo, render::float3 hi) {
    const render::float3 c[8] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z},
                                 {lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}};
    const int f[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                          {3, 6, 2}, {3, 7, 6}, {0, 4, 7}, {0, 7, 3}, {1, 2, 6}, {1, 6, 5}};
    for (auto& t : f)
        for (int k : t) tris.push_back({c[k].x, c[k].y, c[k].z, 0});
    for (auto& p : c) pts.push_back({p.x, p.y, p.z, 0});
}
inline void sphere(std::vector<Tri>& tris, std::vector<Tri>& pts, render::float3 o, float r, int seg) {
    auto P = [&](int i, int j) {
        const float th = 3.14159265f * float(i) / float(seg), ph = 6.2831853f * float(j) / float(seg);
        return render::float3{o.x + r * std::sin(th) * std::cos(ph), o.y + r * std::cos(th), o.z + r * std::sin(th) * std::sin(ph)};
    };
    for (int i = 0; i <= seg; ++i)
        for (int j = 0; j < seg; ++j) {
            if ((i == 0 || i == seg) && j) continue;
            const auto p = P(i, j);
            pts.push_back({p.x, p.y, p.z, 0});
        }
    for (int i = 0; i < seg; ++i)
        for (int j = 0; j < seg; ++j) {
            const auto a = P(i, j), b = P(i + 1, j), c = P(i + 1, j + 1), d = P(i, j + 1);
            for (auto q : {a, c, b, a, d, c}) tris.push_back({q.x, q.y, q.z, 0});
        }
}
} // namespace modeling_joints

inline void runModelingJoints(gfx::Device& d) {
    using namespace aiverse::modeling;
    using namespace modeling_joints;
    if (!GpuJointSweep::supported(d)) {
        std::cout << "COMPUTE GPU modeling joint sweep SKIP\n";
        return;
    }
    JointSweepInput in;
    std::vector<Tri> movingTris, movingPts, otherTris, otherPts;
    box(movingTris, movingPts, {0.2f, -0.1f, -0.15f}, {1.4f, 0.1f, 0.15f});   // a door leaf hinged at the origin
    sphere(otherTris, otherPts, {0.0f, 0.0f, 0.9f}, 0.35f, 12);
    box(otherTris, otherPts, {-1.3f, -0.4f, -0.2f}, {-0.9f, 0.4f, 0.2f});
    in.points = movingPts;
    in.points.insert(in.points.end(), otherPts.begin(), otherPts.end());
    in.triangles = movingTris;
    in.triangles.insert(in.triangles.end(), otherTris.begin(), otherTris.end());
    in.movingPoints = uint32_t(movingPts.size());
    in.otherPoints = uint32_t(otherPts.size());
    in.movingTriangles = uint32_t(movingTris.size() / 3);
    in.otherTriangles = uint32_t(otherTris.size() / 3);
    in.samples = 48;
    for (uint32_t k = 0; k < in.samples; ++k) {
        const float a = -3.0f + 6.0f * float(k) / float(in.samples - 1);
        const auto x = render::mat4::translate({0.01f, 0, 0}) * render::mat4::trs({}, render::quat::axisAngle({0.05f, 1, 0.02f}, a), {1, 1, 1});
        const auto xi = x.inverse();
        for (const auto* m : {&x, &xi})
            for (int r = 0; r < 3; ++r) in.transforms.push_back({m->at(r, 0), m->at(r, 1), m->at(r, 2), m->at(r, 3)});
    }
    std::vector<float> cpuDistance;
    std::vector<uint32_t> cpuInside;
    jointSweepAll(in, cpuDistance, cpuInside);
    GpuJointSweep gpu;
    require(gpu.initialize(d), "compile modeling joint sweep kernel", d);
    Buffers b(d);
    const auto pb = b.upload(in.points), tb = b.upload(in.triangles), xb = b.upload(in.transforms);
    const auto db = b.make(size_t(in.items()) * 4), ib = b.make(size_t(in.items()) * 4);
    submit(d, [&] { return gpu.sweep(d, pb, tb, xb, db, ib, in); });
    const auto distance = b.read<float>(db, in.items());
    const auto inside = b.read<uint32_t>(ib, in.items());
    double maxError = 0;
    size_t flagDiffer = 0, insideCount = 0;
    for (uint32_t i = 0; i < in.items(); ++i) {
        const double e = std::fabs(double(distance[i]) - cpuDistance[i]);
        maxError = std::max(maxError, e);
        require(e <= 1e-5 + 1e-5 * std::fabs(cpuDistance[i]), "joint sweep distance differs", d);
        flagDiffer += inside[i] != cpuInside[i];
        insideCount += cpuInside[i];
    }
    require(insideCount > 0 && insideCount < in.items(), "joint sweep fixture covers inside and outside points", d);
    require(double(flagDiffer) <= 0.001 * in.items(), "joint sweep inside flags differ", d);
    gpu.shutdown(d);
    std::cout << "COMPUTE GPU modeling joint sweep PASS items=" << in.items() << " inside=" << insideCount
              << " flagsDiffer=" << flagDiffer << " maxDistanceError=" << maxError << "\n";
}
} // namespace aiverse::computegpu::test
