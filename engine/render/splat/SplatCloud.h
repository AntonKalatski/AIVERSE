// 3D Gaussian splat cloud: the one in-memory form every splat importer produces and every
// later stage (projection, sorting, rendering, LOD, Studio) consumes. Presentation data only:
// it never feeds authoritative ECS state, so it stays float (no fixed point).
//
// Conventions (engine space: right-handed, +Y up, -Z forward, metres = "RUB"):
//   position  3 floats per splat
//   scale     3 floats per splat, linear standard deviation along the local axes (not log)
//   rotation  4 floats per splat, unit quaternion (x, y, z, w) with w >= 0, like render::quat
//   opacity   1 float per splat in [0, 1] (already through the sigmoid)
//   shDc      3 floats per splat, raw degree-0 SH coefficient; base colour = 0.5 + kShC0 * dc
//   shRest    shRestCount(shDegree) * 3 floats per splat, coefficient-major with RGB inner
//             (c1.r c1.g c1.b c2.r ...), basis order of the reference 3DGS implementation.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aiverse::render::splat {

inline constexpr float kShC0 = 0.28209479177387814f;
inline constexpr int kMaxShDegree = 3;
// Hard ceiling for one cloud; larger scans are split into several clouds/chunks (stage G4).
inline constexpr uint32_t kMaxSplatsPerCloud = 1u << 26;

constexpr int shRestCount(int degree) { return degree <= 0 ? 0 : (degree + 1) * (degree + 1) - 1; }
constexpr int shDegreeForRestCount(int rest) {
    return rest >= 15 ? 3 : rest >= 8 ? 2 : rest >= 3 ? 1 : 0;
}

struct SplatCloud {
    uint32_t count = 0;
    uint8_t shDegree = 0;
    bool antialiased = false;   // trained with the mip-splatting 2D filter (SPZ flag)
    std::vector<float> position, scale, rotation, opacity, shDc, shRest;

    size_t restPerSplat() const { return size_t(shRestCount(shDegree)) * 3; }
    void resize(uint32_t n, uint8_t degree) {
        count = n; shDegree = degree;
        position.assign(size_t(n) * 3, 0.0f);
        scale.assign(size_t(n) * 3, 0.0f);
        rotation.assign(size_t(n) * 4, 0.0f);
        opacity.assign(n, 0.0f);
        shDc.assign(size_t(n) * 3, 0.0f);
        shRest.assign(size_t(n) * restPerSplat(), 0.0f);
    }
    bool sizesConsistent() const {
        return shDegree <= kMaxShDegree && position.size() == size_t(count) * 3 &&
               scale.size() == size_t(count) * 3 && rotation.size() == size_t(count) * 4 &&
               opacity.size() == count && shDc.size() == size_t(count) * 3 &&
               shRest.size() == size_t(count) * restPerSplat();
    }
};

struct SplatBounds {
    std::array<float, 3> lo{0, 0, 0}, hi{0, 0, 0};
    bool valid = false;
};

inline SplatBounds splatBounds(const SplatCloud& c) {
    SplatBounds b;
    if (!c.count) return b;
    b.lo = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    b.hi = {-b.lo[0], -b.lo[1], -b.lo[2]};
    for (uint32_t i = 0; i < c.count; ++i)
        for (int k = 0; k < 3; ++k) {
            const float v = c.position[size_t(i) * 3 + k];
            b.lo[k] = std::min(b.lo[k], v);
            b.hi[k] = std::max(b.hi[k], v);
        }
    b.valid = true;
    return b;
}

// Base (view-independent) linear colour of splat i, clamped to [0, 1].
inline std::array<float, 3> splatBaseColour(const SplatCloud& c, uint32_t i) {
    std::array<float, 3> rgb{};
    for (int k = 0; k < 3; ++k) rgb[k] = std::clamp(0.5f + kShC0 * c.shDc[size_t(i) * 3 + k], 0.0f, 1.0f);
    return rgb;
}

