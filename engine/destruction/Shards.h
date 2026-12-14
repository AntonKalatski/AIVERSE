// SHATTER D6: shard geometry for presentation. Exact convex polyhedra of runtime split pieces (the same sites and
// cells as the D5 split, Split.h) with interior faces marked, flat normals and planar UVs, plus convex shapes of
// authored chunks (a box, or the planes of a convex mesh such as a modeling fracture piece).
//
// Units: metres, double precision. Sites of a split chunk map from grid units u (0..G*32) to lo + u / (G*32) * extent
// per axis; the split's anisotropic metric (weight = 256 * extent / max extent) is the Euclidean metric in metres up to
// the integer rounding of the weights, so the bisector planes of the world-space sites give the cells. The
// simulation keeps integer piece boxes (sample bounding boxes); these meshes are what a renderer draws for them.
//
// GPU-TWIN: exempt — presentation geometry, built once per split event (rare) and never read by the simulation.
#pragma once
#include "engine/destruction/Destruction.h"
#include <cmath>
#include <functional>
#include <map>
#include <optional>

namespace aiverse::destruction {

using ShardVec = std::array<double, 3>;
struct ShardFace {
    std::vector<ShardVec> loop;  // convex polygon, any winding
    ShardVec normal{};           // outward unit normal
    bool interior = false;       // a fracture surface (cut by a cell plane), not the original outside
};
struct ConvexShape {
    std::vector<ShardFace> faces;
    bool valid() const { return faces.size() >= 4; }
};
struct ShardMesh {
    std::vector<float> positions, normals, uvs;  // 3, 3 and 2 floats per vertex
    std::vector<std::uint32_t> exterior, interior;  // triangles (counter-clockwise seen from outside)
};

namespace shard_detail {
inline ShardVec sub(const ShardVec& a, const ShardVec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline ShardVec add(const ShardVec& a, const ShardVec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline ShardVec mul(const ShardVec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const ShardVec& a, const ShardVec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline ShardVec cross(const ShardVec& a, const ShardVec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double length(const ShardVec& a) { return std::sqrt(dot(a, a)); }
inline ShardVec unit(const ShardVec& a) {
    const double l = length(a);
    return l > 0 ? mul(a, 1 / l) : ShardVec{0, 0, 0};
}
inline double toMetres(Real v) { return v.toDouble(); }
}  // namespace shard_detail

inline ConvexShape boxShape(const ShardVec& lo, const ShardVec& hi) {
    ConvexShape s;
    for (int a = 0; a < 3; ++a)
        for (int side = 0; side < 2; ++side) {
            const int b = (a + 1) % 3, c = (a + 2) % 3;
            ShardFace f;
            f.normal[std::size_t(a)] = side ? 1 : -1;
            for (int k = 0; k < 4; ++k) {
                ShardVec p{};
                p[std::size_t(a)] = side ? hi[std::size_t(a)] : lo[std::size_t(a)];
                p[std::size_t(b)] = (k == 1 || k == 2) ? hi[std::size_t(b)] : lo[std::size_t(b)];
                p[std::size_t(c)] = (k >= 2) ? hi[std::size_t(c)] : lo[std::size_t(c)];
                f.loop.push_back(p);
            }
            s.faces.push_back(std::move(f));
        }
    return s;
}
inline ConvexShape boxShape(const world::Bounds& b) {
    using shard_detail::toMetres;
    return boxShape({toMetres(b.min.x), toMetres(b.min.y), toMetres(b.min.z)}, {toMetres(b.max.x), toMetres(b.max.y), toMetres(b.max.z)});
}

// Keep the part with dot(n, p) <= d; the new cap face gets `interior`. Returns false when nothing solid is left.
inline bool clipShape(ConvexShape& s, ShardVec n, double d, bool interior) {
    using namespace shard_detail;
    const double len = length(n);
    if (len <= 0) return s.valid();
    n = mul(n, 1 / len);
    d /= len;
    double size = 0;
    for (const auto& f : s.faces)
        for (const auto& p : f.loop) size = std::max(size, std::abs(p[0]) + std::abs(p[1]) + std::abs(p[2]));
    const double eps = 1e-9 * std::max(1.0, size);
    std::vector<ShardFace> out;
    std::vector<ShardVec> cap;
    bool cut = false;
    for (const auto& f : s.faces) {
        ShardFace g;
        g.normal = f.normal;
        g.interior = f.interior;
        const std::size_t m = f.loop.size();
        for (std::size_t i = 0; i < m; ++i) {
            const ShardVec& a = f.loop[i];
            const ShardVec& b = f.loop[(i + 1) % m];
            const double da = dot(n, a) - d, db = dot(n, b) - d;
            if (da <= eps) g.loop.push_back(a);
            if (std::abs(da) <= eps) cap.push_back(a);
            if ((da < -eps && db > eps) || (da > eps && db < -eps)) {
                const ShardVec x = add(a, mul(sub(b, a), da / (da - db)));
                g.loop.push_back(x);
                cap.push_back(x);
            }
            if (da > eps) cut = true;
        }
        if (g.loop.size() >= 3) out.push_back(std::move(g));
    }
    if (!cut) return s.valid();
    // Cap polygon: unique points on the plane, sorted by angle around their centroid.
    std::vector<ShardVec> pts;
    for (const auto& p : cap) {
        bool dup = false;
        for (const auto& q : pts) dup = dup || length(sub(p, q)) <= eps * 16;
        if (!dup) pts.push_back(p);
    }
    if (pts.size() >= 3) {
        ShardVec c{0, 0, 0};
        for (const auto& p : pts) c = add(c, p);
        c = mul(c, 1.0 / double(pts.size()));
        const ShardVec u = unit(std::abs(n[0]) < 0.9 ? cross(n, {1, 0, 0}) : cross(n, {0, 1, 0}));
        const ShardVec v = cross(n, u);
        std::sort(pts.begin(), pts.end(), [&](const ShardVec& a, const ShardVec& b) {
            return std::atan2(dot(sub(a, c), v), dot(sub(a, c), u)) < std::atan2(dot(sub(b, c), v), dot(sub(b, c), u));
        });
        ShardFace capFace;
        capFace.loop = std::move(pts);
        capFace.normal = n;
        capFace.interior = interior;
        out.push_back(std::move(capFace));
    }
    s.faces = std::move(out);
    return s.valid();
}

// Convex shape from a mesh assumed convex (a modeling fracture piece of a convex node): the intersection of its
// triangle planes. Faces stay exterior; for a concave mesh this is its convex hull (an approximation).
inline ConvexShape shapeFromMesh(const std::vector<float>& positions, const std::vector<std::uint32_t>& indices) {
    using namespace shard_detail;
    ShardVec lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    for (std::size_t i = 0; i + 2 < positions.size(); i += 3)
        for (int a = 0; a < 3; ++a) {
            lo[std::size_t(a)] = std::min(lo[std::size_t(a)], double(positions[i + std::size_t(a)]));
            hi[std::size_t(a)] = std::max(hi[std::size_t(a)], double(positions[i + std::size_t(a)]));
        }
    if (lo[0] > hi[0]) return {};
    const ShardVec pad = mul(sub(hi, lo), 0.01);
    ConvexShape s = boxShape(sub(lo, pad), add(hi, pad));
    std::vector<std::pair<ShardVec, double>> planes;
    auto at = [&](std::uint32_t k) {
        return ShardVec{positions[std::size_t(k) * 3], positions[std::size_t(k) * 3 + 1], positions[std::size_t(k) * 3 + 2]};
    };
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const ShardVec a = at(indices[t]), b = at(indices[t + 1]), c = at(indices[t + 2]);
        const ShardVec nn = cross(sub(b, a), sub(c, a));
        if (length(nn) < 1e-12) continue;
        const ShardVec n = unit(nn);
        const double d = dot(n, a);
        bool dup = false;
        for (const auto& [m, e] : planes) dup = dup || (dot(m, n) > 1 - 1e-6 && std::abs(e - d) < 1e-5);
        if (!dup) planes.emplace_back(n, d);
    }
    for (const auto& [n, d] : planes) {
        auto t = s;
        if (clipShape(t, n, d, false)) s = std::move(t);
    }
    for (auto& f : s.faces) f.interior = false;
    return s;
}

// Mark the faces of an authored piece that are not on the surface of the whole it was cut from as interior (the cut
// faces of a modeling fracture piece): a face is exterior when its plane matches a face plane of `whole`.
inline void markCutFaces(ConvexShape& piece, const ConvexShape& whole, double tolerance = 1e-4) {
    using namespace shard_detail;
    for (auto& f : piece.faces) {
        bool outside = false;
        for (const auto& w : whole.faces)
            if (!w.loop.empty() && dot(w.normal, f.normal) > 1 - 1e-6 &&
                std::abs(dot(w.normal, f.loop[0]) - dot(w.normal, w.loop[0])) < tolerance)
                outside = true;
        f.interior = !outside;
    }
}

// Voronoi cells of `parent` around world-space sites (cell k keeps the points nearer to site k).
inline std::vector<ConvexShape> voronoiShards(const ConvexShape& parent, const std::vector<ShardVec>& sites) {
    using namespace shard_detail;
    std::vector<ConvexShape> cells;
    for (std::size_t i = 0; i < sites.size(); ++i) {
        ConvexShape c = parent;
        for (std::size_t j = 0; j < sites.size() && c.valid(); ++j) {
            if (i == j) continue;
            const ShardVec n = sub(sites[j], sites[i]);
            if (length(n) < 1e-12) {
                if (j < i) c.faces.clear();  // duplicate site: the lower index owns the cell (split tie rule)
                continue;
            }
            clipShape(c, n, dot(n, mul(add(sites[i], sites[j]), 0.5)), true);
        }
        if (!c.valid()) c.faces.clear();
        cells.push_back(std::move(c));
    }
    return cells;
}

// World-space sites of a split chunk (SplitRecord on the parent, its box at the split).
inline std::vector<ShardVec> splitSitesWorld(const SplitRecord& r, const world::Bounds& box) {
    using shard_detail::toMetres;
    const double lo[3] = {toMetres(box.min.x), toMetres(box.min.y), toMetres(box.min.z)};
    const double ext[3] = {toMetres(box.max.x) - lo[0], toMetres(box.max.y) - lo[1], toMetres(box.max.z) - lo[2]};
    const double span = double(r.grid) * 32;
    std::vector<ShardVec> out;
    for (const auto& s : splitSites(r.key, r.grid, r.pieces, r.focusRadius ? &r.focus : nullptr, r.focusRadius))
        out.push_back({lo[0] + s[0] / span * ext[0], lo[1] + s[1] / span * ext[1], lo[2] + s[2] / span * ext[2]});
    return out;
}

// Shapes of chunks in the authored (spawn) frame, cached. `authored` may give the shape of a chunk that was not made
// by a runtime split (for example the mesh of a modeling piece); otherwise its box is used.
class ShardShapes {
    std::map<std::uint64_t, ConvexShape> shapes_;
    std::map<std::uint64_t, std::vector<ConvexShape>> cells_;

public:
    std::function<std::optional<ConvexShape>(const World&, Entity)> authored;

    const ConvexShape& shape(const World& world, Entity chunk) {
        auto it = shapes_.find(chunk.packed());
        if (it != shapes_.end()) return it->second;
        ConvexShape s;
        const auto* c = world.tryGetConst<Chunk>(chunk);
        const auto* piece = world.tryGetConst<SplitPiece>(chunk);
        const auto* record = piece && world.alive(piece->parent) ? world.tryGetConst<SplitRecord>(piece->parent) : nullptr;
        if (piece && record) {
            auto cit = cells_.find(piece->parent.packed());
            if (cit == cells_.end()) {
                const auto& parentShape = shape(world, piece->parent);
                const auto* pc = world.tryGetConst<Chunk>(piece->parent);
                cit = cells_.emplace(piece->parent.packed(), voronoiShards(parentShape, splitSitesWorld(*record, pc->box))).first;
            }
            if (piece->cell < cit->second.size()) s = cit->second[piece->cell];
        }
        if (!s.valid() && authored)
            if (auto a = authored(world, chunk)) s = std::move(*a);
        if (!s.valid() && c) s = boxShape(c->box);
        return shapes_.emplace(chunk.packed(), std::move(s)).first->second;
    }
};

// Triangles of a shape with flat normals; UVs are planar (metres / uvScale) along the face's dominant axis.
inline ShardMesh shardMesh(const ConvexShape& s, double uvScale = 1) {
    using namespace shard_detail;
    ShardMesh m;
    for (const auto& f : s.faces) {
        if (f.loop.size() < 3) continue;
        int axis = 0;
        for (int a = 1; a < 3; ++a)
            if (std::abs(f.normal[std::size_t(a)]) > std::abs(f.normal[std::size_t(axis)])) axis = a;
        const int ua = (axis + 1) % 3, va = (axis + 2) % 3;
        const auto base = std::uint32_t(m.positions.size() / 3);
        for (const auto& p : f.loop) {
            for (int a = 0; a < 3; ++a) {
                m.positions.push_back(float(p[std::size_t(a)]));
                m.normals.push_back(float(f.normal[std::size_t(a)]));
            }
            m.uvs.push_back(float(p[std::size_t(ua)] / uvScale));
            m.uvs.push_back(float(p[std::size_t(va)] / uvScale));
        }
        auto& tri = f.interior ? m.interior : m.exterior;
        for (std::size_t k = 1; k + 1 < f.loop.size(); ++k) {
            const ShardVec n = cross(sub(f.loop[k], f.loop[0]), sub(f.loop[k + 1], f.loop[0]));
            const bool flip = dot(n, f.normal) < 0;
            tri.push_back(base);
            tri.push_back(base + std::uint32_t(flip ? k + 1 : k));
            tri.push_back(base + std::uint32_t(flip ? k : k + 1));
        }
    }
    return m;
}

// Signed volume (m^3) of a shape, for checks.
inline double shapeVolume(const ConvexShape& s) {
    using namespace shard_detail;
    double v = 0;
    for (const auto& f : s.faces)
        for (std::size_t k = 1; k + 1 < f.loop.size(); ++k) {
            const ShardVec a = f.loop[0], b = f.loop[k], c = f.loop[k + 1];
            const double t = dot(a, cross(b, c)) / 6;
            v += dot(cross(sub(b, a), sub(c, a)), f.normal) >= 0 ? t : -t;
        }
    return v;
}

// Pose of a debris body for presentation: world = pos + R * (p - origin), in metres; identity when not debris.
struct ShardPose {
    std::array<double, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    ShardVec origin{}, position{};
    ShardVec apply(const ShardVec& p) const {
        const ShardVec d = shard_detail::sub(p, origin);
        return {position[0] + rotation[0] * d[0] + rotation[1] * d[1] + rotation[2] * d[2],
                position[1] + rotation[3] * d[0] + rotation[4] * d[1] + rotation[5] * d[2],
                position[2] + rotation[6] * d[0] + rotation[7] * d[1] + rotation[8] * d[2]};
    }
    ShardVec rotate(const ShardVec& n) const {
        return {rotation[0] * n[0] + rotation[1] * n[1] + rotation[2] * n[2], rotation[3] * n[0] + rotation[4] * n[1] + rotation[5] * n[2],
                rotation[6] * n[0] + rotation[7] * n[1] + rotation[8] * n[2]};
    }
};
inline ShardPose chunkPose(const World& world, Entity chunk) {
    ShardPose p;
    const auto* piece = world.alive(chunk) ? world.tryGetConst<DebrisPiece>(chunk) : nullptr;
    const auto* body = piece && world.alive(piece->body) ? world.tryGetConst<DebrisBody>(piece->body) : nullptr;
    if (!body) return p;
    const auto m = debrisMatrix(body->rotation);
    for (int i = 0; i < 9; ++i) p.rotation[std::size_t(i)] = m[std::size_t(i)] / 16384.0;
    for (int a = 0; a < 3; ++a) {
        p.origin[std::size_t(a)] = body->origin[std::size_t(a)] / 256.0;
        p.position[std::size_t(a)] = body->state.pos[std::size_t(a)] / 256.0;
    }
    return p;
}

}  // namespace aiverse::destruction
