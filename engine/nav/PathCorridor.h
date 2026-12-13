// Path corridor following on nav::Mesh (NAV stage 2c, docs/nav.md "Corridor following").
//
// Detour dtPathCorridor ideas on the rectangle mesh: the corridor is the rectangle list of a Mesh::findRoute
// route with the portal used to enter each rectangle (Route::via) and its off-mesh link steps.
//  - corners():           funnel of the current walk leg (until the next link takeoff or the target), the same
//                         points as findPath over that stretch; the last corner says "end" or "link".
//  - movePosition():      moveAlongSurface (walk with wall slide) and Detour's "merge start moved": the corridor
//                         always starts at the agent's rectangle, local corrections never need a new search.
//  - optimizeVisibility(): raycast toward a corner further ahead; a clear ray shortcuts the corridor start.
//  - linkReady() / completeLink(): off-mesh links on the corridor (jumps, ladders, teleports); MeshLinkTravel
//                         moves the agent over the link in fixed ticks.
//  - smoothPath():        corner cutting (Chaikin) kept only where the cut stays on the mesh.
// Fixed point, fixed order: deterministic; GpuNavCorridor.h has the GPU twins (raycast / move, smoothing).
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "engine/nav/NavMesh.h"

namespace aiverse::nav {

inline constexpr uint32_t kCornerEnd = 1u, kCornerLink = 2u;
struct CorridorCorner { Vec3 pos; uint32_t flags = 0; uint32_t link = Mesh::kNone; };
struct MeshLinkUse { uint32_t link = Mesh::kNone; bool reverse = false; Vec3 from, to; };

class PathCorridor {
public:
    static constexpr uint32_t kNone = Mesh::kNone;

    bool plan(const Mesh& m, Vec3 from, Vec3 to, const Query& q) {
        Route r;
        clear();
        if (!m.findRoute(from, to, q, r)) return false;
        rects_ = std::move(r.corridor);
        via_ = std::move(r.via);
        pos_ = from; target_ = to; revision_ = m.revision();
        return !rects_.empty();
    }
    void clear() { rects_.clear(); via_.clear(); revision_ = 0; }
    bool empty() const { return rects_.empty(); }
    // The mesh changed (tiled rebuild): rectangle ids are stale, plan again from position().
    bool valid(const Mesh& m) const { return !rects_.empty() && revision_ == m.revision(); }
    const std::vector<uint32_t>& rects() const { return rects_; }
    const std::vector<uint32_t>& via() const { return via_; }
    Vec3 position() const { return pos_; }
    Vec3 target() const { return target_; }

    // Rectangles of the current walk leg: [0, legEnd()); rects_[legEnd()] (if any) is a link landing.
    size_t legEnd() const {
        for (size_t k = 1; k < via_.size(); ++k) if (via_[k] & kRouteViaLink) return k;
        return rects_.size();
    }
    bool linkAhead(const Mesh& m, MeshLinkUse& out) const {
        const size_t k = legEnd();
        if (k >= rects_.size()) return false;
        const uint32_t v = via_[k];
        out.link = v & 0x3fffffffu; out.reverse = (v >> 30) & 1u;
        const MeshLink& l = m.links()[out.link];
        out.from = out.reverse ? l.to : l.from; out.to = out.reverse ? l.from : l.to;
        return true;
    }
    // End of the current walk leg: the next link's takeoff, else the target.
    Vec3 legTarget(const Mesh& m) const { MeshLinkUse u; return linkAhead(m, u) ? u.from : target_; }

    // Corners after the position: at most maxCorners, corners within minDist of the position skipped (not the last).
    void corners(const Mesh& m, Fixed margin, std::vector<CorridorCorner>& out, size_t maxCorners = 8, Fixed minDist = Fixed::fromRatio(1, 100)) const {
        out.clear();
        if (rects_.empty()) return;
        MeshLinkUse u;
        const bool link = linkAhead(m, u);
        std::vector<Vec3> pts;
        m.corridorPoints(pos_, link ? u.from : target_, rects_.data(), via_.data(), legEnd(), margin, pts);
        for (size_t i = 1; i < pts.size() && out.size() < maxCorners; ++i) {
            const bool last = i + 1 == pts.size();
            if (!last && (pts[i] - pos_).xz().length() <= minDist) continue;
            CorridorCorner c{pts[i], 0, kNone};
            if (last) { c.flags = link ? kCornerLink : kCornerEnd; c.link = link ? u.link : kNone; }
            out.push_back(c);
        }
    }