// Also used when baking glTF node rotations into the directional coefficients at import.
inline std::array<float, 15> splatShBasis(std::array<float, 3> d, int degree) {
    constexpr float C1 = 0.4886025119029199f;
    constexpr float C2[5] = {1.0925484305920792f, -1.0925484305920792f, 0.31539156525252005f, -1.0925484305920792f, 0.5462742152960396f};
    constexpr float C3[7] = {-0.5900435899266435f, 2.890611442640554f, -0.4570457994644658f, 0.3731763325901154f,
                             -0.4570457994644658f, 1.445305721320277f, -0.5900435899266435f};
    const float x = d[0], y = d[1], z = d[2];
    std::array<float, 15> basis = {};
    if (degree >= 1) { basis[0] = -C1 * y; basis[1] = C1 * z; basis[2] = -C1 * x; }
    if (degree >= 2) {
        const float xx = x * x, yy = y * y, zz = z * z;
        basis[3] = C2[0] * x * y; basis[4] = C2[1] * y * z; basis[5] = C2[2] * (2.0f * zz - xx - yy);
        basis[6] = C2[3] * x * z; basis[7] = C2[4] * (xx - yy);
        if (degree >= 3) {
            basis[8] = C3[0] * y * (3.0f * xx - yy); basis[9] = C3[1] * x * y * z;
            basis[10] = C3[2] * y * (4.0f * zz - xx - yy); basis[11] = C3[3] * z * (2.0f * zz - 3.0f * xx - 3.0f * yy);
            basis[12] = C3[4] * x * (4.0f * zz - xx - yy); basis[13] = C3[5] * z * (xx - yy);
            basis[14] = C3[6] * x * (xx - 3.0f * yy);
        }
    }
    return basis;
}

// View-dependent linear colour of splat i seen along unit direction d (camera -> splat), with the
// SH basis and constants of the reference 3DGS rasteriser. Not clamped. CPU reference for the
// projection kernel (stage G2).
inline std::array<float, 3> evalSplatSh(const SplatCloud& c, uint32_t i, std::array<float, 3> d, int maxDegree = kMaxShDegree) {
    const int degree = std::min<int>(c.shDegree, maxDegree);
    const auto basis = splatShBasis(d, degree);
    std::array<float, 3> rgb{};
    const size_t rest = c.restPerSplat();
    for (int ch = 0; ch < 3; ++ch) {
        float v = kShC0 * c.shDc[size_t(i) * 3 + size_t(ch)];
        for (int j = 0; j < shRestCount(degree); ++j) v += basis[j] * c.shRest[size_t(i) * rest + size_t(j) * 3 + size_t(ch)];
        rgb[size_t(ch)] = v + 0.5f;
    }
    return rgb;
}

// Sign of each of the 15 rest SH basis functions (degrees 1..3) under a reflection of the axes,
// given as the parity of the x, y and z powers in the basis polynomial. Matches the table of the
// SPZ reference loader (coordinate conversion within the standard axis family).
inline constexpr std::array<std::array<uint8_t, 3>, 15> kShAxisParity{{
    {0, 1, 0}, {0, 0, 1}, {1, 0, 0},                                  // degree 1: y, z, x
    {1, 1, 0}, {0, 1, 1}, {0, 0, 0}, {1, 0, 1}, {0, 0, 0},            // degree 2
    {0, 1, 0}, {1, 1, 1}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {0, 0, 1}, {1, 0, 0},  // degree 3
}};

// Axis frames the common splat sources use, named by the directions of +X, +Y, +Z.
enum class SplatFrame : uint8_t {
    RUB,   // engine, OpenGL, three.js, SPZ default
    RDF,   // 3DGS .ply / .splat (COLMAP / OpenCV camera space)
    LUF,   // glTF assets as stored by some exporters
    RUF,   // Unity
};

inline std::array<float, 3> frameToEngineFlip(SplatFrame f) {
    switch (f) {
    case SplatFrame::RDF: return {1.0f, -1.0f, -1.0f};
    case SplatFrame::LUF: return {-1.0f, 1.0f, -1.0f};
    case SplatFrame::RUF: return {1.0f, 1.0f, -1.0f};
    case SplatFrame::RUB: default: return {1.0f, 1.0f, 1.0f};
    }
}

