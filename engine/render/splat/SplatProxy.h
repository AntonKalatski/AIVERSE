// Proxy surface of a splat scan (stage G6, docs/splats.md): splats are not geometry, so collision, navigation and
// placement need a stand-in. The proxy is a top-surface height grid in the scan's object space (engine axes, Y up):
// every splat with opacity >= minOpacity lands in the cell under its centre and raises that cell's top to
// centre.y + extentSigma * sigma_y (sigma_y = the splat's world-vertical standard deviation, from rotation and
// scale). Cells hit by fewer than minSplats splats are dropped as floaters.
//
// CPU reference here; GPU twin GpuSplatProxy.h (one body for Vulkan / GLES / Metal), check Tolerance: the proxy is
// baked data (the scan is presentation; a game that collides with it uses the baked grid, not a per-machine
// recomputation). Stated bound, checked by tests/render/splat_gpu_fixture.h: per-cell counts identical, tops within
// 1 mm, at most 0.1% of cells off (a splat whose centre or top sits on a cell / millimetre boundary).
// splatProxyMesh() turns the grid into triangles (O(cells) output formatting, outside the twin rule).
#pragma once
#include "SplatCloud.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::render::splat {

struct SplatProxyParams {
    float cellSize = 0.25f;     // metres (object space)
    float minOpacity = 0.5f;
    uint32_t minSplats = 2;
    float extentSigma = 1.0f;   // top = centre.y + extentSigma * sigma_y
    uint32_t maxCells = 1u << 22;
};

struct SplatProxyGrid {
    uint32_t nx = 0, nz = 0;
    float originX = 0, originZ = 0, cell = 0.25f, baseY = 0;   // cell (0,0) starts at (originX, originZ)
    std::vector<uint32_t> top;     // 0 = empty, else 1 + millimetres above baseY
    std::vector<uint32_t> count;   // splats that landed in the cell
    bool valid() const { return nx && nz && top.size() == size_t(nx) * nz; }
    bool filled(uint32_t x, uint32_t z) const { return top[size_t(z) * nx + x] != 0; }
    float topY(uint32_t x, uint32_t z) const { return baseY + float(top[size_t(z) * nx + x] - 1) * 0.001f; }
    // Height of the proxy at object-space (x, z); false outside the grid or over an empty cell.
    bool heightAt(float x, float z, float& y) const {
        if (!valid()) return false;
        const float fx = std::floor((x - originX) / cell), fz = std::floor((z - originZ) / cell);
        if (fx < 0 || fz < 0 || fx >= float(nx) || fz >= float(nz)) return false;
        const uint32_t ix = uint32_t(fx), iz = uint32_t(fz);
        if (!filled(ix, iz)) return false;
        y = topY(ix, iz);
        return true;
    }
    uint32_t filledCells() const { uint32_t n = 0; for (uint32_t t : top) n += t != 0; return n; }
};

// Per-splat input in the kernel layout (pos.xyz + opacity, quaternion xyzw, scale.xyz + 0).
struct SplatProxySource { float a[4], b[4], c[4]; };
static_assert(sizeof(SplatProxySource) == 48);

// Uniforms of the kernel (and the CPU reference): grid frame and thresholds.
struct alignas(16) SplatProxyUniforms {
    float frame[4];      // originX, originZ, 1 / cell, baseY
    float shape[4];      // minOpacity, extentSigma, 0, 0
    uint32_t info[4];    // splats, nx, nz, 0
};

inline std::vector<SplatProxySource> packSplatProxySources(const SplatCloud& c) {
    std::vector<SplatProxySource> out(c.count);
    for (uint32_t i = 0; i < c.count; ++i) {
        SplatProxySource& s = out[i];
        for (int k = 0; k < 3; ++k) s.a[k] = c.position[size_t(i) * 3 + size_t(k)];
        s.a[3] = c.opacity[i];
        for (int k = 0; k < 4; ++k) s.b[k] = c.rotation[size_t(i) * 4 + size_t(k)];
        for (int k = 0; k < 3; ++k) s.c[k] = c.scale[size_t(i) * 3 + size_t(k)];
        s.c[3] = 0.0f;
    }
    return out;
}

// Grid frame from the cloud bounds; false when the cloud is empty or the grid would exceed maxCells.
inline bool makeSplatProxyGrid(const SplatCloud& c, const SplatProxyParams& p, SplatProxyGrid& g, SplatProxyUniforms& u) {
    const SplatBounds b = splatBounds(c);
    if (!b.valid || !(p.cellSize > 0.0f)) return false;
    // Cells on multiples of cellSize (object space), so grids of one scan line up across settings.
    const float ox = float(std::floor(double(b.lo[0]) / p.cellSize) * p.cellSize);
    const float oz = float(std::floor(double(b.lo[2]) / p.cellSize) * p.cellSize);
    const double nx = std::floor(double(b.hi[0] - ox) / p.cellSize) + 1.0;
    const double nz = std::floor(double(b.hi[2] - oz) / p.cellSize) + 1.0;
    if (nx * nz > double(p.maxCells)) return false;
    g = SplatProxyGrid{};
    g.nx = uint32_t(nx); g.nz = uint32_t(nz);
    g.originX = ox; g.originZ = oz; g.cell = p.cellSize; g.baseY = b.lo[1];
    g.top.assign(size_t(g.nx) * g.nz, 0u);
    g.count.assign(size_t(g.nx) * g.nz, 0u);
    u = SplatProxyUniforms{};
    u.frame[0] = g.originX; u.frame[1] = g.originZ; u.frame[2] = 1.0f / p.cellSize; u.frame[3] = g.baseY;
    u.shape[0] = p.minOpacity; u.shape[1] = p.extentSigma;
    u.info[0] = c.count; u.info[1] = g.nx; u.info[2] = g.nz;
    return true;
}

