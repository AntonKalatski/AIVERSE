#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/modeling/GpuFur.h"
#include "libraries/include/aiverselib/modeling/GpuTextureBake.h"

// Modeling texture bake kernels (TextureBake.h) vs their GPU twins (GpuTextureBake.h): a bumpy, noise-displaced
// sphere as the detailed source, texels scattered over a coarse sphere as the target. Tolerance check (baked texture
// data): bounds stated in GpuTextureBake.h.
namespace aiverse::computegpu::test {
namespace modeling_bake {
using namespace aiverse::modeling;
struct Surface {
    std::vector<render::float3> p, n;
    std::vector<uint32_t> idx;
};
inline Surface sphere(int seg, int rings, float r) {
    Surface s;
    for (int y = 0; y <= rings; ++y)
        for (int x = 0; x <= seg; ++x) {
            const float th = 6.2831853f * float(x) / float(seg), ph = 3.1415927f * float(y) / float(rings);
            const render::float3 d{std::sin(ph) * std::cos(th), std::cos(ph), std::sin(ph) * std::sin(th)};
            s.p.push_back(d * r);
            s.n.push_back(d);
        }
    for (int y = 0; y < rings; ++y)
        for (int x = 0; x < seg; ++x) {
            const uint32_t a = uint32_t(y * (seg + 1) + x), b = a + 1, c = a + uint32_t(seg + 1), d = c + 1;
            s.idx.insert(s.idx.end(), {a, b, c, b, d, c});
        }
    return s;
}
struct MeshView {   // meshTopology input
    struct V { render::float3 pos; };
    std::vector<V> vertices;
    std::vector<uint32_t> indices;
};
} // namespace modeling_bake

inline void runModelingBake(gfx::Device& d) {
    using namespace modeling_bake;
    if (GpuFur::supported(d)) {
        GpuFur gpu;
        require(gpu.initialize(d), "compile FUR", d);
        Buffers buffers(d);
        const auto output = buffers.make(128 * 128 * sizeof(FurSample));
        float worst = 0;
        for (const FurTile tile : {FurTile{64, 21, 7, 42}, FurTile{128, 64, 18, 123, 1, -1, 1},
                                   FurTile{128, 48, 7, 9, .8f, .2f, .9f, 1}, FurTile{128,64,5,12,1,1,1,2},
                                   FurTile{128, 51, 8, 24, .8f, -.3f, 1, 3},
                                   FurTile{128, 51, 8, 24, .95f, .12f, .59f, 1, .87f},
                                   FurTile{64, 21, 7, 42, 1, -1, 1, 3, 1}}) {
            const uint32_t count = tile.size * tile.size;
            submit(d, [&] { return gpu.bake(d, output, tile); });
            const auto samples = buffers.read<FurSample>(output, count);
            for (uint32_t i = 0; i < count; ++i) {
                const auto a = furTexel(tile, i), b = samples[i];
                for (float e : {a.tone-b.tone, a.coverage-b.coverage, a.slopeX-b.slopeX, a.slopeY-b.slopeY}) {
                    require(std::abs(e) <= .002f, "FUR texel parity", d);
                    worst = std::max(worst, std::abs(e));
                }
            }
        }
        gpu.shutdown(d);
        std::cout << "FUR GPU 90112 texels, max absolute error " << worst << "\n";
    } else std::cout << "FUR GPU SKIP\n";
    if (!GpuTextureBake::supported(d)) {
        std::cout << "COMPUTE GPU modeling texture bake SKIP\n";
        return;
    }
    // Source: 160x80 sphere displaced by 3 octaves of lattice noise (pits and ridges for occlusion and curvature).
    Surface high = sphere(160, 80, 1.f);
    MeshView view;
    for (const auto& p : high.p) view.vertices.push_back({p});
    view.indices = high.idx;
    auto topo = meshTopology(view);
    const auto bumpy = *displaceAlongNormals(topo, topo.positions, DisplaceOptions{true, .15f, 4.f, 5, 3});
    for (auto& v : view.vertices) v.pos = bumpy[topo.remap[&v - view.vertices.data()]];
    topo = meshTopology(view);
    const auto curvature = weldedCurvature(topo);
    std::vector<render::float3> p, n;
    std::vector<float> k;
    for (size_t v = 0; v < view.vertices.size(); ++v) {
        p.push_back(view.vertices[v].pos);
        n.push_back(topo.normals[topo.remap[v]]);
        k.push_back(curvature[topo.remap[v]]);
    }
    const uint32_t aoSamples = 32;
    const BakeSource src = makeBakeSource(p, n, k, view.indices, aoSamples);
    // Target texels: random points on a 12x6 sphere (flat facets: tilted normals vs the source).
    const Surface low = sphere(12, 6, .99f);
    Rng rng(91);
    std::vector<BakeTexel> texels;
    const uint32_t total = 24000;
    for (uint32_t t = 0; t < total; ++t) {
        const size_t tri = size_t(rng.range(0, int64_t(low.idx.size() / 3) - 1)) * 3;
        float a = float(rng.range(0, 1000)) / 1000.f, b = float(rng.range(0, 1000)) / 1000.f;
        if (a + b > 1) { a = 1 - a; b = 1 - b; }
        const float c = 1 - a - b;
        const auto P = low.p[low.idx[tri]] * c + low.p[low.idx[tri + 1]] * a + low.p[low.idx[tri + 2]] * b;
        const auto N = render::normalize(low.n[low.idx[tri]] * c + low.n[low.idx[tri + 1]] * a + low.n[low.idx[tri + 2]] * b);
        const auto T = render::normalize(render::cross(render::float3{0.3f, 1, 0.1f}, N));
        BakeTexel x;
        x.pos = bakeF4(P);
        x.nrm = bakeF4(N);
        x.tan = bakeF4(T, (t & 7u) ? 1.f : -1.f);
        x.key = {t * 7u + 3u, 0, 0, 0};
        texels.push_back(x);
    }
    BakeTraceSettings o;
    o.distance = .2f;
    o.aoDistance = .5f;
    o.eps = 4e-5f;
    WearSettings w;
    w.baseColor = {.1f, .25f, .6f};
    w.roughness = .55f;
    w.curvatureRadius = .08f;
    w.noiseFrequency = 7;
    w.chipFrequency = 19;
    w.seed = -4;
    w.edge = {{.7f, .7f, .72f}, .9f, .3f, 1, .5f};
    w.dirt = {{.2f, .14f, .08f}, .8f, .95f, 0, .5f};
    w.chips = {{.5f, .5f, .52f}, .5f, .4f, 1, .5f};
    std::vector<BakeSample> cpu(total);
    std::vector<WearTexel> cpuWear(total);
    for (uint32_t t = 0; t < total; ++t) {
        cpu[t] = bakeTraceTexel(src, texels[t], o);
        cpuWear[t] = bakeWearTexel(cpu[t], w);
    }
    GpuTextureBake gpu;
    require(gpu.initialize(d), "compile modeling texture bake kernels", d);
    Buffers b(d);
    const auto nb = b.upload(src.nodes), tb = b.upload(src.tris), db = b.upload(src.directions), rb = b.upload(src.rotations);
    const auto xb = b.upload(texels), sb = b.make(size_t(total) * sizeof(BakeSample)), wb = b.make(size_t(total) * sizeof(WearTexel));
    const uint32_t batch = 8192;
    for (uint32_t first = 0; first < total; first += batch) {
        const uint32_t count = std::min(batch, total - first);
        submit(d, [&] {
            return gpu.trace(d, nb, tb, db, rb, xb, sb, first, count, uint32_t(src.nodes.size()), aoSamples, total, o);
        });
    }
    // Wear runs on the CPU samples uploaded (isolates the wear kernel) and on the GPU samples (whole pipeline).
    const auto gpuSamples = b.read<BakeSample>(sb, total);
    const auto csb = b.upload(cpu);
    submit(d, [&] { return gpu.wear(d, csb, wb, 0, total, total, w); });
    const auto gpuWear = b.read<WearTexel>(wb, total);
    size_t hits = 0, normalOff = 0, aoOff = 0, curvOff = 0, hitFlip = 0;
    double normalSum = 0, aoSum = 0, normalWorst = 0, aoMin = 1;
    for (uint32_t t = 0; t < total; ++t) {
        const auto& c = cpu[t]; const auto& g = gpuSamples[t];
        hits += c.normal[3] > .5f;
        hitFlip += (c.normal[3] > .5f) != (g.normal[3] > .5f);
        double e = 0;
        for (int q = 0; q < 3; ++q) e = std::max(e, double(std::abs(c.normal[size_t(q)] - g.normal[size_t(q)])));
        normalSum += e; normalWorst = std::max(normalWorst, e);
        normalOff += e > 2e-3;
        const double ae = std::abs(double(c.surface[0]) - g.surface[0]);
        aoSum += ae;
        aoOff += ae > 2.0 / aoSamples + 1e-6;
        aoMin = std::min(aoMin, double(c.surface[0]));
        curvOff += std::abs(c.surface[1] - g.surface[1]) > 1e-3f + 1e-3f * std::abs(c.surface[1]);
    }
    const double tn = total;
    require(hits > total * 99 / 100, "texture bake texels hit the source (" + std::to_string(hits) + ")", d);
    require(aoMin < .8, "bumpy source produces occlusion (min " + std::to_string(aoMin) + ")", d);
    if (normalOff > total / 200 || normalSum / tn > 1e-3 || aoOff > total / 100 || aoSum / tn > .01 || curvOff > total / 200 || hitFlip > total / 200)
        require(false, "GPU texture bake trace: normals off " + std::to_string(normalOff) + " (mean " + std::to_string(normalSum / tn) + "), occlusion off " +
                           std::to_string(aoOff) + " (mean " + std::to_string(aoSum / tn) + "), curvature off " + std::to_string(curvOff) + ", hit flips " +
                           std::to_string(hitFlip), d);
    size_t wearOff = 0, edges = 0, dirt = 0, chips = 0;
    for (uint32_t t = 0; t < total; ++t) {
        float e = 0;
        for (int q = 0; q < 4; ++q) e = std::max({e, std::abs(cpuWear[t].color[size_t(q)] - gpuWear[t].color[size_t(q)]),
                                                 std::abs(cpuWear[t].extra[size_t(q)] - gpuWear[t].extra[size_t(q)])});
        wearOff += e > 2.f / 255.f;
        edges += cpuWear[t].extra[1] > .1f; dirt += cpuWear[t].extra[2] > .1f; chips += cpuWear[t].extra[3] > .5f;
    }
    require(edges > 100 && dirt > 100 && chips > 10, "wear case reaches edge, dirt and chips (" + std::to_string(edges) + "/" + std::to_string(dirt) + "/" +
                                                        std::to_string(chips) + ")", d);
    if (wearOff > total / 100) require(false, "GPU texture bake wear: " + std::to_string(wearOff) + " texels off by more than 2/255", d);
    gpu.shutdown(d);
    std::cout << "  modeling texture bake: " << total << " texels, " << src.tris.size() << " source triangles, normal error mean " << normalSum / tn << " max "
              << normalWorst << " (" << normalOff << " off), occlusion mean |delta| " << aoSum / tn << " (" << aoOff << " off), curvature off " << curvOff
              << ", hit flips " << hitFlip << "; wear " << wearOff << " off (edges " << edges << ", dirt " << dirt << ", chips " << chips << ")\n";
    std::cout << "COMPUTE GPU modeling texture bake PASS\n";
}
} // namespace aiverse::computegpu::test