// Reflects the cloud by the diagonal matrix M = diag(f). Positions: M p. Rotations: M R M, i.e.
// the quaternion vector part becomes det(M) * M * v (w unchanged), which keeps it a rotation even
// for an odd number of flips. Scales are unchanged (M S^2 M = S^2). SH: basis parity signs.
inline void reflectAxes(SplatCloud& c, std::array<float, 3> f) {
    if (f[0] == 1.0f && f[1] == 1.0f && f[2] == 1.0f) return;
    const float det = f[0] * f[1] * f[2];
    const int rest = shRestCount(c.shDegree);
    std::array<float, 15> shSign{};
    for (int j = 0; j < rest; ++j) {
        float s = 1.0f;
        for (int k = 0; k < 3; ++k) if (kShAxisParity[size_t(j)][size_t(k)]) s *= f[size_t(k)];
        shSign[size_t(j)] = s;
    }
    for (uint32_t i = 0; i < c.count; ++i) {
        for (int k = 0; k < 3; ++k) {
            c.position[size_t(i) * 3 + k] *= f[size_t(k)];
            c.rotation[size_t(i) * 4 + k] *= det * f[size_t(k)];
        }
        float* sh = c.shRest.data() + size_t(i) * size_t(rest) * 3;
        for (int j = 0; j < rest; ++j)
            for (int ch = 0; ch < 3; ++ch) sh[j * 3 + ch] *= shSign[size_t(j)];
    }
}

// Normalises quaternions to unit length with w >= 0 (degenerate ones become identity).
inline void canonicaliseRotations(SplatCloud& c) {
    for (uint32_t i = 0; i < c.count; ++i) {
        float* q = c.rotation.data() + size_t(i) * 4;
        const float n2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
        if (!(n2 > 1e-20f) || !std::isfinite(n2)) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; continue; }
        const float inv = (q[3] < 0.0f ? -1.0f : 1.0f) / std::sqrt(n2);
        for (int k = 0; k < 4; ++k) q[k] *= inv;
    }
}

// Removes splats with non-finite values, zero opacity or degenerate scale; returns how many were
// dropped. Keeps the relative order of the remaining splats (stable, deterministic).
inline uint32_t dropInvalidSplats(SplatCloud& c) {
    const size_t rest = c.restPerSplat();
    uint32_t w = 0;
    for (uint32_t i = 0; i < c.count; ++i) {
        bool ok = c.opacity[i] > 0.0f && std::isfinite(c.opacity[i]);
        for (int k = 0; k < 3 && ok; ++k) {
            const float p = c.position[size_t(i) * 3 + k], s = c.scale[size_t(i) * 3 + k];
            ok = std::isfinite(p) && std::isfinite(s) && s > 0.0f && std::isfinite(c.shDc[size_t(i) * 3 + k]);
        }
        for (size_t j = 0; j < rest && ok; ++j) ok = std::isfinite(c.shRest[size_t(i) * rest + j]);
        if (!ok) continue;
        if (w != i) {
            std::copy_n(&c.position[size_t(i) * 3], 3, &c.position[size_t(w) * 3]);
            std::copy_n(&c.scale[size_t(i) * 3], 3, &c.scale[size_t(w) * 3]);
            std::copy_n(&c.rotation[size_t(i) * 4], 4, &c.rotation[size_t(w) * 4]);
            c.opacity[w] = c.opacity[i];
            std::copy_n(&c.shDc[size_t(i) * 3], 3, &c.shDc[size_t(w) * 3]);
            if (rest) std::copy_n(&c.shRest[size_t(i) * rest], rest, &c.shRest[size_t(w) * rest]);
        }
        ++w;
    }
    const uint32_t dropped = c.count - w;
    if (dropped) {
        c.count = w;
        c.position.resize(size_t(w) * 3); c.scale.resize(size_t(w) * 3); c.rotation.resize(size_t(w) * 4);
        c.opacity.resize(w); c.shDc.resize(size_t(w) * 3); c.shRest.resize(size_t(w) * rest);
    }
    return dropped;
}

} // namespace aiverse::render::splat
