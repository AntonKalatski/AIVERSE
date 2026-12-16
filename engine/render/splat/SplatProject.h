// Splat projection, CPU reference (stage G2). For every splat: object -> view transform, 3D
// covariance from scale + rotation, EWA projection to a 2D conic (Zwicker et al., as in the
// reference 3DGS rasteriser), view-dependent SH colour, screen radius and a 16-bit back-to-front
// depth key. The GPU twin is engine/render/splat/GpuSplatProject.h (catalog id
// render.splat_project, checked by tolerance; presentation only, float in both numeric modes).
//
// Sorting: pairs (key, index) sorted stably by key give the back-to-front draw order. Culled splats
// carry key kSplatCulledKey and sort last; the renderer draws them as empty quads (radius 0).
#pragma once

#include "SplatChunks.h"
#include "SplatCloud.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace aiverse::render::splat {

inline constexpr uint32_t kSplatKeyBits = 16;
inline constexpr uint32_t kSplatCulledKey = 0xffffu;
inline constexpr uint32_t kSplatMaxVisibleKey = 0xfffeu;
inline constexpr float kSplatDilation = 0.3f;        // px^2 added to the 2D covariance (low-pass filter)
inline constexpr float kSplatMinAlpha = 1.0f / 255.0f;
inline constexpr float kSplatFovGuard = 1.3f;        // clamp of x/z, y/z for the Jacobian (reference value)

// GPU input record, 64 bytes (std430 / Metal float4 x 4).
struct SplatGpuRecord {
    float posOpacity[4];   // xyz position (object space), w opacity
    float scale[4];        // xyz linear sigma, w unused
    float rotation[4];     // quaternion x y z w
    float dc[4];           // raw SH DC rgb, w unused
};
static_assert(sizeof(SplatGpuRecord) == 64);

// Uniform block (std140 / Metal constant), 128 bytes.
struct SplatViewParams {
    float view[4][4] = {};    // object -> view columns (engine mat4 storage: column-major)
    float camera[4] = {};     // camera position in object space (xyz)
    float focal[4] = {};      // fx, fy (pixels), viewport width, height (pixels)
    float depth[4] = {};      // near cull distance, key near distance, 1 / key depth range, LOD bias (<= 0: off)
    uint32_t info[4] = {};    // splat count, SH degree, SH floats per splat, flags (bit 0: antialiased, bit 1: chunked)
};
static_assert(sizeof(SplatViewParams) == 128);

// Output per splat, 32 bytes: a = (centre x, centre y, conic a, conic b), b = (conic c, view depth,
// radius in pixels, colour as RGBA8 bits). Pixel coordinates have the origin at the lower-left
// corner of the viewport and +y up. Culled splats have radius 0.
struct SplatProjected { float a[4]; float b[4]; };
struct SplatSortKey { uint32_t key, index; };
static_assert(sizeof(SplatProjected) == 32 && sizeof(SplatSortKey) == 8);

inline std::vector<SplatGpuRecord> packSplatRecords(const SplatCloud& c) {
    std::vector<SplatGpuRecord> r(c.count);
    for (uint32_t i = 0; i < c.count; ++i) {
        SplatGpuRecord& g = r[i];
        for (int k = 0; k < 3; ++k) {
            g.posOpacity[k] = c.position[size_t(i) * 3 + size_t(k)];
            g.scale[k] = c.scale[size_t(i) * 3 + size_t(k)];
            g.dc[k] = c.shDc[size_t(i) * 3 + size_t(k)];
        }
        g.posOpacity[3] = c.opacity[i];
        g.scale[3] = 0.0f; g.dc[3] = 0.0f;
        for (int k = 0; k < 4; ++k) g.rotation[k] = c.rotation[size_t(i) * 4 + size_t(k)];
    }
    return r;
}
// Chunked layout (stage G4, SplatChunks.h): splat records in draw order, then one record per chunk:
// rotation = bounding sphere (centre xyz, radius), scale.x = splat count of the chunk (float).
inline std::vector<SplatGpuRecord> packSplatRecordsChunked(const SplatCloud& c, const SplatChunkOrder& o) {
    std::vector<SplatGpuRecord> all = packSplatRecords(c);
    std::vector<SplatGpuRecord> r(size_t(c.count) + o.chunks.size());
    for (uint32_t k = 0; k < c.count; ++k) r[k] = all[o.order[k]];
    for (size_t ch = 0; ch < o.chunks.size(); ++ch) {
        SplatGpuRecord& g = r[size_t(c.count) + ch];
        g = {};
        for (int a = 0; a < 3; ++a) g.rotation[a] = o.chunks[ch].centre[a];
        g.rotation[3] = o.chunks[ch].radius;
        g.scale[0] = float(o.chunks[ch].count);
    }
    return r;
}
inline std::vector<float> packSplatShChunked(const SplatCloud& c, const SplatChunkOrder& o) {
    const size_t per = c.restPerSplat();
    std::vector<float> sh(std::max<size_t>(size_t(c.count) * per, 1), 0.0f);
    for (uint32_t k = 0; k < c.count && per; ++k)
        std::copy_n(c.shRest.begin() + std::ptrdiff_t(size_t(o.order[k]) * per), per, sh.begin() + std::ptrdiff_t(size_t(k) * per));
    return sh;
}
// Marks view params for a chunked record buffer and sets the LOD bias (<= 0 disables LOD).
inline void setSplatChunked(SplatViewParams& p, float lodBias) { p.info[3] |= 2u; p.depth[3] = lodBias; }