// One splat: its cell and top value (1 + mm above baseY), or false when it does not count. The kernel body in
// GpuSplatProxy.h is the same sequence of float operations.
inline bool splatProxyCell(const SplatProxySource& s, const SplatProxyUniforms& u, uint32_t& cell, uint32_t& topValue) {
    if (!(s.a[3] >= u.shape[0])) return false;
    const float fx = std::floor((s.a[0] - u.frame[0]) * u.frame[2]);
    const float fz = std::floor((s.a[2] - u.frame[1]) * u.frame[2]);
    if (!(fx >= 0.0f && fz >= 0.0f && fx < float(u.info[1]) && fz < float(u.info[2]))) return false;
    const float qx = s.b[0], qy = s.b[1], qz = s.b[2], qw = s.b[3];
    const float n2 = qx * qx + qy * qy + qz * qz + qw * qw;
    if (!(n2 > 0.0f)) return false;
    // Row Y of the rotation matrix (unit-normalised by n2), times the per-axis scale.
    const float r0 = 2.0f * (qx * qy + qw * qz) / n2 * s.c[0];
    const float r1 = (1.0f - 2.0f * (qx * qx + qz * qz) / n2) * s.c[1];
    const float r2 = 2.0f * (qy * qz - qw * qx) / n2 * s.c[2];
    const float sigma = std::sqrt(r0 * r0 + r1 * r1 + r2 * r2);
    const float mm = std::floor((s.a[1] + u.shape[1] * sigma - u.frame[3]) * 1000.0f + 0.5f);
    cell = uint32_t(fz) * u.info[1] + uint32_t(fx);
    topValue = uint32_t(std::clamp(mm, 0.0f, 2.0e9f)) + 1u;
    return true;
}

inline void buildSplatProxyCpu(std::span<const SplatProxySource> src, const SplatProxyUniforms& u, SplatProxyGrid& g) {
    for (const SplatProxySource& s : src) {
        uint32_t cell = 0, t = 0;
        if (!splatProxyCell(s, u, cell, t)) continue;
        g.top[cell] = std::max(g.top[cell], t);
        ++g.count[cell];
    }
}

// Floater removal after the scatter (CPU and GPU paths alike).
inline void finishSplatProxy(SplatProxyGrid& g, uint32_t minSplats) {
    for (size_t i = 0; i < g.top.size(); ++i) if (g.count[i] < minSplats) g.top[i] = 0;
}

inline bool buildSplatProxy(const SplatCloud& c, const SplatProxyParams& p, SplatProxyGrid& g) {
    SplatProxyUniforms u;
    if (!makeSplatProxyGrid(c, p, g, u)) return false;
    const auto src = packSplatProxySources(c);
    buildSplatProxyCpu(src, u, g);
    finishSplatProxy(g, p.minSplats);
    return true;
}

// Blocky triangle mesh of the grid (object space): a top quad per filled cell and walls down to the neighbour's
// top (or to baseY next to an empty cell / the edge). Counter-clockwise seen from outside.
struct SplatProxyMesh { std::vector<float> positions; std::vector<uint32_t> indices; };

inline SplatProxyMesh splatProxyMesh(const SplatProxyGrid& g) {
    SplatProxyMesh m;
    if (!g.valid()) return m;
    auto quad = [&m](const float (&v)[4][3]) {
        const uint32_t base = uint32_t(m.positions.size() / 3);
        for (const auto& p : v) m.positions.insert(m.positions.end(), {p[0], p[1], p[2]});
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    auto heightOr = [&g](int x, int z) {
        if (x < 0 || z < 0 || x >= int(g.nx) || z >= int(g.nz) || !g.filled(uint32_t(x), uint32_t(z))) return g.baseY;
        return g.topY(uint32_t(x), uint32_t(z));
    };
    for (uint32_t z = 0; z < g.nz; ++z)
        for (uint32_t x = 0; x < g.nx; ++x) {
            if (!g.filled(x, z)) continue;
            const float x0 = g.originX + float(x) * g.cell, x1 = x0 + g.cell;
            const float z0 = g.originZ + float(z) * g.cell, z1 = z0 + g.cell;
            const float y = g.topY(x, z);
            quad({{x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}});
            const float w = heightOr(int(x) - 1, int(z)), e = heightOr(int(x) + 1, int(z));
            const float n = heightOr(int(x), int(z) - 1), s = heightOr(int(x), int(z) + 1);
            if (w < y) quad({{x0, w, z0}, {x0, w, z1}, {x0, y, z1}, {x0, y, z0}});
            if (e < y) quad({{x1, e, z1}, {x1, e, z0}, {x1, y, z0}, {x1, y, z1}});
            if (n < y) quad({{x1, n, z0}, {x0, n, z0}, {x0, y, z0}, {x1, y, z0}});
            if (s < y) quad({{x0, s, z1}, {x1, s, z1}, {x1, y, z1}, {x0, y, z1}});
        }
    return m;
}

} // namespace aiverse::render::splat
