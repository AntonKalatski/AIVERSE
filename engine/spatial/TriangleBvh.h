// SPATIUM float triangle BVH: binned SAH build (12 bins, leaves <= 4), closest-hit and any-hit
// ray queries with an optional per-triangle alpha test. World-space triangles, built once, read-only
// after (safe to share between threads). Former engine/bake/Bvh (light baker); the baker and VIVID
// garment visibility use it. Hits count only for t in (tmin, tmax).
#pragma once
#include "engine/render/Math3D.h"
#include "SpatialPredicates.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace aiverse::spatial {

using render::float3;

struct TriangleBvhTri { float3 v0, e1, e2; uint32_t id; };   // id = caller's triangle index

struct TriangleBvhHit { float t = 0, u = 0, v = 0; uint32_t tri = UINT32_MAX; bool backface = false; };

class TriangleBvh {
public:
    // `alphaTest(id, u, v)` returns true when the surface is present there (alpha-tested materials);
    // `masked[id]` says which triangles need it.
    void build(std::vector<TriangleBvhTri> tris);
    void setAlphaTest(std::vector<uint8_t> masked, std::function<bool(uint32_t, float, float)> test) {
        masked_ = std::move(masked); alphaTest_ = std::move(test);
    }
    bool intersect(float3 org, float3 dir, float tmax, TriangleBvhHit& hit, float tmin = 0) const;   // closest
    bool occluded(float3 org, float3 dir, float tmax, float tmin = 0) const;                         // any
    size_t triangles() const { return tris_.size(); }
    size_t nodes() const { return nodes_.size(); }

private:
    struct Node { float bmin[3], bmax[3]; uint32_t first = 0, count = 0; };   // count 0: inner, first = left child (right = left + 1)
    template <bool Any> bool trace(float3 org, float3 dir, float tmin, float tmax, TriangleBvhHit* hit) const;
    std::vector<Node> nodes_;
    std::vector<TriangleBvhTri> tris_;
    std::vector<uint8_t> masked_;
    std::function<bool(uint32_t, float, float)> alphaTest_;
};

namespace triangle_bvh_detail {
struct Box {
    float3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    void add(float3 p) { mn = render::min3(mn, p); mx = render::max3(mx, p); }
    void add(const Box& b) { mn = render::min3(mn, b.mn); mx = render::max3(mx, b.mx); }
    float area() const {
        if (mx.x < mn.x) return 0;
        const float3 d = mx - mn;
        return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
    }
};
inline float axis(float3 v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }
struct Ref { Box box; float3 c; uint32_t tri; };
constexpr int kBins = 12, kLeaf = 4;
} // namespace triangle_bvh_detail

inline void TriangleBvh::build(std::vector<TriangleBvhTri> tris) {
    using namespace triangle_bvh_detail;
    tris_ = std::move(tris);
    nodes_.clear();
    if (tris_.empty()) return;
    std::vector<Ref> refs(tris_.size());
    for (size_t i = 0; i < tris_.size(); ++i) {
        const auto& t = tris_[i];
        Ref& r = refs[i];
        r.box.add(t.v0); r.box.add(t.v0 + t.e1); r.box.add(t.v0 + t.e2);
        r.c = (r.box.mn + r.box.mx) * 0.5f;
        r.tri = uint32_t(i);
    }
    nodes_.reserve(tris_.size() * 2);
    struct Task { uint32_t node, begin, end; };
    std::vector<Task> stack;
    nodes_.push_back({});
    stack.push_back({0, 0, uint32_t(refs.size())});
    while (!stack.empty()) {
        const Task task = stack.back(); stack.pop_back();
        Box box, cbox;
        for (uint32_t i = task.begin; i < task.end; ++i) { box.add(refs[i].box); cbox.add(refs[i].c); }
        Node& node = nodes_[task.node];
        node.bmin[0] = box.mn.x; node.bmin[1] = box.mn.y; node.bmin[2] = box.mn.z;
        node.bmax[0] = box.mx.x; node.bmax[1] = box.mx.y; node.bmax[2] = box.mx.z;
        const uint32_t n = task.end - task.begin;
        int bestAxis = -1, bestSplit = 0;
        float bestCost = float(n);   // leaf cost (intersection = 1, traversal = 1 relative to area)
        if (n > uint32_t(kLeaf)) {
            for (int a = 0; a < 3; ++a) {
                const float lo = axis(cbox.mn, a), hi = axis(cbox.mx, a);
                if (hi - lo < 1e-9f) continue;
                Box bins[kBins]; uint32_t cnt[kBins] = {};
                const float k = float(kBins) / (hi - lo);
                for (uint32_t i = task.begin; i < task.end; ++i) {
                    const int b = std::min(kBins - 1, int((axis(refs[i].c, a) - lo) * k));
                    bins[b].add(refs[i].box); ++cnt[b];
                }
                float rightArea[kBins]; uint32_t rightCnt[kBins];
                Box acc; uint32_t c = 0;
                for (int b = kBins - 1; b > 0; --b) { acc.add(bins[b]); c += cnt[b]; rightArea[b] = acc.area(); rightCnt[b] = c; }
                Box left; uint32_t lc = 0;
                const float inv = 1.0f / std::max(box.area(), 1e-20f);
                for (int b = 0; b < kBins - 1; ++b) {
                    left.add(bins[b]); lc += cnt[b];
                    if (!lc || !rightCnt[b + 1]) continue;
                    const float cost = 0.5f + (left.area() * float(lc) + rightArea[b + 1] * float(rightCnt[b + 1])) * inv;
                    if (cost < bestCost) { bestCost = cost; bestAxis = a; bestSplit = b; }
                }
            }
        }
        uint32_t mid = 0;
        if (bestAxis >= 0) {
            const float lo = axis(cbox.mn, bestAxis), k = float(kBins) / (axis(cbox.mx, bestAxis) - lo);
            auto it = std::partition(refs.begin() + task.begin, refs.begin() + task.end, [&](const Ref& r) {
                return std::min(kBins - 1, int((axis(r.c, bestAxis) - lo) * k)) <= bestSplit;
            });
            mid = uint32_t(it - refs.begin());
        } else if (n > 64) {   // degenerate centroids, too many for one leaf: median split
            mid = task.begin + n / 2;
        }
        if (mid <= task.begin || mid >= task.end) {
            node.first = task.begin; node.count = n;
            continue;
        }
        const uint32_t left = uint32_t(nodes_.size());
        nodes_.push_back({}); nodes_.push_back({});
        nodes_[task.node].first = left; nodes_[task.node].count = 0;
        stack.push_back({left + 1, mid, task.end});
        stack.push_back({left, task.begin, mid});
    }
    // leaves index tris_ directly: reorder the triangles by reference order
    std::vector<TriangleBvhTri> ordered(tris_.size());
    for (size_t i = 0; i < refs.size(); ++i) ordered[i] = tris_[refs[i].tri];
    tris_ = std::move(ordered);
}