// Rest SH coefficients as stored in the cloud (coefficient-major, RGB inner); at least one float so
// the GPU buffer is never empty.
inline std::vector<float> packSplatSh(const SplatCloud& c) {
    std::vector<float> sh = c.shRest;
    if (sh.empty()) sh.push_back(0.0f);
    return sh;
}

// Fills the view block. `view` is object -> view (camera view matrix times the entity transform),
// `cameraObject` the camera position in object space. The key depth range is taken from the object
// bounds so keys use all 16 bits for the visible cloud.
inline SplatViewParams makeSplatViewParams(const float view[16], const float cameraObject[3], float fx, float fy,
                                           float width, float height, float nearCull, const SplatBounds& b,
                                           uint32_t count, uint32_t shDegree, uint32_t restPerSplat, bool antialiased) {
    SplatViewParams p;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) p.view[col][row] = view[col * 4 + row];
    for (int k = 0; k < 3; ++k) p.camera[k] = cameraObject[k];
    p.focal[0] = fx; p.focal[1] = fy; p.focal[2] = width; p.focal[3] = height;
    float dmin = 1e30f, dmax = -1e30f;
    for (int corner = 0; corner < 8 && b.valid; ++corner) {
        const float x = (corner & 1) ? b.hi[0] : b.lo[0], y = (corner & 2) ? b.hi[1] : b.lo[1], z = (corner & 4) ? b.hi[2] : b.lo[2];
        const float d = -(p.view[0][2] * x + p.view[1][2] * y + p.view[2][2] * z + p.view[3][2]);
        dmin = std::min(dmin, d); dmax = std::max(dmax, d);
    }
    dmin = std::max(dmin, nearCull);
    dmax = std::max(dmax, dmin + 1e-3f);
    p.depth[0] = nearCull; p.depth[1] = dmin; p.depth[2] = 1.0f / (dmax - dmin); p.depth[3] = 0.0f;
    p.info[0] = count; p.info[1] = shDegree; p.info[2] = restPerSplat;
    p.info[3] = antialiased ? 1u : 0u;
    return p;
}
inline SplatViewParams makeSplatViewParams(const float view[16], const float cameraObject[3], float fx, float fy,
                                           float width, float height, float nearCull, const SplatCloud& c) {
    return makeSplatViewParams(view, cameraObject, fx, fy, width, height, nearCull, splatBounds(c), c.count,
                               c.shDegree, uint32_t(c.restPerSplat()), c.antialiased);
}

