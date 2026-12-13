// Modeling library: sculpt brushes (docs/modeling.md, "Sculpting"). Header-only CPU reference shared with its GPU twin
// (GpuSculpt.h, catalog modeling.sculpt, Tolerance).
//
// A stroke is a polyline of surface points in node-local coordinates (position, surface normal, pen pressure). It is
// expanded into dabs spaced `spacing * radius` apart (sculptDabs); symmetry mirrors every dab across the chosen local
// planes (x = 0, y = 0, z = 0). Each dab moves the welded vertices of MeshTopology (MeshOps.h) inside its radius:
//   weight w = strength * pressure * (1 - (d / r)^2)^2 * (1 - mask)
//   push / pull : p += n * (-/+ w * r * 0.1)          ("вдавить" / "вытянуть", along the dab's surface normal)
//   smooth      : p += w * (mean(neighbours) - p)   (Jacobi, reads the previous dab's positions)
//   flatten     : p -= n * dot(p - c, n) * w        (towards the dab's tangent plane)
//   mask        : mask = clamp(mask +/- w', 0, 1)   (w' without the (1 - mask) factor; erase subtracts)
//   mask invert / clear: every vertex, mask = 1 - mask / 0
// Mirrored dabs split the mesh at the symmetry planes, so each vertex is moved by exactly one dab of a mirrored set.
// Vertex state is float4 (xyz position, w mask). Authoring geometry, not simulation state: float, tolerance-verified.
#pragma once
#include "MeshOps.h"
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::modeling {

enum class SculptBrush : uint32_t { Draw = 0, Smooth = 1, Flatten = 2, Mask = 3, MaskInvert = 4, MaskClear = 5 };

struct SculptDab {
    render::float3 center{}, normal{0, 1, 0};
    float radius = .1f, strength = .5f;   // strength already multiplied by pressure
    float sign = 1;                       // draw: +1 pull, -1 push; mask: +1 paint, -1 erase
    SculptBrush brush = SculptBrush::Draw;
    // Symmetry clip per axis (bits 2k..2k+1 for axis k): 0 none, 1 keep p >= 0, 2 keep p < 0.
    uint32_t clip = 0;
};

struct SculptPoint {
    render::float3 position{}, normal{0, 1, 0};
    float pressure = 1;
};
struct SculptStroke {
    SculptBrush brush = SculptBrush::Draw;
    float sign = 1, radius = .1f, strength = .5f, spacing = .25f;
    uint32_t symmetry = 0;   // bit 0 x, bit 1 y, bit 2 z
    std::vector<SculptPoint> points;
};

inline constexpr size_t kSculptMaxDabs = 65536;
inline constexpr double kSculptMaxWork = 5e8;   // welded vertices x dabs per sculpt modifier

namespace sculpt_detail {
inline render::float3 mix3(render::float3 a, render::float3 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
inline render::float3 unit(render::float3 v) { return render::length(v) > 1e-12f ? render::normalize(v) : render::float3{0, 1, 0}; }
inline float axis(render::float3 v, int k) { return k == 0 ? v.x : k == 1 ? v.y : v.z; }
inline void negateAxis(render::float3& v, int k) { (k == 0 ? v.x : k == 1 ? v.y : v.z) = -axis(v, k); }
} // namespace sculpt_detail

// Dabs of one stroke in application order: for each placed dab the original, then its mirror images in increasing
// mirror-mask order. Global brushes (mask invert / clear) give one dab and ignore points and symmetry.
inline std::vector<SculptDab> sculptDabs(const SculptStroke& s) {
    using namespace sculpt_detail;
    std::vector<SculptDab> out;
    if (s.brush == SculptBrush::MaskInvert || s.brush == SculptBrush::MaskClear) {
        SculptDab d;
        d.brush = s.brush;
        out.push_back(d);
        return out;
    }
    if (s.points.empty()) return out;
    std::vector<SculptPoint> placed;
    const float step = std::max(1e-6f, s.spacing * s.radius);
    placed.push_back(s.points[0]);
    float carry = 0;   // distance walked since the last placed dab
    for (size_t i = 1; i < s.points.size(); ++i) {
        const auto& a = s.points[i - 1];
        const auto& b = s.points[i];
        const float len = render::length(b.position - a.position);
        const float first = step - carry;   // distance along this segment of the next dab
        int k = 0;
        // k-th dab at first + k * step; the 1e-4 step slack keeps dabs that land on a point despite rounding.
        for (; first + float(k) * step <= len + 1e-4f * step; ++k) {
            const float at = first + float(k) * step;
            const float t = len > 0 ? std::min(1.f, at / len) : 0;
            placed.push_back({mix3(a.position, b.position, t), unit(mix3(a.normal, b.normal, t)), a.pressure + (b.pressure - a.pressure) * t});
        }
        carry = k ? std::max(0.f, len - (first + float(k - 1) * step)) : carry + len;
    }
    for (const auto& p : placed) {
        SculptDab base;
        base.brush = s.brush;
        base.sign = s.sign;
        base.radius = s.radius;
        base.strength = s.strength * std::clamp(p.pressure, 0.f, 1.f);
        base.center = p.position;
        base.normal = unit(p.normal);
        for (uint32_t mirror = 0; mirror < 8; ++mirror) {
            if ((mirror & ~s.symmetry) != 0) continue;
            SculptDab d = base;
            for (int k = 0; k < 3; ++k) {
                if (!(s.symmetry & (1u << k))) continue;
                const bool positive = axis(base.center, k) >= 0;
                const bool flipped = (mirror & (1u << k)) != 0;
                if (flipped) { negateAxis(d.center, k); negateAxis(d.normal, k); }
                d.clip |= ((positive != flipped) ? 1u : 2u) << (2 * k);
            }
            out.push_back(d);
        }
    }
    return out;
}

// One dab over every welded vertex: in -> out (both n entries; out may not alias in).
inline void sculptDab(const MeshTopology& t, const std::vector<render::float4>& in, std::vector<render::float4>& out, const SculptDab& d) {
    const size_t n = in.size();
    out.resize(n);
    const float r = d.radius, r2 = r * r;
    for (size_t u = 0; u < n; ++u) {
        render::float4 v = in[u];
        out[u] = v;
        if (d.brush == SculptBrush::MaskInvert) { out[u].w = 1.f - v.w; continue; }
        if (d.brush == SculptBrush::MaskClear) { out[u].w = 0.f; continue; }
        bool keep = true;
        for (int k = 0; k < 3; ++k) {
            const uint32_t c = (d.clip >> (2 * k)) & 3u;
            const float pk = k == 0 ? v.x : k == 1 ? v.y : v.z;
            if ((c == 1u && !(pk >= 0.f)) || (c == 2u && !(pk < 0.f))) keep = false;
        }
        if (!keep) continue;
        const float dx = v.x - d.center.x, dy = v.y - d.center.y, dz = v.z - d.center.z;
        const float dd = dx * dx + dy * dy + dz * dz;
        if (!(dd < r2)) continue;
        const float q = 1.f - dd / r2;
        const float f = d.strength * q * q;
        if (d.brush == SculptBrush::Mask) {
            out[u].w = std::clamp(v.w + d.sign * f, 0.f, 1.f);
            continue;
        }
        const float w = f * (1.f - v.w);
        if (d.brush == SculptBrush::Draw) {
            const float m = d.sign * w * r * .1f;
            out[u] = {v.x + d.normal.x * m, v.y + d.normal.y * m, v.z + d.normal.z * m, v.w};
        } else if (d.brush == SculptBrush::Flatten) {
            const float h = (dx * d.normal.x + dy * d.normal.y + dz * d.normal.z) * w;
            out[u] = {v.x - d.normal.x * h, v.y - d.normal.y * h, v.z - d.normal.z * h, v.w};
        } else {   // Smooth
            const uint32_t b = t.offsets[u], e = t.offsets[u + 1];
            if (b == e) continue;
            float sx = 0, sy = 0, sz = 0;
            for (uint32_t k = b; k < e; ++k) {
                const auto& q4 = in[t.neighbors[k]];
                sx = sx + q4.x; sy = sy + q4.y; sz = sz + q4.z;
            }
            const float inv = 1.f / float(e - b);
            out[u] = {v.x + w * (sx * inv - v.x), v.y + w * (sy * inv - v.y), v.z + w * (sz * inv - v.z), v.w};
        }
    }
}

// Packs welded positions with a zero mask.
inline std::vector<render::float4> sculptState(const std::vector<render::float3>& p) {
    std::vector<render::float4> out(p.size());
    for (size_t i = 0; i < p.size(); ++i) out[i] = {p[i].x, p[i].y, p[i].z, 0.f};
    return out;
}

// Applies dabs in order (ping-pong); returns the final state.
inline std::vector<render::float4> sculptApply(const MeshTopology& t, std::vector<render::float4> state, const std::vector<SculptDab>& dabs) {
    std::vector<render::float4> next(state.size());
    for (const auto& d : dabs) {
        sculptDab(t, state, next, d);
        state.swap(next);
    }
    return state;
}

} // namespace aiverse::modeling