template <bool Any> bool TriangleBvh::trace(float3 org, float3 dir, float tmin, float tmax, TriangleBvhHit* hit) const {
    if (nodes_.empty()) return false;
    const auto inv = rayAabbFlooredInverse(
        std::array<float,3>{dir.x,dir.y,dir.z},1e-12f);
    const std::array<float,3> o{org.x,org.y,org.z};
    uint32_t stack[64]; int sp = 0;
    stack[sp++] = 0;
    bool found = false;
    float best = tmax;
    auto slab = [&](const Node& n, float& tn) {
        return rayAabbReciprocal(n.bmin,n.bmax,o,inv,best,1.0000004f,tn);
    };
    while (sp > 0) {
        const Node& n = nodes_[stack[--sp]];
        if (n.count) {
            for (uint32_t i = n.first; i < n.first + n.count; ++i) {
                const TriangleBvhTri& t = tris_[i];
                const float3 p = render::cross(dir, t.e2);
                const float det = render::dot(t.e1, p);
                if (std::fabs(det) < 1e-12f) continue;
                const float id = 1.0f / det;
                const float3 s = org - t.v0;
                const float u = render::dot(s, p) * id;
                if (u < 0 || u > 1) continue;
                const float3 q = render::cross(s, t.e1);
                const float v = render::dot(dir, q) * id;
                if (v < 0 || u + v > 1) continue;
                const float tt = render::dot(t.e2, q) * id;
                if (tt <= tmin || tt >= best) continue;
                if (!masked_.empty() && t.id < masked_.size() && masked_[t.id] && alphaTest_ && !alphaTest_(t.id, u, v)) continue;
                if constexpr (Any) return true;
                best = tt; found = true;
                hit->t = tt; hit->u = u; hit->v = v; hit->tri = t.id; hit->backface = det < 0;
            }
            continue;
        }
        float ta, tb;
        const bool ha = slab(nodes_[n.first], ta), hb = slab(nodes_[n.first + 1], tb);
        if (ha && hb) {
            if (sp > 62) continue;   // pathological depth: skip (never with SAH on real scenes)
            if (ta < tb) { stack[sp++] = n.first + 1; stack[sp++] = n.first; }
            else { stack[sp++] = n.first; stack[sp++] = n.first + 1; }
        } else if (ha) { if (sp < 64) stack[sp++] = n.first; }
        else if (hb) { if (sp < 64) stack[sp++] = n.first + 1; }
    }
    return found;
}

inline bool TriangleBvh::intersect(float3 org, float3 dir, float tmax, TriangleBvhHit& hit, float tmin) const { return trace<false>(org, dir, tmin, tmax, &hit); }
inline bool TriangleBvh::occluded(float3 org, float3 dir, float tmax, float tmin) const { return trace<true>(org, dir, tmin, tmax, nullptr); }

} // namespace aiverse::spatial
