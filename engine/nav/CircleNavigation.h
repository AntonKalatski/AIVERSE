// Circles algorithm: shortest paths among circular obstacles (NAV, docs/nav.md "Circles").
//
// Tangent visibility graph: obstacles are circles grown by the agent radius. Nodes are tangent points (four
// bitangents per circle pair, two tangents from every free point: path ends and off-mesh link ends) and the free
// points; edges are the straight tangent segments that cross no circle and the arcs between neighbouring tangent
// points of one circle that no other circle covers. The shortest path hugs obstacles exactly (straight runs and
// arcs), any angle; A* over the graph with the link-aware bound of GridLinks.h, off-mesh links as extra edges.
//
// Everything is computed on fixed tables (slot per candidate), so the GPU twin (GpuCircleNavigation.h) fills the
// same tables bit for bit: Fixed sqrt, CORDIC atan2 in turns (FixedMath.h), integer graph costs in 1/256 units
// (straight and arc lengths rounded up, heuristic rounded down: admissible).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include "engine/nav/GraphSearch.h"
#include "engine/nav/GridLinks.h"

namespace aiverse::nav {

struct NavCircle { Vec2 c; Fixed r; };
struct CircleLink { Vec2 from, to; Fixed cost; bool bidirectional = false, enabled = true; };   // cost 0: straight length
struct CircleNavConfig {
    Fixed agentRadius;
    Fixed skin = Fixed::fromRatio(1, 64);   // a point or segment closer than R - skin to a centre is inside
};
inline constexpr uint32_t kCircleNone = 0xffffffffu;
inline constexpr int64_t kCircleTwoPiRaw = 411775;   // 2 pi in Q16 (rounded)
inline constexpr uint32_t kCircleMaxCircles = 256, kCircleMaxPoints = 64;

// Candidate tables (the layout the GPU twin fills).
//  pair candidate c = pairIndex(i, j) * 4 + kind (i < j; kind 0/1 outer +/-, 2/3 inner +/-): nodes 2c (on i), 2c + 1 (on j)
//  point candidate t = (p * n + i) * 2 + kind: node pointNodeBase + t on circle i, segment from free point p
//  free point p: node freeBase + p; point-point segment pp = pairIndex over points
struct CircleTables {
    uint32_t n = 0, m = 0;
    uint32_t pairs() const { return n * (n - 1) / 2; }
    uint32_t pointNodeBase() const { return 8 * pairs(); }
    uint32_t freeBase() const { return pointNodeBase() + 2 * n * m; }
    uint32_t nodeCount() const { return freeBase() + m; }
    uint32_t pointSegBase() const { return 4 * pairs(); }
    uint32_t freeSegBase() const { return pointSegBase() + 2 * n * m; }
    uint32_t segCount() const { return freeSegBase() + m * (m - 1) / 2; }
    std::vector<NavCircle> circles;                  // grown by the agent radius
    std::vector<Vec2> points;
    std::vector<Vec2> pos;                           // per node slot
    std::vector<Fixed> angle;                        // turns in (-0.5, 0.5] around its circle
    std::vector<uint32_t> circle;                    // kCircleNone: free point
    std::vector<uint8_t> valid;
    std::vector<uint32_t> segCost;                   // per straight candidate, 0 = blocked
    std::vector<uint32_t> arcNext, arcCost;          // per node: next node counter-clockwise on its circle, arc cost (0 = blocked)
    std::vector<Fixed> block;                        // per ordered pair (i, j): 2 angles on i where j crosses it
    std::vector<uint8_t> blockValid;
};
inline uint32_t circlePairIndex(uint32_t i, uint32_t j, uint32_t n) { return i * n - i * (i + 1) / 2 + (j - i - 1); }   // i < j

namespace circle_detail {
inline Vec2 perp(Vec2 u) { return {-u.y, u.x}; }
inline uint32_t costOf(Fixed len) { return uint32_t(std::max<int64_t>(1, (len.raw + 255) >> 8)); }
inline bool insideAny(const std::vector<NavCircle>& cs, Vec2 p, Fixed skin) {
    for (const auto& c : cs) {
        const Fixed rr = c.r - skin;
        if (rr.raw > 0 && (p - c.c).lengthSq() < rr * rr) return true;
    }
    return false;
}
inline bool segmentClear(const std::vector<NavCircle>& cs, Vec2 a, Vec2 b, Fixed skin) {
    const Vec2 d = b - a;
    const Fixed dd = d.lengthSq();
    for (const auto& c : cs) {
        const Fixed rr = c.r - skin;
        if (rr.raw <= 0) continue;
        Fixed t{};
        if (dd.raw > 0) t = fxClamp((c.c - a).dot(d) / dd, Fixed{}, Fixed::fromInt(1));
        const Vec2 q = a + d * t;
        if ((c.c - q).lengthSq() < rr * rr) return false;
    }
    return true;
}
// Tangent normal (unit, from the centre) with cos = k / d: n = u cos +- perp(u) sin. False when |k| >= d.
inline bool tangentNormal(Vec2 u, Fixed d, Fixed k, int sign, Vec2& n) {
    if (fxAbs(k) >= d) return false;
    const Fixed cs = k / d;
    const Fixed sn = fxSqrt(Fixed::fromInt(1) - cs * cs);
    n = sign > 0 ? u * cs + perp(u) * sn : u * cs - perp(u) * sn;
    return true;
}
} // namespace circle_detail

// Fills every table from circles (already grown) and free points; identical on the GPU.
inline void buildCircleTables(CircleTables& T, const CircleNavConfig& cfg) {
    using namespace circle_detail;
    const uint32_t n = T.n, m = T.m;
    const auto& C = T.circles;
    T.pos.assign(T.nodeCount(), Vec2{}); T.angle.assign(T.nodeCount(), Fixed{}); T.circle.assign(T.nodeCount(), kCircleNone);
    T.valid.assign(T.nodeCount(), 0); T.segCost.assign(T.segCount(), 0);
    T.arcNext.assign(T.nodeCount(), kCircleNone); T.arcCost.assign(T.nodeCount(), 0);
    T.block.assign(size_t(n) * n * 2, Fixed{}); T.blockValid.assign(size_t(n) * n, 0);
    auto setNode = [&](uint32_t s, uint32_t ci, Vec2 nrm) {
        const Vec2 p = C[ci].c + nrm * C[ci].r;
        T.pos[s] = p; T.circle[s] = ci; T.angle[s] = fxAtan2Turns(p.y - C[ci].c.y, p.x - C[ci].c.x);
        T.valid[s] = insideAny(C, p, cfg.skin) ? 0 : 1;
    };
    // circle pairs
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t j = i + 1; j < n; ++j) {
            const Vec2 dv = C[j].c - C[i].c;
            const Fixed d = dv.length();
            if (d.raw <= 0) continue;
            const Vec2 u = dv / d;
            for (uint32_t k = 0; k < 4; ++k) {
                const uint32_t c = circlePairIndex(i, j, n) * 4 + k;
                const bool inner = k >= 2;
                Vec2 nrm;
                if (!tangentNormal(u, d, inner ? C[i].r + C[j].r : C[i].r - C[j].r, (k & 1) ? -1 : 1, nrm)) continue;
                setNode(2 * c, i, nrm);
                setNode(2 * c + 1, j, inner ? Vec2{} - nrm : nrm);
                if (T.valid[2 * c] && T.valid[2 * c + 1] && segmentClear(C, T.pos[2 * c], T.pos[2 * c + 1], cfg.skin))
                    T.segCost[c] = costOf((T.pos[2 * c + 1] - T.pos[2 * c]).length());
            }
        }
    // free points
    for (uint32_t p = 0; p < m; ++p) {
        const uint32_t fs = T.freeBase() + p;
        T.pos[fs] = T.points[p];
        T.valid[fs] = insideAny(C, T.points[p], cfg.skin) ? 0 : 1;
    }
    for (uint32_t p = 0; p < m; ++p)
        for (uint32_t i = 0; i < n; ++i) {
            const Vec2 dv = T.points[p] - C[i].c;
            const Fixed d = dv.length();
            for (uint32_t k = 0; k < 2; ++k) {
                const uint32_t t = (p * n + i) * 2 + k;
                Vec2 nrm;
                if (d.raw <= 0 || !tangentNormal(dv / d, d, C[i].r, k ? -1 : 1, nrm)) continue;
                const uint32_t s = T.pointNodeBase() + t;
                setNode(s, i, nrm);
                if (T.valid[s] && T.valid[T.freeBase() + p] && segmentClear(C, T.points[p], T.pos[s], cfg.skin))
                    T.segCost[T.pointSegBase() + t] = costOf((T.pos[s] - T.points[p]).length());
            }
        }
    for (uint32_t p = 0; p < m; ++p)
        for (uint32_t q = p + 1; q < m; ++q)
            if (T.valid[T.freeBase() + p] && T.valid[T.freeBase() + q] && segmentClear(C, T.points[p], T.points[q], cfg.skin))
                T.segCost[T.freeSegBase() + circlePairIndex(p, q, m)] = costOf((T.points[q] - T.points[p]).length());
    // crossing angles of every other circle
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t j = 0; j < n; ++j) {
            if (i == j) continue;
            const Vec2 dv = C[j].c - C[i].c;
            const Fixed d = dv.length();
            if (d.raw <= 0 || d >= C[i].r + C[j].r || d <= fxAbs(C[i].r - C[j].r)) continue;
            const Vec2 u = dv / d;
            const Fixed a = (d * d + C[i].r * C[i].r - C[j].r * C[j].r) / (d + d);
            const Fixed h = fxSqrt(C[i].r * C[i].r - a * a);
            for (int s = 0; s < 2; ++s) {
                const Vec2 q = (s ? u * a - perp(u) * h : u * a + perp(u) * h);
                T.block[(size_t(i) * n + j) * 2 + s] = fxAtan2Turns(q.y, q.x);
            }
            T.blockValid[size_t(i) * n + j] = 1;
        }
    // arcs: next valid node counter-clockwise by (angle, slot), wrapping
    std::vector<std::vector<uint32_t>> on(n);
    for (uint32_t s = 0; s < T.nodeCount(); ++s) if (T.valid[s] && T.circle[s] != kCircleNone) on[T.circle[s]].push_back(s);
    const Fixed one = Fixed::fromInt(1);
    for (uint32_t i = 0; i < n; ++i) {
        auto& v = on[i];
        if (v.size() < 2) continue;
        std::sort(v.begin(), v.end(), [&](uint32_t a, uint32_t b) { return T.angle[a] != T.angle[b] ? T.angle[a] < T.angle[b] : a < b; });
        for (size_t k = 0; k < v.size(); ++k) {
            const uint32_t a = v[k], b = v[(k + 1) % v.size()];
            const Fixed a0 = T.angle[a];
            Fixed delta = T.angle[b] - a0;
            if (k + 1 == v.size()) delta = delta + one;
            T.arcNext[a] = b;
            // blocked: another circle crosses strictly inside the arc, or covers its middle
            bool ok = true;
            for (uint32_t j = 0; j < n && ok; ++j) {
                if (j == i) continue;
                if (T.blockValid[size_t(i) * n + j])
                    for (int s = 0; s < 2; ++s) {
                        Fixed x = T.block[(size_t(i) * n + j) * 2 + s] - a0;
                        if (x.raw < 0) x = x + one;
                        if (x.raw > 0 && x < delta) ok = false;
                    }
            }
            if (ok) {
                const Vec2 ra = T.pos[a] - C[i].c, rb = T.pos[b] - C[i].c;
                Vec2 mid = ra + rb;
                const Fixed half = Fixed::fromRatio(1, 2);
                if (delta == half || mid.lengthSq().raw == 0) mid = perp(ra);
                else if (delta > half) mid = Vec2{} - mid;
                const Fixed ml = mid.length();
                if (ml.raw > 0) {
                    const Vec2 mp = C[i].c + mid * (C[i].r / ml);
                    if (insideAny(C, mp, cfg.skin)) ok = false;
                }
            }
            T.arcCost[a] = ok ? costOf(C[i].r * delta * Fixed::fromRaw(kCircleTwoPiRaw)) : 0;
        }
    }
}