namespace detail {
inline uint32_t packRgba8(float r, float g, float b, float a) {
    auto q = [](float v) { return uint32_t(std::floor(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f)); };
    return q(r) | q(g) << 8 | q(b) << 16 | q(a) << 24;
}
inline float bitsToFloat(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
} // namespace detail

// One splat; mirrors the shared shader body in GpuSplatProject.h step by step.
// `recs` is the whole record buffer (chunk records after the splats when info bit 1 is set).
inline void projectSplatCpu(const SplatGpuRecord* recs, const float* sh, const SplatViewParams& p, uint32_t i,
                            SplatProjected& out, SplatSortKey& key) {
    out = {};
    key = {kSplatCulledKey, i};
    const float* c0 = p.view[0]; const float* c1 = p.view[1]; const float* c2 = p.view[2]; const float* c3 = p.view[3];
    if (p.info[3] & 2u) {   // chunk frustum test and LOD prefix, same float steps as the shader
        const SplatGpuRecord& ch = recs[p.info[0] + (i >> kSplatChunkShift)];
        const float* cr = ch.rotation;
        const float ccount = ch.scale[0];
        const float ccx = c0[0] * cr[0] + c1[0] * cr[1] + c2[0] * cr[2] + c3[0];
        const float ccy = c0[1] * cr[0] + c1[1] * cr[1] + c2[1] * cr[2] + c3[1];
        const float ccz = c0[2] * cr[0] + c1[2] * cr[1] + c2[2] * cr[2] + c3[2];
        const float cd = -ccz;
        auto len = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
        const float rr = cr[3] * std::max(len(c0), std::max(len(c1), len(c2)));
        const float tnx = 0.5f * p.focal[2] / p.focal[0], tny = 0.5f * p.focal[3] / p.focal[1];
        if (cd + rr <= p.depth[0]) return;
        if (ccx - tnx * cd > rr * std::sqrt(1.0f + tnx * tnx) || -ccx - tnx * cd > rr * std::sqrt(1.0f + tnx * tnx)) return;
        if (ccy - tny * cd > rr * std::sqrt(1.0f + tny * tny) || -ccy - tny * cd > rr * std::sqrt(1.0f + tny * tny)) return;
        float k = ccount;
        if (p.depth[3] > 0.0f) {
            const float rpx = rr * p.focal[1] / std::max(cd - rr, p.depth[0]);
            k = std::min(std::max(std::ceil(p.depth[3] * rpx * rpx), float(kSplatLodMinCount)), ccount);   // ccount < min for a short last chunk
        }
        if (float(i & (kSplatChunkSize - 1u)) >= k) return;
    }
    const SplatGpuRecord& r = recs[i];
    const float px = r.posOpacity[0], py = r.posOpacity[1], pz = r.posOpacity[2];
    const float tx = c0[0] * px + c1[0] * py + c2[0] * pz + c3[0];
    const float ty = c0[1] * px + c1[1] * py + c2[1] * pz + c3[1];
    const float tz = c0[2] * px + c1[2] * py + c2[2] * pz + c3[2];
    const float d = -tz;
    if (!(d > p.depth[0])) return;
    // Sigma = (R S)(R S)^T
    const float qx = r.rotation[0], qy = r.rotation[1], qz = r.rotation[2], qw = r.rotation[3];
    const float R[9] = {1.0f - 2.0f * (qy * qy + qz * qz), 2.0f * (qx * qy - qw * qz), 2.0f * (qx * qz + qw * qy),
                        2.0f * (qx * qy + qw * qz), 1.0f - 2.0f * (qx * qx + qz * qz), 2.0f * (qy * qz - qw * qx),
                        2.0f * (qx * qz - qw * qy), 2.0f * (qy * qz + qw * qx), 1.0f - 2.0f * (qx * qx + qy * qy)};
    float M[9];
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) M[row * 3 + col] = R[row * 3 + col] * r.scale[col];
    float S[9];
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            S[row * 3 + col] = M[row * 3 + 0] * M[col * 3 + 0] + M[row * 3 + 1] * M[col * 3 + 1] + M[row * 3 + 2] * M[col * 3 + 2];
    // Jacobian of the perspective projection at the (clamped) view position.
    const float fx = p.focal[0], fy = p.focal[1], w = p.focal[2], h = p.focal[3];
    const float limX = kSplatFovGuard * 0.5f * w / fx, limY = kSplatFovGuard * 0.5f * h / fy;
    const float cx = std::clamp(tx / d, -limX, limX) * d, cy = std::clamp(ty / d, -limY, limY) * d;
    const float j00 = fx / d, j02 = fx * cx / (d * d), j11 = fy / d, j12 = fy * cy / (d * d);
    // T = J W, W = linear part of the view matrix (rows of W are the first three rows of the columns).
    float T[2][3];
    for (int col = 0; col < 3; ++col) {
        const float* wc = p.view[col];
        T[0][col] = j00 * wc[0] + j02 * wc[2];
        T[1][col] = j11 * wc[1] + j12 * wc[2];
    }
    float TS[2][3];
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 3; ++col)
            TS[row][col] = T[row][0] * S[0 * 3 + col] + T[row][1] * S[1 * 3 + col] + T[row][2] * S[2 * 3 + col];
    float a = TS[0][0] * T[0][0] + TS[0][1] * T[0][1] + TS[0][2] * T[0][2];
    const float b = TS[0][0] * T[1][0] + TS[0][1] * T[1][1] + TS[0][2] * T[1][2];
    float c = TS[1][0] * T[1][0] + TS[1][1] * T[1][1] + TS[1][2] * T[1][2];
    const float detOrig = a * c - b * b;
    a += kSplatDilation; c += kSplatDilation;
    const float det = a * c - b * b;
    if (!(det > 0.0f)) return;
    const float inv = 1.0f / det;
    const float mid = 0.5f * (a + c);
    const float lambda = mid + std::sqrt(std::max(0.1f, mid * mid - det));
    const float radius = std::ceil(3.0f * std::sqrt(lambda));
    const float sx = fx * tx / d + 0.5f * w, sy = fy * ty / d + 0.5f * h;
    if (sx + radius < 0.0f || sx - radius > w || sy + radius < 0.0f || sy - radius > h) return;
    float alpha = r.posOpacity[3];
    if (p.info[3] & 1u) alpha *= std::sqrt(std::max(detOrig * inv, 0.0f));
    if (alpha < kSplatMinAlpha) return;
    // View-dependent colour (object-space direction from the camera).
    float dx = px - p.camera[0], dy = py - p.camera[1], dz = pz - p.camera[2];
    const float dl = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float il = dl > 0.0f ? 1.0f / dl : 0.0f;
    dx *= il; dy *= il; dz *= il;
    constexpr float C1 = 0.4886025119029199f;
    constexpr float C2[5] = {1.0925484305920792f, -1.0925484305920792f, 0.31539156525252005f, -1.0925484305920792f, 0.5462742152960396f};
    constexpr float C3[7] = {-0.5900435899266435f, 2.890611442640554f, -0.4570457994644658f, 0.3731763325901154f,
                             -0.4570457994644658f, 1.445305721320277f, -0.5900435899266435f};
    float basis[15] = {};
    const uint32_t degree = p.info[1];
    if (degree >= 1u) { basis[0] = -C1 * dy; basis[1] = C1 * dz; basis[2] = -C1 * dx; }
    if (degree >= 2u) {
        const float xx = dx * dx, yy = dy * dy, zz = dz * dz;
        basis[3] = C2[0] * dx * dy; basis[4] = C2[1] * dy * dz; basis[5] = C2[2] * (2.0f * zz - xx - yy);
        basis[6] = C2[3] * dx * dz; basis[7] = C2[4] * (xx - yy);
        if (degree >= 3u) {
            basis[8] = C3[0] * dy * (3.0f * xx - yy); basis[9] = C3[1] * dx * dy * dz;
            basis[10] = C3[2] * dy * (4.0f * zz - xx - yy); basis[11] = C3[3] * dz * (2.0f * zz - 3.0f * xx - 3.0f * yy);
            basis[12] = C3[4] * dx * (4.0f * zz - xx - yy); basis[13] = C3[5] * dz * (xx - yy);
            basis[14] = C3[6] * dx * (xx - 3.0f * yy);
        }
    }
    float rgb[3];
    const uint32_t rest = degree == 0u ? 0u : (degree + 1u) * (degree + 1u) - 1u;
    for (int ch = 0; ch < 3; ++ch) {
        float v = kShC0 * r.dc[ch];
        for (uint32_t j = 0; j < rest; ++j) v += basis[j] * sh[size_t(i) * p.info[2] + j * 3u + uint32_t(ch)];
        rgb[ch] = std::max(v + 0.5f, 0.0f);
    }
    const float q = std::clamp((d - p.depth[1]) * p.depth[2], 0.0f, 1.0f);
    key.key = kSplatMaxVisibleKey - uint32_t(std::floor(q * float(kSplatMaxVisibleKey) + 0.5f));
    out.a[0] = sx; out.a[1] = sy; out.a[2] = c * inv; out.a[3] = -b * inv;
    out.b[0] = a * inv; out.b[1] = d; out.b[2] = radius;
    out.b[3] = detail::bitsToFloat(detail::packRgba8(rgb[0], rgb[1], rgb[2], alpha));
}

struct SplatCpuProjection {
    std::vector<SplatProjected> projected;
    std::vector<SplatSortKey> order;   // sorted back to front; culled at the end
    uint32_t visible = 0;
};

// Whole-cloud CPU reference: project, then stable sort by key (the GPU radix sort's exact order).
inline void projectAndSortSplatsCpu(std::span<const SplatGpuRecord> records, std::span<const float> sh,
                                    const SplatViewParams& p, SplatCpuProjection& out) {
    const uint32_t n = std::min<uint32_t>(p.info[0], uint32_t(records.size()));
    out.projected.resize(n);
    out.order.resize(n);
    out.visible = 0;
    for (uint32_t i = 0; i < n; ++i) {
        projectSplatCpu(records.data(), sh.data(), p, i, out.projected[i], out.order[i]);
        out.visible += out.order[i].key != kSplatCulledKey;
    }
    std::stable_sort(out.order.begin(), out.order.end(), [](const SplatSortKey& x, const SplatSortKey& y) { return x.key < y.key; });
}

} // namespace aiverse::render::splat
