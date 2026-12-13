#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/modeling/GpuImageMatch.h"
#include "libraries/include/aiverselib/modeling/GpuOutline.h"

// Modeling: model from a picture and 3D text GPU twins against their CPU references (header-only references, so this
// fixture needs no library link).
//  - modeling.view_raster (Tolerance): rasterizeView of projected spheres, boxes and random triangles, both windings and
//    overlaps. Check: triangle ids differ on <= 0.5% of the covered pixels and only on coverage edges; where both pick
//    the same triangle the depth differs by <= 1e-5.
//  - modeling.silhouette_match (BitExact): classifySilhouettePixel (alpha and colour mode) and compareMasks (classes,
//    counts, row/column extents) on random masks and mappings.
//  - modeling.outline_extrude (Tolerance): outlineRingVertex for contours with sharp and smooth corners and chamfer /
//    round rings: positions within 1e-6 + 1e-6 |p|, normals within 1e-5.
namespace aiverse::computegpu::test {
namespace modeling_image {
using namespace aiverse::modeling;
inline void addSphere(std::vector<ScreenTriangle>& out, float cx, float cy, float r, float z0, int seg) {
    // screen-space UV sphere: front hemisphere depth from z0 (near) to z0 + r / 400
    auto P = [&](int i, int j) {
        const float th = 3.14159265f * float(i) / float(seg), ph = 6.2831853f * float(j) / float(seg);
        const float x = std::sin(th) * std::cos(ph), y = std::cos(th), z = std::sin(th) * std::sin(ph);
        return std::array<float, 4>{cx + r * x, cy - r * y, z0 + (1 - z) * r / 400.f, 0};
    };
    for (int i = 0; i < seg; ++i)
        for (int j = 0; j < seg; ++j) {
            const auto a = P(i, j), b = P(i + 1, j), c = P(i + 1, j + 1), d = P(i, j + 1);
            for (const auto& t : {std::array<std::array<float, 4>, 3>{a, b, c}, std::array<std::array<float, 4>, 3>{a, c, d}}) {
                ScreenTriangle s{};
                s[0] = t[0], s[1] = t[1], s[2] = t[2];
                s[3] = {std::min({t[0][0], t[1][0], t[2][0]}), std::min({t[0][1], t[1][1], t[2][1]}), std::max({t[0][0], t[1][0], t[2][0]}),
                        std::max({t[0][1], t[1][1], t[2][1]})};
                out.push_back(s);
            }
        }
}
inline void addTriangle(std::vector<ScreenTriangle>& out, std::array<float, 4> a, std::array<float, 4> b, std::array<float, 4> c) {
    ScreenTriangle s{};
    s[0] = a, s[1] = b, s[2] = c;
    s[3] = {std::min({a[0], b[0], c[0]}), std::min({a[1], b[1], c[1]}), std::max({a[0], b[0], c[0]}), std::max({a[1], b[1], c[1]})};
    out.push_back(s);
}
} // namespace modeling_image

inline void runModelingImage(gfx::Device& d) {
    using namespace aiverse::modeling;
    using namespace modeling_image;
    if (!GpuImageMatch::supported(d) || !GpuOutline::supported(d)) {
        std::cout << "COMPUTE GPU modeling image/text SKIP\n";
        return;
    }
    GpuImageMatch gpu;
    require(gpu.initialize(d), "compile modeling image kernels", d);
    // ---- raster
    {
        const uint32_t W = 160, H = 120;
        std::vector<ScreenTriangle> tris;
        addSphere(tris, 60, 60, 45, .3f, 20);
        addSphere(tris, 100, 70, 35, .25f, 14);   // overlaps the first, nearer
        // a quad split along its diagonal (shared edge), both windings
        addTriangle(tris, {10, 10, .5f, 0}, {150, 12, .5f, 0}, {148, 110, .6f, 0});
        addTriangle(tris, {10, 10, .5f, 0}, {12, 112, .6f, 0}, {148, 110, .6f, 0});
        Rng rng(7);
        auto f = [&](float lo, float hi) { return lo + (hi - lo) * float(rng.next() % 100000) / 100000.f; };
        for (int k = 0; k < 120; ++k) addTriangle(tris, {f(-20, 180), f(-20, 140), f(0, 1), 0}, {f(-20, 180), f(-20, 140), f(0, 1), 0}, {f(-20, 180), f(-20, 140), f(0, 1), 0});
        const auto cpu = rasterizeView(tris, int(W), int(H));
        Buffers b(d);
        const auto tb = b.upload(gpuImagePackTriangles(tris));
        const auto db = b.make(size_t(W) * H * 4), ib = b.make(size_t(W) * H * 4);
        submit(d, [&] { return gpu.raster(d, tb, db, ib, uint32_t(tris.size()), W, H); });
        const auto depth = b.read<uint32_t>(db, size_t(W) * H);
        const auto ids = b.read<uint32_t>(ib, size_t(W) * H);
        size_t covered = 0, differ = 0, interior = 0;
        double maxDepth = 0;
        for (uint32_t y = 0; y < H; ++y)
            for (uint32_t x = 0; x < W; ++x) {
                const size_t i = size_t(y) * W + x;
                const int32_t want = cpu.triangle[i];
                const int32_t got = ids[i] == 0xffffffffu ? -1 : int32_t(ids[i]);
                covered += want >= 0;
                if (want == got) {
                    if (want >= 0) {
                        float z;
                        std::memcpy(&z, &depth[i], 4);
                        maxDepth = std::max(maxDepth, double(std::abs(z - cpu.depth[i])));
                    } else {
                        require(depth[i] == 0x7f800000u, "empty pixel depth is +inf", d);
                    }
                    continue;
                }
                ++differ;
                // allowed only where the CPU sees a coverage edge next to this pixel
                bool edge = false;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = int(x) + dx, ny = int(y) + dy;
                        if (nx < 0 || ny < 0 || nx >= int(W) || ny >= int(H)) continue;
                        if (cpu.triangle[size_t(ny) * W + size_t(nx)] != want) edge = true;
                    }
                interior += !edge;
            }
        if (differ * 200 > covered || interior > 0 || maxDepth > 1e-5)
            require(false, "GPU view raster: " + std::to_string(differ) + " of " + std::to_string(covered) + " ids differ (" + std::to_string(interior) +
                               " off edges), depth error " + std::to_string(maxDepth), d);
        std::cout << "  modeling view raster: " << tris.size() << " triangles, " << covered << " covered pixels, " << differ
                  << " edge ids differ, depth error " << maxDepth << "\n";
    }
    // ---- silhouette classify + compare (bit exact)
    {
        Rng rng(11);
        const uint32_t PW = 97, PH = 83;
        std::vector<uint32_t> rgba(size_t(PW) * PH);
        for (auto& c : rgba) c = uint32_t(rng.next());
        for (const ClassifyParams p : {ClassifyParams{0, 0xfff0f4f8u, 48 * 48, 128}, ClassifyParams{1, 0, 0, 100}, ClassifyParams{0, 0xff000000u, 200 * 200, 0}}) {
            Buffers b(d);
            const auto in = b.upload(rgba);
            const auto out = b.make(rgba.size() * 4);
            submit(d, [&] { return gpu.classify(d, in, out, uint32_t(rgba.size()), p); });
            const auto got = b.read<uint32_t>(out, rgba.size());
            for (size_t i = 0; i < rgba.size(); ++i)
                if (got[i] != classifySilhouettePixel(rgba[i], p)) require(false, "GPU silhouette classify pixel " + std::to_string(i), d);
        }
        const uint32_t W = 128, H = 96;
        std::vector<uint32_t> model(size_t(W) * H), picture(size_t(PW) * PH), mapX(W), mapY(H);
        for (uint32_t y = 0; y < H; ++y)
            for (uint32_t x = 0; x < W; ++x) model[size_t(y) * W + x] = (x - 64) * (x - 64) + (y - 50) * (y - 50) < 1600 || (rng.next() % 50 == 0);
        for (auto& v : picture) v = rng.next() % 3 != 0;
        for (uint32_t x = 0; x < W; ++x) mapX[x] = x < 8 || x > 120 ? 0xffffffffu : (x * 3) / 4;
        for (uint32_t y = 0; y < H; ++y) mapY[y] = y > 90 ? 0xffffffffu : (y * 7) / 8;
        const auto cpu = compareMasks(model, int(W), int(H), picture, int(PW), mapX, mapY);
        Buffers b(d);
        const auto mb = b.upload(model), pb = b.upload(picture), xb = b.upload(mapX), yb = b.upload(mapY);
        const auto cb = b.make(size_t(W) * H * 4), nb = b.upload(std::vector<uint32_t>(4, 0u)), rb = b.upload(gpuImageExtentsInit(H)), lb = b.upload(gpuImageExtentsInit(W));
        submit(d, [&] { return gpu.compare(d, mb, pb, xb, yb, cb, nb, rb, lb, W, H, PW, PH); });
        require(b.read<uint32_t>(cb, size_t(W) * H) == cpu.classes, "GPU compare classes bit-identical", d);
        const auto counts = b.read<uint32_t>(nb, 4);
        for (size_t k = 0; k < 4; ++k) require(counts[k] == cpu.counts[k], "GPU compare counts", d);
        require(b.read<uint32_t>(rb, size_t(H) * 4) == cpu.rows && b.read<uint32_t>(lb, size_t(W) * 4) == cpu.cols, "GPU compare extents", d);
        std::cout << "  modeling silhouette match: classify x3 and compare (" << cpu.counts[1] << " both, " << cpu.counts[2] << " model only, "
                  << cpu.counts[3] << " picture only) bit-identical\n";
    }
    gpu.shutdown(d);
    // ---- outline ring vertices
    {
        GpuOutline rings;
        require(rings.initialize(d), "compile modeling outline kernel", d);
        // star contour (sharp corners) and a circle (smooth corners), targets inset by 0.03, some collapsed
        std::vector<OutlineVertex> verts;
        for (int k = 0; k < 64; ++k) {
            const bool star = k < 16;
            const float a = 6.2831853f * float(star ? k : k - 16) / float(star ? 16 : 48);
            const float r = star ? (k % 2 ? .4f : 1.f) : .7f;
            OutlineVertex v;
            v.point = {r * std::cos(a) + (star ? 0.f : 3.f), r * std::sin(a)};
            v.target = {v.point.x * .97f + (star ? 0.f : .09f), v.point.y * .97f};
            if (k == 40 || k == 41) v.target = {3.5f, .2f};   // collapsed pair
            v.normalIn = {std::cos(a - .1f), std::sin(a - .1f)};
            v.normalOut = {std::cos(a + .1f), std::sin(a + .1f)};
            v.smooth = star ? 0u : 1u;
            verts.push_back(v);
        }
        std::vector<OutlineRing> table;
        const float c45 = std::sqrt(.5f);
        for (const auto& r : {OutlineRing{1, -.1f, c45, -c45}, OutlineRing{0, -.07f, c45, -c45}, OutlineRing{0, -.07f, 1, 0}, OutlineRing{0, .07f, 1, 0}})
            table.push_back(r);
        for (int k = 0; k <= 4; ++k) {
            const float t = float(k) / 4 * 1.5707964f;
            table.push_back({k == 4 ? 1.f : 1 - std::cos(t), .07f + .03f * std::sin(t), std::cos(t), std::sin(t)});
        }
        const uint32_t n = uint32_t(verts.size()), m = uint32_t(table.size());
        Buffers b(d);
        const auto vb = b.upload(gpuOutlinePackVertices(verts)), sb = b.upload(gpuOutlinePackSmooth(verts)), tb = b.upload(gpuOutlinePackRings(table));
        const auto pb = b.make(size_t(n) * m * 16), ib = b.make(size_t(n) * m * 16), ob = b.make(size_t(n) * m * 16);
        submit(d, [&] { return rings.rings(d, vb, sb, tb, pb, ib, ob, n, m); });
        const auto pos = b.read<std::array<float, 4>>(pb, size_t(n) * m);
        const auto nin = b.read<std::array<float, 4>>(ib, size_t(n) * m);
        const auto nout = b.read<std::array<float, 4>>(ob, size_t(n) * m);
        double worstP = 0, worstN = 0;
        for (uint32_t k = 0; k < m; ++k)
            for (uint32_t i = 0; i < n; ++i) {
                const auto want = outlineRingVertex(verts[i], table[k]);
                const size_t j = size_t(k) * n + i;
                const float ep = std::max({std::abs(pos[j][0] - want.position.x), std::abs(pos[j][1] - want.position.y), std::abs(pos[j][2] - want.position.z)});
                const float en = std::max({std::abs(nin[j][0] - want.normalIn.x), std::abs(nin[j][1] - want.normalIn.y), std::abs(nin[j][2] - want.normalIn.z),
                                           std::abs(nout[j][0] - want.normalOut.x), std::abs(nout[j][1] - want.normalOut.y),
                                           std::abs(nout[j][2] - want.normalOut.z)});
                worstP = std::max(worstP, double(ep));
                worstN = std::max(worstN, double(en));
                if (!(ep <= 1e-6f + 1e-6f * render::length(want.position)) || !(en <= 1e-5f))
                    require(false, "GPU outline ring vertex " + std::to_string(i) + " ring " + std::to_string(k), d);
                // full-bevel rings land exactly on the shared target (collapsed vertices weld)
                if (table[k].inset == 1 && (pos[j][0] != verts[i].target.x || pos[j][1] != verts[i].target.y))
                    require(false, "GPU outline full-bevel ring must hit the target exactly", d);
            }
        rings.shutdown(d);
        std::cout << "  modeling outline rings: " << n << " vertices x " << m << " rings, position error " << worstP << ", normal error " << worstN << "\n";
    }
    std::cout << "COMPUTE GPU modeling image/text PASS\n";
}
} // namespace aiverse::computegpu::test