struct CircleStep {
    Vec2 from, to;
    uint32_t circle = kCircleNone;   // arc around this circle (else straight)
    bool ccw = false;                // arc direction
    uint32_t link = kCircleNone;     // off-mesh link step
};
struct CircleRoute { std::vector<CircleStep> steps; uint32_t cost = 0; bool reached = false; };

// Graph over the valid node slots (GraphSearch.h contract) with CSR edges.
class CircleGraph {
public:
    void assemble(const CircleTables& T) {
        slots_.clear(); id_.assign(T.nodeCount(), kCircleNone);
        for (uint32_t s = 0; s < T.nodeCount(); ++s) if (T.valid[s]) { id_[s] = uint32_t(slots_.size()); slots_.push_back(s); }
        std::vector<std::array<uint32_t, 3>> e;   // from, to, cost
        auto both = [&](uint32_t a, uint32_t b, uint32_t c) {
            if (!c || id_[a] == kCircleNone || id_[b] == kCircleNone) return;
            e.push_back({id_[a], id_[b], c}); e.push_back({id_[b], id_[a], c});
        };
        const uint32_t P = T.pairs();
        for (uint32_t c = 0; c < 4 * P; ++c) both(2 * c, 2 * c + 1, T.segCost[c]);
        for (uint32_t t = 0; t < 2 * T.n * T.m; ++t) both(T.freeBase() + t / 2 / T.n, T.pointNodeBase() + t, T.segCost[T.pointSegBase() + t]);
        for (uint32_t p = 0; p < T.m; ++p)
            for (uint32_t q = p + 1; q < T.m; ++q) both(T.freeBase() + p, T.freeBase() + q, T.segCost[T.freeSegBase() + circlePairIndex(p, q, T.m)]);
        for (uint32_t s = 0; s < T.nodeCount(); ++s) if (T.arcNext[s] != kCircleNone) both(s, T.arcNext[s], T.arcCost[s]);
        std::stable_sort(e.begin(), e.end(), [](const auto& a, const auto& b) { return a[0] != b[0] ? a[0] < b[0] : a[1] < b[1]; });
        first_.assign(slots_.size() + 1, 0);
        edges_.clear();
        for (const auto& x : e) { ++first_[x[0] + 1]; edges_.push_back({x[1], x[2]}); }
        for (size_t i = 1; i < first_.size(); ++i) first_[i] += first_[i - 1];
        pos_.clear();
        for (uint32_t s : slots_) pos_.push_back(T.pos[s]);
    }
    size_t size() const { return slots_.size(); }
    bool passable(uint32_t) const { return true; }
    template <class Edges> void neighbors(uint32_t n, Edges& out) const {
        out.clear();
        for (uint32_t k = first_[n]; k < first_[n + 1]; ++k) out.push_back(edges_[k]);
    }
    uint32_t idOfSlot(uint32_t s) const { return s < id_.size() ? id_[s] : kCircleNone; }
    uint32_t slotOf(uint32_t id) const { return slots_[id]; }
    Vec2 pos(uint32_t id) const { return pos_[id]; }
    // floor of the straight distance in cost units (admissible)
    uint32_t base(uint32_t a, uint32_t b) const { return uint32_t((pos_[a] - pos_[b]).length().raw >> 8); }
    uint32_t edgeCost(uint32_t a, uint32_t b) const {
        uint32_t best = 0;
        for (uint32_t k = first_[a]; k < first_[a + 1]; ++k) if (edges_[k].to == b && (!best || edges_[k].cost < best)) best = edges_[k].cost;
        return best;
    }
private:
    std::vector<uint32_t> slots_, id_, first_;
    std::vector<GraphEdge> edges_;
    std::vector<Vec2> pos_;
};

