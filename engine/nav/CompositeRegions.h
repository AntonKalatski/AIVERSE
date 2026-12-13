// Ready-made regions for the composite planner (CompositePlanner.h): grid A* / JPS / Theta* on a NavGrid, the
// navigation mesh, circles; and the transitions between regions of a cell grid.
#pragma once
#include <functional>
#include "engine/nav/CircleNavigation.h"
#include "engine/nav/CompositePlanner.h"
#include "engine/nav/GridAnyAngle.h"
#include "engine/nav/GridJumpPoint.h"
#include "engine/nav/GridPathfinding.h"
#include "engine/nav/NavMesh.h"

namespace aiverse::nav {

// Cells <-> world points of a NavGrid: cell (x, y) covers origin + [x, x + 1) * cell along x (world x) and y (world z).
struct CompositeGridFrame {
    Vec2 origin;
    Fixed cell = Fixed::fromInt(1);
    Vec2 center(uint32_t x, uint32_t y) const {
        const Fixed h = cell * Fixed::fromRatio(1, 2);
        return {origin.x + cell * int64_t(x) + h, origin.y + cell * int64_t(y) + h};
    }
    bool cellOf(const NavGrid& g, Vec2 p, uint32_t& c) const {
        const int64_t x = ((p.x - origin.x) / cell).floorInt(), y = ((p.y - origin.y) / cell).floorInt();
        if (x < 0 || y < 0 || x >= int64_t(g.width) || y >= int64_t(g.height)) return false;
        c = uint32_t(y) * g.width + uint32_t(x);
        return true;
    }
};

// Grid algorithms on the cells of a rectangle [x0, x1) x [y0, y1) of a NavGrid. A* stays inside the rectangle;
// JPS and Theta* search the whole grid within the budget. Costs: grid cost (10 per straight step x cell cost)
// scaled to world units.
class CompositeGridRegion final : public CompositeRegion {
public:
    enum Algorithm : uint8_t { AStar, JumpPoint, ThetaStar };
    CompositeGridRegion(const NavGrid& g, CompositeGridFrame frame, Algorithm a, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
        : g_(g), f_(frame), a_(a), x0_(x0), y0_(y0), x1_(x1), y1_(y1) {}
    const char* algorithm() const override { return a_ == AStar ? "grid A*" : a_ == JumpPoint ? "JPS" : "Theta*"; }
    bool contains(uint32_t c) const { const uint32_t x = c % g_.width, y = c / g_.width; return x >= x0_ && x < x1_ && y >= y0_ && y < y1_; }
    bool leg(Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) const override {
        uint32_t ca = 0, cb = 0;
        if (!f_.cellOf(g_, a, ca) || !f_.cellOf(g_, b, cb) || !g_.cost[ca] || !g_.cost[cb]) return false;
        std::vector<uint32_t> cells;
        uint32_t cost = kGridInfinity;
        if (a_ == AStar) {
            const auto p = gridAStar(g_, ca, cb, [&](uint32_t c) { return contains(c); });
            cells = p.cells; cost = p.cost;
        } else if (a_ == JumpPoint) {
            const auto p = gridJumpPointSearch(g_, ca, cb, budget);
            cells = p.cells; cost = p.cost;
        } else {
            const auto p = gridThetaStar(g_, ca, cb, budget);
            cells = p.vertices; cost = p.cost;
        }
        if (cost == kGridInfinity || cells.empty()) return false;
        out.points.clear();
        out.points.push_back(a);
        for (size_t i = 1; i + 1 < cells.size(); ++i) out.points.push_back(f_.center(cells[i] % g_.width, cells[i] / g_.width));
        out.points.push_back(b);
        out.cost = uint32_t(std::min<int64_t>(0x7fffffff, (int64_t(cost) * f_.cell.raw / 10) >> 8));
        return true;
    }
private:
    const NavGrid& g_;
    CompositeGridFrame f_;
    Algorithm a_;
    uint32_t x0_, y0_, x1_, y1_;
};

// Navigation-mesh legs (Mesh::findPath with the region's query; budget caps maxVisits).
class CompositeMeshRegion final : public CompositeRegion {
public:
    CompositeMeshRegion(const Mesh& m, Query q = {}) : m_(m), q_(q) {}
    const char* algorithm() const override { return "navmesh"; }
    bool leg(Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) const override {
        Query q = q_;
        q.maxVisits = std::min<size_t>(q.maxVisits, budget);
        std::vector<Vec3> pts;
        if (!m_.findPath({a.x, Fixed{}, a.y}, {b.x, Fixed{}, b.y}, q, pts) || pts.empty()) return false;
        out.points.clear();
        out.points.push_back(a);
        for (size_t i = 1; i + 1 < pts.size(); ++i) out.points.push_back(pts[i].xz());
        out.points.push_back(b);
        out.cost = 0;
        return true;
    }
private:
    const Mesh& m_;
    Query q_;
};

// Circles legs (CircleNavigation::findPath); arcs become points every 1/arcSegments turn.
class CompositeCircleRegion final : public CompositeRegion {
public:
    explicit CompositeCircleRegion(const CircleNavigation& nav, uint32_t arcSegments = 16) : nav_(nav), seg_(arcSegments ? arcSegments : 16) {}
    const char* algorithm() const override { return "circles"; }
    bool leg(Vec2 a, Vec2 b, uint32_t budget, CompositeLeg& out) const override {
        const CircleRoute r = nav_.findPath(a, b, budget);
        if (!r.reached) return false;
        out.points.assign(1, a);
        for (const auto& st : r.steps) {
            if (st.circle != kCircleNone) {
                const NavCircle& c = nav_.circles()[st.circle];
                const Fixed a0 = fxAtan2Turns(st.from.y - c.c.y, st.from.x - c.c.x), a1 = fxAtan2Turns(st.to.y - c.c.y, st.to.x - c.c.x);
                Fixed d = st.ccw ? a1 - a0 : a0 - a1;
                if (d.raw < 0) d = d + Fixed::fromInt(1);
                const int64_t n = (d * int64_t(seg_)).floorInt();
                for (int64_t k = 1; k <= n; ++k) {
                    const Fixed t = Fixed::fromRatio(k, int64_t(seg_));
                    if (t >= d) break;
                    const Fixed ang = st.ccw ? a0 + t : a0 - t;
                    out.points.push_back({c.c.x + c.r * fxCosTurns(ang), c.c.y + c.r * fxSinTurns(ang)});
                }
            }
            out.points.push_back(st.to);
        }
        out.cost = r.cost;
        return true;
    }
private:
    const CircleNavigation& nav_;
    uint32_t seg_;
};

// Transitions between the regions of a cell grid (HPA* entrances): every maximal run of cell pairs that can step
// across a border between two regions gets one crossing at its middle, or two at its ends when it is at least
// `split` long. regionOf(cell) gives the region of a cell, step(a, b) whether a <-> b can be crossed.
inline std::vector<CompositeTransition> compositeGridTransitions(uint32_t w, uint32_t h, const CompositeGridFrame& f,
                                                                 const std::function<uint32_t(uint32_t)>& regionOf,
                                                                 const std::function<bool(uint32_t, uint32_t)>& step, uint32_t split = 6) {
    std::vector<CompositeTransition> out;
    auto emit = [&](uint32_t a, uint32_t b) {
        out.push_back({regionOf(a), regionOf(b), f.center(a % w, a / w), f.center(b % w, b / w), 0});
    };
    // east borders (a = (x, y), b = (x + 1, y)) scanned along y, then south borders scanned along x
    for (int pass = 0; pass < 2; ++pass) {
        const uint32_t outer = pass == 0 ? (w ? w - 1 : 0) : (h ? h - 1 : 0), inner = pass == 0 ? h : w;
        for (uint32_t o = 0; o < outer; ++o) {
            uint32_t runStart = 0, ra = kCompositeNone, rb = kCompositeNone;
            bool inRun = false;
            auto cellsAt = [&](uint32_t i, uint32_t& a, uint32_t& b) {
                a = pass == 0 ? i * w + o : o * w + i;
                b = pass == 0 ? a + 1 : a + w;
            };
            auto flush = [&](uint32_t end) {   // run [runStart, end)
                const uint32_t len = end - runStart;
                uint32_t a = 0, b = 0;
                if (len >= split) {
                    cellsAt(runStart, a, b); emit(a, b);
                    cellsAt(end - 1, a, b); emit(a, b);
                } else { cellsAt(runStart + (len - 1) / 2, a, b); emit(a, b); }
            };
            for (uint32_t i = 0; i <= inner; ++i) {
                uint32_t a = 0, b = 0;
                bool ok = false;
                uint32_t xa = kCompositeNone, xb = kCompositeNone;
                if (i < inner) {
                    cellsAt(i, a, b);
                    xa = regionOf(a); xb = regionOf(b);
                    ok = xa != xb && xa != kCompositeNone && xb != kCompositeNone && step(a, b);
                }
                if (inRun && (!ok || xa != ra || xb != rb)) { flush(i); inRun = false; }
                if (ok && !inRun) { inRun = true; runStart = i; ra = xa; rb = xb; }
            }
        }
    }
    return out;
}

} // namespace aiverse::nav