    // Move toward `want` over the surface (slides along walls); the corridor start follows the agent.
    bool movePosition(const Mesh& m, Vec3 want) {
        if (rects_.empty()) return false;
        std::vector<uint32_t> visited, rv;
        Vec2 res;
        m.moveAlongSurface(rects_[0], pos_.xz(), want.xz(), res, &visited, &rv);
        if (!mergeStartMoved(m, visited, rv)) return false;
        pos_ = {res.x, m.surfaceY(rects_[0], res), res.y};
        return true;
    }
    // Shortcut the corridor start when the straight walk to `next` (clamped to `range`) is clear.
    bool optimizeVisibility(const Mesh& m, Vec3 next, Fixed range) {
        if (rects_.size() < 2) return false;
        Vec2 goal = next.xz();
        const Vec2 d = goal - pos_.xz();
        const Fixed len = d.length();
        if (len > range && len.raw > 0) goal = pos_.xz() + d * (range / len);
        std::vector<uint32_t> visited, rv;
        const auto h = m.raycast(rects_[0], pos_.xz(), goal, &visited, &rv);
        if (!h.reached || visited.size() < 2) return false;
        return mergeStartShortcut(visited, rv);
    }
    // The agent stands in the takeoff rectangle within `radius` of the next link's takeoff.
    bool linkReady(const Mesh& m, Fixed radius, MeshLinkUse& out) const {
        if (legEnd() != 1 || !linkAhead(m, out)) return false;
        return (out.from - pos_).xz().length() <= radius;
    }
    // The link was traversed: the agent stands at its landing, the corridor continues from the landing rectangle.
    bool completeLink(const Mesh& m) {
        MeshLinkUse u;
        if (legEnd() != 1 || !linkAhead(m, u)) return false;
        rects_.erase(rects_.begin());
        via_.erase(via_.begin());
        via_[0] = kNone;
        pos_ = u.to;
        return true;
    }

private:
    // Detour dtMergeCorridorStartMoved, limited to the walk leg.
    bool mergeStartMoved(const Mesh& m, const std::vector<uint32_t>& visited, const std::vector<uint32_t>& rv) {
        const size_t L = legEnd();
        long fp = -1, fv = -1;
        for (long i = long(L) - 1; i >= 0 && fp < 0; --i)
            for (long j = long(visited.size()) - 1; j >= 0; --j)
                if (rects_[size_t(i)] == visited[size_t(j)]) { fp = i; fv = j; }
        if (fp < 0) return false;
        std::vector<uint32_t> nr, nv;
        for (long k = long(visited.size()) - 1; k >= fv; --k) {
            nr.push_back(visited[size_t(k)]);
            if (k == long(visited.size()) - 1) { nv.push_back(kNone); continue; }
            const uint32_t back = m.reversePortal(visited[size_t(k) + 1], visited[size_t(k)], rv[size_t(k) + 1]);
            if (back == kNone) { revision_ = 0; return false; }
            nv.push_back(back);
        }
        nr.insert(nr.end(), rects_.begin() + fp + 1, rects_.end());
        nv.insert(nv.end(), via_.begin() + fp + 1, via_.end());
        rects_.swap(nr); via_.swap(nv);
        // the agent may now border a rectangle further along the leg (it cut a corner): enter it directly
        const size_t L2 = legEnd();
        const auto& ps = m.portals(rects_[0]);
        for (size_t k = L2; k-- > 2;) {
            uint32_t pick = kNone;
            for (uint32_t i = 0; i < ps.size() && pick == kNone; ++i)
                if (m.idOf(ps[i].tile, ps[i].rect) == rects_[k]) pick = i;
            if (pick == kNone) continue;
            rects_.erase(rects_.begin() + 1, rects_.begin() + long(k));
            via_.erase(via_.begin() + 1, via_.begin() + long(k));
            via_[1] = pick;
            break;
        }
        return true;
    }
    // Detour dtMergeCorridorStartShortcut, limited to the walk leg.
    bool mergeStartShortcut(const std::vector<uint32_t>& visited, const std::vector<uint32_t>& rv) {
        const size_t L = legEnd();
        long fp = -1, fv = -1;
        for (long i = long(L) - 1; i >= 0 && fp < 0; --i)
            for (long j = long(visited.size()) - 1; j >= 0; --j)
                if (rects_[size_t(i)] == visited[size_t(j)]) { fp = i; fv = j; }
        if (fp < 0 || fv <= 0) return false;
        std::vector<uint32_t> nr(visited.begin(), visited.begin() + fv), nv(rv.begin(), rv.begin() + fv);
        nr.insert(nr.end(), rects_.begin() + fp, rects_.end());
        nv.push_back(rv[size_t(fv)]);
        nv.insert(nv.end(), via_.begin() + fp + 1, via_.end());
        rects_.swap(nr); via_.swap(nv);
        return true;
    }
    std::vector<uint32_t> rects_, via_;
    Vec3 pos_, target_;
    uint64_t revision_ = 0;
};

// Moves an agent over an off-mesh link in whole ticks: straight from takeoff to landing at `speed` per tick
// (teleports: cost-free links with speed 0 land in one tick).
struct MeshLinkTravel {
    MeshLinkUse use;
    uint32_t ticks = 1, tick = 0;
    Vec3 at;
    bool done() const { return tick >= ticks; }
};
inline MeshLinkTravel beginMeshLink(const MeshLinkUse& u, Fixed speedPerTick) {
    MeshLinkTravel t;
    t.use = u; t.at = u.from;
    const Fixed len = (u.to - u.from).length();
    if (speedPerTick.raw > 0 && len.raw > 0) {
        const int64_t n = (len.raw + speedPerTick.raw - 1) / speedPerTick.raw;
        t.ticks = uint32_t(std::clamp<int64_t>(n, 1, 1 << 20));
    }
    return t;
}
inline Vec3 stepMeshLink(MeshLinkTravel& t) {
    if (t.done()) return t.at;
    ++t.tick;
    t.at = t.tick >= t.ticks ? t.use.to : t.use.from + (t.use.to - t.use.from) * Fixed::fromRatio(int64_t(t.tick), int64_t(t.ticks));
    return t.at;
}

// Corner cutting on the mesh: every interior corner p is replaced by p + (prev - p) / 4 and p + (next - p) / 4
// when the cut segment is clear (raycast from the rectangle of the previous output point), per iteration.
// An iteration whose final segment is not clear is dropped and smoothing stops.
// `start` is the rectangle of pts[0]. Points stay 2D (xz); heights come from Mesh::surfaceY.
inline std::vector<Vec2> smoothPath(const Mesh& m, uint32_t start, const std::vector<Vec2>& pts, uint32_t iterations) {
    std::vector<Vec2> cur = pts;
    const Fixed four = Fixed::fromInt(4);
    for (uint32_t it = 0; it < iterations && cur.size() > 2; ++it) {
        std::vector<Vec2> out{cur[0]};
        uint32_t rect = start;
        bool ok = true;
        auto walk = [&](Vec2 to) {
            const auto h = m.raycast(rect, out.back(), to);
            if (!h.reached) return false;
            rect = h.rect;
            return true;
        };
        for (size_t i = 1; i + 1 < cur.size() && ok; ++i) {
            const Vec2 p = cur[i];
            const Vec2 a = p + (cur[i - 1] - p) / four, b = p + (cur[i + 1] - p) / four;
            const uint32_t keep = rect;
            if (walk(a)) {
                out.push_back(a);
                if (walk(b)) { out.push_back(b); continue; }
                out.pop_back();
            }
            rect = keep;
            if (!walk(p)) ok = false;   // the input segment itself left the mesh: stop smoothing
            out.push_back(p);
        }
        // the last segment too: a raycast from the rectangle the walk ended in can differ from the input's
        if (!ok || !walk(cur.back())) break;
        out.push_back(cur.back());
        cur.swap(out);
    }
    return cur;
}

} // namespace aiverse::nav