// Circles + off-mesh links; findPath builds the tables with the link ends and the two path ends as free points.
class CircleNavigation {
public:
    bool build(std::vector<NavCircle> circles, const CircleNavConfig& cfg, std::vector<CircleLink> links = {}, std::string* err = nullptr) {
        if (circles.size() > kCircleMaxCircles || links.size() * 2 + 2 > kCircleMaxPoints) { if (err) *err = "circles: too many circles or links"; return false; }
        for (auto& c : circles) { if (c.r.raw < 0) { if (err) *err = "circles: negative radius"; return false; } c.r = c.r + cfg.agentRadius; }
        circles_ = std::move(circles); cfg_ = cfg; links_ = std::move(links);
        return true;
    }
    void setLinkEnabled(uint32_t i, bool on) { if (i < links_.size()) links_[i].enabled = on; }
    const std::vector<NavCircle>& circles() const { return circles_; }
    // Free points: link ends (from, to per link), then the extra points (path ends).
    CircleTables tables(const std::vector<Vec2>& extra) const {
        CircleTables T;
        T.n = uint32_t(circles_.size());
        T.circles = circles_;
        for (const auto& l : links_) { T.points.push_back(l.from); T.points.push_back(l.to); }
        T.points.insert(T.points.end(), extra.begin(), extra.end());
        T.m = uint32_t(T.points.size());
        buildCircleTables(T, cfg_);
        return T;
    }
    GridLinks graphLinks(const CircleTables& T, const CircleGraph& g) const {
        std::vector<GridLink> gl;
        for (uint32_t i = 0; i < links_.size(); ++i) {
            const uint32_t a = g.idOfSlot(T.freeBase() + 2 * i), b = g.idOfSlot(T.freeBase() + 2 * i + 1);
            if (a == kCircleNone || b == kCircleNone || a == b) continue;
            const Fixed c = links_[i].cost.raw > 0 ? links_[i].cost : (links_[i].to - links_[i].from).length();
            GridLink l; l.from = a; l.to = b; l.cost = circle_detail::costOf(c); l.bidirectional = links_[i].bidirectional; l.enabled = links_[i].enabled;
            gl.push_back(l);
            linkIndex_.push_back(i);
        }
        return GridLinks(uint32_t(g.size()), gl);
    }
    CircleRoute findPath(Vec2 start, Vec2 goal, uint32_t maxVisits = 1u << 20) const { return route(tables({start, goal}), maxVisits); }
    // Search over tables built by tables({start, goal}) here or by the GPU twin (GpuCircleNavigation.h).
    CircleRoute route(const CircleTables& T, uint32_t maxVisits = 1u << 20) const {
        CircleRoute out;
        if (T.m < 2 || T.m != links_.size() * 2 + 2 || T.n != circles_.size()) return out;
        CircleGraph g;
        g.assemble(T);
        linkIndex_.clear();
        const GridLinks L = graphLinks(T, g);
        const uint32_t s = g.idOfSlot(T.freeBase() + T.m - 2), t = g.idOfSlot(T.freeBase() + T.m - 1);
        if (s == kCircleNone || t == kCircleNone) return out;
        LinkHeuristic h;
        auto base = [&](uint32_t a, uint32_t b) { return g.base(a, b); };
        h.target(&L, t, base);
        const auto G = withLinks(g, L);
        const GraphRoute r = findGraphAStar(G, s, t, maxVisits, [&](uint32_t v, uint32_t) { return h(v, base); });
        if (!r.reached) return out;
        out.reached = true; out.cost = r.cost;
        for (size_t k = 1; k < r.nodes.size(); ++k) {
            const uint32_t a = r.nodes[k - 1], b = r.nodes[k];
            CircleStep st{g.pos(a), g.pos(b)};
            const uint32_t walk = g.edgeCost(a, b);
            uint32_t linkCost = 0, link = kCircleNone;
            for (uint32_t e = 0; e < L.edgeCount(); ++e) {
                const auto& x = L.edge(e);
                if (x.from == a && x.to == b && L.enabled(e) && (!linkCost || x.cost < linkCost)) { linkCost = x.cost; link = linkIndex_[x.link]; }
            }
            if (link != kCircleNone && (!walk || linkCost < walk)) st.link = link;
            else {
                const uint32_t sa = g.slotOf(a), sb = g.slotOf(b);
                if (T.circle[sa] != kCircleNone && T.circle[sa] == T.circle[sb] && (T.arcNext[sa] == sb || T.arcNext[sb] == sa)) {
                    // the arc unless a straight segment of equal cost joins them (two tangent points of one bitangent)
                    st.circle = T.circle[sa];
                    st.ccw = T.arcNext[sa] == sb && T.arcCost[sa] == walk;
                    if (!st.ccw && !(T.arcNext[sb] == sa && T.arcCost[sb] == walk)) st.circle = kCircleNone;
                }
            }
            // one step per arc: merge consecutive arcs around the same circle in the same direction
            if (!out.steps.empty() && st.circle != kCircleNone && out.steps.back().circle == st.circle && out.steps.back().ccw == st.ccw &&
                out.steps.back().link == kCircleNone && st.link == kCircleNone) { out.steps.back().to = st.to; continue; }
            out.steps.push_back(st);
        }
        return out;
    }
private:
    std::vector<NavCircle> circles_;
    CircleNavConfig cfg_;
    std::vector<CircleLink> links_;
    mutable std::vector<uint32_t> linkIndex_;
};

} // namespace aiverse::nav
