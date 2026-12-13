// Modeling library stage M10 (docs/modeling.md, "Edges, symmetry and snapping"): bevelEdges (chamfer / round fillet
// of sharp edges on any manifold mesh), symmetrize and reflect modifiers, snapping a point to a built model (vertex,
// edge, face, grid) and placing a node on another node's surface.
// GPU-TWIN: exempt — bevelEdges / symmetrize / reflect are topology construction (control code, linear in the input,
// run once per build), snapPoint and placeOnSurface are interactive single queries (like pickModel).
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
namespace aiverse::modeling {
using render::float3;
using render::quat;
namespace {
constexpr float kPi = 3.14159265358979f;
bool same(float3 a, float3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
uint64_t edgeKey(uint32_t a, uint32_t b) { return (uint64_t(a) << 32) | b; }
uint64_t undirected(uint32_t a, uint32_t b) { return a < b ? edgeKey(a, b) : edgeKey(b, a); }
Json array3(float3 v) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(Json::number(double(c), 6));
    return a;
}
Json quatJson(quat q) {
    auto a = Json::array();
    for (float c : {q.x, q.y, q.z, q.w}) a.push(Json::number(double(c), 6));
    return a;
}
int axisIndex(const std::string &axis, const char *what) {
    require(axis == "x" || axis == "y" || axis == "z", std::string(what) + " axis must be x, y or z");
    return axis[0] - 'x';
}
float &component(float3 &v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
float componentOf(float3 v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

// Positions welded on a 1e-6 grid; corner c of the input maps to welded vertex weld[c].
struct Welded {
    std::vector<float3> pos;
    std::vector<uint32_t> weld; // per input index slot
};
Welded weldPositions(const Mesh &m) {
    Welded w;
    std::map<std::array<int64_t, 3>, uint32_t> ids;
    std::vector<uint32_t> vertexId(m.vertices.size());
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const float3 p = m.vertices[i].pos;
        std::array<int64_t, 3> k{std::llround(double(p.x) * 1e6), std::llround(double(p.y) * 1e6), std::llround(double(p.z) * 1e6)};
        auto [it, inserted] = ids.emplace(k, uint32_t(w.pos.size()));
        if (inserted) w.pos.push_back(p);
        vertexId[i] = it->second;
    }
    w.weld.reserve(m.indices.size());
    for (auto i : m.indices) w.weld.push_back(vertexId[i]);
    return w;
}

struct Find {
    std::vector<uint32_t> parent;
    uint32_t root(uint32_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    }
    void join(uint32_t a, uint32_t b) { parent[root(a)] = root(b); }
};

// Rational quadratic Bezier from a to b with control c and weight w (w = cos(half turning angle) gives a circle arc).
float3 arcPoint(float3 a, float3 c, float3 b, float w, float t) {
    const float u = 1 - t, ka = u * u, kc = 2 * u * t * w, kb = t * t;
    return (a * ka + c * kc + b * kb) * (1.f / (ka + kc + kb));
}
} // namespace

// ---- bevelEdges: {amount, segments (1 = chamfer), angle (degrees, sharpness threshold), convex, concave, min, max}
// Each sharp edge is replaced by a strip: the faces on both sides pull back from the edge by `amount` (per corner
// "wedge" of faces between sharp edges), the strip follows a circular arc (rational Bezier) between them, and corners
// where three or more sharp edges meet get a fan patch. Sharp edges that end inside a smooth region taper to zero.
void bevelEdges(Mesh &m, const Json &op) {
    float amount = number(op["amount"], .05f, "bevelEdges amount");
    const int segments = int(number(op["segments"], 1, "bevelEdges segments"));
    const float angle = number(op["angle"], 30, "bevelEdges angle");
    require(amount > 0 && amount <= 100, "bevelEdges amount must be in (0,100] metres");
    require(segments >= 1 && segments <= 16 && float(segments) == number(op["segments"], 1, "bevelEdges segments"),
            "bevelEdges segments must be an integer in [1,16]");
    require(angle >= 0 && angle < 180, "bevelEdges angle must be in [0,180) degrees");
    const bool convex = op["convex"].isNull() || op["convex"].boolean(), concave = op["concave"].isNull() || op["concave"].boolean();
    const float3 lo = vector3(op["min"], {-1e9f, -1e9f, -1e9f}, "bevelEdges min"), hi = vector3(op["max"], {1e9f, 1e9f, 1e9f}, "bevelEdges max");
    const float cosLimit = std::cos(angle * kPi / 180.f);

    const Welded w = weldPositions(m);
    const size_t T = m.indices.size() / 3;
    std::vector<bool> alive(T, true);
    std::vector<float3> fn(T), an(T);
    std::unordered_map<uint64_t, uint32_t> edgeTri; // directed welded edge -> triangle
    for (size_t t = 0; t < T; ++t) {
        const uint32_t a = w.weld[t * 3], b = w.weld[t * 3 + 1], c = w.weld[t * 3 + 2];
        if (a == b || b == c || a == c) { alive[t] = false; continue; }
        an[t] = render::cross(w.pos[b] - w.pos[a], w.pos[c] - w.pos[a]);
        if (render::length(an[t]) < 1e-14f) { alive[t] = false; continue; }
        fn[t] = render::normalize(an[t]);
        for (int k = 0; k < 3; ++k) {
            const uint32_t x = w.weld[t * 3 + k], y = w.weld[t * 3 + (k + 1) % 3];
            require(edgeTri.emplace(edgeKey(x, y), uint32_t(t)).second,
                    "bevelEdges needs a consistently wound manifold mesh (an edge is used twice in one direction)");
        }
    }
    // Sharp edges: both directions present, dihedral above the threshold, side and region filters.
    std::unordered_set<uint64_t> sharp;
    float maxAmount = amount;
    for (auto &[key, t] : edgeTri) {
        const uint32_t a = uint32_t(key >> 32), b = uint32_t(key);
        if (a > b) continue;
        auto other = edgeTri.find(edgeKey(b, a));
        if (other == edgeTri.end()) continue;
        const uint32_t u = other->second;
        if (render::dot(fn[t], fn[u]) > cosLimit) continue;
        // Convex when the other face's far vertex lies behind this face.
        uint32_t far = 0;
        for (int k = 0; k < 3; ++k)
            if (w.weld[u * 3 + k] != a && w.weld[u * 3 + k] != b) far = w.weld[u * 3 + k];
        const bool isConvex = render::dot(w.pos[far] - w.pos[a], fn[t]) < 0;
        if ((isConvex && !convex) || (!isConvex && !concave)) continue;
        const float3 mid = (w.pos[a] + w.pos[b]) * .5f;
        if (mid.x < lo.x || mid.y < lo.y || mid.z < lo.z || mid.x > hi.x || mid.y > hi.y || mid.z > hi.z) continue;
        sharp.insert(undirected(a, b));
        // Keep the offset inside both triangles (height over the edge), so neighbouring strips cannot cross.
        for (uint32_t s : {t, u}) {
            const float len = render::length(w.pos[b] - w.pos[a]);
            maxAmount = std::min(maxAmount, .45f * render::length(an[s]) / std::max(len, 1e-12f));
        }
    }
    if (sharp.empty()) return;
    amount = std::min(amount, maxAmount);
    auto isSharp = [&](uint32_t a, uint32_t b) { return sharp.count(undirected(a, b)) > 0; };

    // Wedges: corners around one welded vertex joined across non-sharp edges.
    Find wedge;
    wedge.parent.resize(T * 3);
    for (uint32_t i = 0; i < T * 3; ++i) wedge.parent[i] = i;
    auto cornerOf = [&](uint32_t t, uint32_t v) {
        for (uint32_t k = 0; k < 3; ++k)
            if (w.weld[t * 3 + k] == v) return t * 3 + k;
        return UINT32_MAX;
    };
    for (uint32_t t = 0; t < T; ++t) {
        if (!alive[t]) continue;
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t v = w.weld[t * 3 + k], nx = w.weld[t * 3 + (k + 1) % 3];
            if (isSharp(v, nx)) continue;
            auto it = edgeTri.find(edgeKey(nx, v));
            if (it == edgeTri.end() || !alive[it->second]) continue;
            // Edge (v, nx) is shared: join v's corners and nx's corners on both triangles.
            wedge.join(t * 3 + k, cornerOf(it->second, v));
            wedge.join(t * 3 + (k + 1) % 3, cornerOf(it->second, nx));
        }
    }
    // Per wedge: moved position and smooth normal.
    struct Copy { float3 pos{}, normal{}; float3 inward[4]{}; uint64_t edge[4]{}; int edges = 0; bool taper = false; };
    std::unordered_map<uint32_t, Copy> copies;
    for (uint32_t t = 0; t < T; ++t) {
        if (!alive[t]) continue;
        for (uint32_t k = 0; k < 3; ++k) {
            auto &c = copies[wedge.root(t * 3 + k)];
            c.normal = c.normal + an[t];
            const uint32_t v = w.weld[t * 3 + k];
            for (uint32_t side : {1u, 2u}) {
                const uint32_t x = w.weld[t * 3 + (k + side) % 3], far = w.weld[t * 3 + (k + 3 - side) % 3];
                if (!isSharp(v, x)) continue;
                const uint64_t key = undirected(v, x);
                const float3 d = render::normalize(w.pos[x] - w.pos[v]);
                const float3 off = w.pos[far] - w.pos[v];
                const float3 in = render::normalize(off - d * render::dot(off, d));
                int found = -1;
                for (int e = 0; e < c.edges; ++e)
                    if (c.edge[e] == key) found = e;
                if (found >= 0) {
                    // Both sides of one sharp edge in the same wedge: the edge ends here, the bevel tapers to v.
                    if (render::dot(c.inward[found], in) < .999f) c.taper = true;
                } else if (c.edges < 4) {
                    c.edge[c.edges] = key;
                    c.inward[c.edges++] = in;
                }
            }
        }
    }
    std::unordered_map<uint32_t, bool> placed;
    for (uint32_t t = 0; t < T; ++t) {
        if (!alive[t]) continue;
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t r = wedge.root(t * 3 + k);
            if (!placed.emplace(r, true).second) continue;
            auto &c = copies[r];
            const float3 v = w.pos[w.weld[t * 3 + k]];
            c.normal = render::normalize(c.normal);
            float3 u{};
            if (c.taper || c.edges == 0) {
            } else if (c.edges == 1) {
                u = c.inward[0] * amount;
            } else {
                const float3 na = c.inward[0], nb = c.inward[1];
                const float denom = std::max(1 + render::dot(na, nb), .0625f);
                u = (na + nb) * (amount / denom);
                if (render::length(u) > 4 * amount) u = render::normalize(u) * (4 * amount);
            }
            c.pos = v + u;
        }
    }

    Mesh out;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> faceVertex; // (wedge, source vertex) -> output vertex
    auto push = [&](float3 p, float3 n, float2 uv) {
        ModelVertex mv{};
        mv.pos = p;
        mv.nrm = n;
        mv.uv = uv;
        out.vertices.push_back(mv);
        require(out.vertices.size() <= 500000, "bevelEdges exceeds the vertex budget");
        return uint32_t(out.vertices.size() - 1);
    };
    for (uint32_t t = 0; t < T; ++t) {
        if (!alive[t]) continue;
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t r = wedge.root(t * 3 + k), src = m.indices[t * 3 + k];
            auto [it, inserted] = faceVertex.emplace(std::pair{r, src}, 0u);
            if (inserted) it->second = push(copies[r].pos, copies[r].normal, m.vertices[src].uv);
            out.indices.push_back(it->second);
        }
    }
    auto triangle = [&](uint32_t a, uint32_t b, uint32_t c) {
        const float3 pa = out.vertices[a].pos, pb = out.vertices[b].pos, pc = out.vertices[c].pos;
        if (same(pa, pb) || same(pb, pc) || same(pa, pc) || render::length(render::cross(pb - pa, pc - pa)) < 1e-14f) return;
        out.indices.insert(out.indices.end(), {a, b, c});
    };
    // Profile at welded vertex v of a sharp edge: from the A-side copy to the B-side copy (segments + 1 points).
    auto profile = [&](uint32_t v, uint32_t dirOther, const Copy &A, const Copy &B, float2 uvA, float2 uvB) {
        std::vector<uint32_t> row;
        const float3 p = w.pos[v], d = render::normalize(w.pos[dirOther] - p);
        const float3 ca = p + d * render::dot(A.pos - p, d), cb = p + d * render::dot(B.pos - p, d);
        const float3 ctrl = (ca + cb) * .5f;
        const float3 t1 = render::normalize(ctrl - A.pos), t2 = render::normalize(B.pos - ctrl);
        const float wgt = std::sqrt(std::max(0.f, (1 + render::dot(t1, t2)) * .5f));
        for (int s = 0; s <= segments; ++s) {
            const float f = float(s) / float(segments);
            const float3 q = segments == 1 ? render::lerp(A.pos, B.pos, f) : arcPoint(A.pos, ctrl, B.pos, wgt, f);
            const float3 n = segments == 1 ? render::normalize(A.normal + B.normal) : render::normalize(render::lerp(A.normal, B.normal, f));
            row.push_back(push(q, n, float2{uvA.x + (uvB.x - uvA.x) * f, uvA.y + (uvB.y - uvA.y) * f}));
        }
        return row;
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> rows; // directed (v, other) -> profile at v, A side first
    for (uint32_t tA = 0; tA < T; ++tA) {
        if (!alive[tA]) continue;
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t a = w.weld[tA * 3 + k], b = w.weld[tA * 3 + (k + 1) % 3];
            if (a > b || !isSharp(a, b)) continue; // one strip per edge; the triangle with a -> b is side A
            const uint32_t tB = edgeTri.at(edgeKey(b, a));
            const uint32_t cA0 = tA * 3 + k, cA1 = tA * 3 + (k + 1) % 3, cB0 = cornerOf(tB, a), cB1 = cornerOf(tB, b);
            const Copy &A0 = copies[wedge.root(cA0)], &A1 = copies[wedge.root(cA1)], &B0 = copies[wedge.root(cB0)], &B1 = copies[wedge.root(cB1)];
            auto r0 = profile(a, b, A0, B0, m.vertices[m.indices[cA0]].uv, m.vertices[m.indices[cB0]].uv);
            auto r1 = profile(b, a, A1, B1, m.vertices[m.indices[cA1]].uv, m.vertices[m.indices[cB1]].uv);
            for (int s = 0; s < segments; ++s) {
                triangle(r0[s], r0[s + 1], r1[s + 1]);
                triangle(r0[s], r1[s + 1], r1[s]);
            }
            rows[edgeKey(a, b)] = r0;
            rows[edgeKey(b, a)] = std::vector<uint32_t>(r1.rbegin(), r1.rend()); // at b, tB is side A
        }
    }
    // Corner patches: walk around each vertex with three or more wedges; the hole is bounded by the profiles at v.
    std::vector<std::vector<uint32_t>> cornersAt(w.pos.size());
    for (uint32_t t = 0; t < T; ++t)
        if (alive[t])
            for (uint32_t k = 0; k < 3; ++k) cornersAt[w.weld[t * 3 + k]].push_back(t * 3 + k);
    for (uint32_t v = 0; v < w.pos.size(); ++v) {
        auto &cs = cornersAt[v];
        if (cs.size() < 3) continue;
        std::unordered_set<uint32_t> roots;
        for (auto c : cs) roots.insert(wedge.root(c));
        if (roots.size() < 2) continue; // two wedges: the two arcs differ unless the edges are collinear
        std::vector<uint32_t> loop;
        bool closed = false;
        uint32_t c = cs.front();
        for (size_t step = 0; step <= cs.size(); ++step) {
            const uint32_t t = c / 3, k = c % 3, nx = w.weld[t * 3 + (k + 1) % 3];
            if (isSharp(v, nx)) {
                // This triangle has v -> nx: it is the A side, the stored row runs from here to the next wedge.
                auto it = rows.find(edgeKey(v, nx));
                if (it == rows.end()) break;
                loop.insert(loop.end(), it->second.begin(), it->second.end() - 1);
            }
            auto next = edgeTri.find(edgeKey(nx, v));
            if (next == edgeTri.end() || !alive[next->second]) break;
            c = cornerOf(next->second, v);
            if (c == cs.front()) { closed = true; break; }
        }
        if (!closed || loop.size() < 3) continue;
        if (roots.size() == 2 && loop.size() % 2 == 0) {
            // Collinear crease through v: the second profile retraces the first, nothing to fill.
            const size_t h = loop.size() / 2;
            float gap = 0, size = 0;
            for (size_t i = 1; i < h; ++i) {
                gap = std::max(gap, render::length(out.vertices[loop[i]].pos - out.vertices[loop[loop.size() - i]].pos));
                size = std::max(size, render::length(out.vertices[loop[i]].pos - out.vertices[loop[0]].pos));
            }
            if (gap <= std::max(1e-6f, size * 1e-3f)) continue;
        }
        float3 center{}, normal{};
        for (auto i : loop) { center = center + out.vertices[i].pos; normal = normal + out.vertices[i].nrm; }
        center = center * (1.f / float(loop.size()));
        // Strips hold the directed edges row[s] -> row[s + 1] at v, so the patch runs the loop backwards.
        if (loop.size() == 3) { // chamfer corner of three faces: one triangle
            triangle(loop[0], loop[2], loop[1]);
            continue;
        }
        const uint32_t mid = push(center, render::normalize(normal), out.vertices[loop[0]].uv);
        for (size_t i = 0; i < loop.size(); ++i) {
            const uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
            triangle(mid, b, a);
        }
    }
    require(out.indices.size() <= 1500000, "bevelEdges exceeds the index budget");
    m = std::move(out);
}

// ---- symmetrize {axis, keep: "positive"|"negative", at}: cut at the plane, keep one side, mirror it over.
void symmetrize(Mesh &m, const Json &op) {
    const int ax = axisIndex(op.getStr("axis", "x"), "symmetrize");
    const auto keep = op.getStr("keep", "positive");
    require(keep == "positive" || keep == "negative", "symmetrize keep must be positive or negative");
    const float at = number(op["at"], 0, "symmetrize at"), side = keep == "positive" ? 1.f : -1.f;
    float extent = 0;
    for (auto &v : m.vertices) extent = std::max({extent, std::fabs(v.pos.x), std::fabs(v.pos.y), std::fabs(v.pos.z)});
    const float eps = std::max(1e-6f, extent * 1e-6f);
    auto dist = [&](const ModelVertex &v) {
        const float d = side * (componentOf(v.pos, ax) - at);
        return std::fabs(d) <= eps ? 0.f : d;
    };
    auto onPlane = [&](ModelVertex v) {
        component(v.pos, ax) = at;
        return v;
    };
    auto mix = [&](const ModelVertex &a, const ModelVertex &b, float t) {
        ModelVertex v = a;
        v.pos = render::lerp(a.pos, b.pos, t);
        v.nrm = render::normalize(render::lerp(a.nrm, b.nrm, t));
        v.uv = {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t};
        return onPlane(v);
    };
    Mesh half;
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        ModelVertex p[3] = {m.vertices[m.indices[i]], m.vertices[m.indices[i + 1]], m.vertices[m.indices[i + 2]]};
        float d[3] = {dist(p[0]), dist(p[1]), dist(p[2])};
        if (d[0] <= 0 && d[1] <= 0 && d[2] <= 0) continue; // the other side, or lying in the plane
        std::vector<ModelVertex> poly;
        for (int k = 0; k < 3; ++k) {
            const int n = (k + 1) % 3;
            if (d[k] >= 0) poly.push_back(d[k] == 0 ? onPlane(p[k]) : p[k]);
            if ((d[k] > 0 && d[n] < 0) || (d[k] < 0 && d[n] > 0)) poly.push_back(mix(p[k], p[n], d[k] / (d[k] - d[n])));
        }
        for (size_t k = 1; k + 1 < poly.size(); ++k) {
            const uint32_t base = uint32_t(half.vertices.size());
            half.vertices.insert(half.vertices.end(), {poly[0], poly[k], poly[k + 1]});
            half.indices.insert(half.indices.end(), {base, base + 1, base + 2});
        }
    }
    require(!half.indices.empty(), "symmetrize kept nothing (is the mesh on the other side of the plane?)");
    // Seam normals: nearly in-plane normals lose their axis component so smooth surfaces join without a crease.
    for (auto &v : half.vertices)
        if (componentOf(v.pos, ax) == at && std::fabs(componentOf(v.nrm, ax)) < .5f) {
            component(v.nrm, ax) = 0;
            v.nrm = render::normalize(v.nrm);
        }
    Mesh outMesh = half;
    const uint32_t base = uint32_t(outMesh.vertices.size());
    for (auto v : half.vertices) {
        component(v.pos, ax) = 2 * at - componentOf(v.pos, ax);
        component(v.nrm, ax) = -componentOf(v.nrm, ax);
        v.tangent.w = -v.tangent.w;
        outMesh.vertices.push_back(v);
    }
    for (size_t i = 0; i < half.indices.size(); i += 3)
        outMesh.indices.insert(outMesh.indices.end(), {base + half.indices[i], base + half.indices[i + 2], base + half.indices[i + 1]});
    require(outMesh.vertices.size() <= 500000, "symmetrize exceeds the vertex budget");
    m = std::move(outMesh);
}

// ---- reflect {axis}: mirror in place (winding flipped so faces stay outward); used for mirrored node copies.
void reflect(Mesh &m, const Json &op) {
    const int ax = axisIndex(op.getStr("axis", "x"), "reflect");
    for (auto &v : m.vertices) {
        component(v.pos, ax) = -componentOf(v.pos, ax);
        component(v.nrm, ax) = -componentOf(v.nrm, ax);
        v.tangent.w = -v.tangent.w;
    }
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) std::swap(m.indices[i + 1], m.indices[i + 2]);
}

// ---- snapping
namespace {
float3 closestOnSegment(float3 p, float3 a, float3 b) {
    const float3 e = b - a;
    const float l = render::dot(e, e);
    const float t = l > 0 ? std::clamp(render::dot(p - a, e) / l, 0.f, 1.f) : 0.f;
    return a + e * t;
}
// Ericson, Real-Time Collision Detection 5.1.5.
float3 closestOnTriangle(float3 p, float3 a, float3 b, float3 c) {
    const float3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = render::dot(ab, ap), d2 = render::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const float3 bp = p - b;
    const float d3 = render::dot(ab, bp), d4 = render::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const float3 cp = p - c;
    const float d5 = render::dot(ab, cp), d6 = render::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denom = 1.f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}
template <class F> void forEachTriangle(const Model &model, const std::string &only, const std::string &skip, F &&f) {
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        if (!only.empty() && node.name != only) continue;
        if (!skip.empty() && node.name == skip) continue;
        const auto &world = model.bindWorld[i];
        for (const auto &primitive : model.meshes[size_t(node.mesh)].primitives)
            for (uint32_t j = 0; j + 2 < primitive.indexCount; j += 3) {
                const uint32_t *ix = &model.indices[primitive.firstIndex + j];
                f(int(i), world.transformPoint(model.vertices[ix[0]].pos), world.transformPoint(model.vertices[ix[1]].pos),
                  world.transformPoint(model.vertices[ix[2]].pos));
            }
    }
}
} // namespace

Json snapPoint(const Model &model, float3 point, const Json &options) {
    require(std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z), "snap point must be finite");
    const float radius = number(options["radius"], .05f, "snap radius");
    const float grid = number(options["grid"], 0, "snap grid");
    require(radius >= 0 && grid >= 0, "snap radius and grid must not be negative");
    std::vector<std::string> targets{"vertex", "edge", "face", "grid"};
    if (options["targets"].isArray()) {
        targets.clear();
        for (auto &t : options["targets"].items()) {
            const auto s = t.str();
            require(s == "vertex" || s == "edge" || s == "face" || s == "grid", "snap targets are vertex, edge, face, grid");
            targets.push_back(s);
        }
    }
    const std::string only = options.getStr("node"), skip = options.getStr("exclude");
    struct Best { float d = std::numeric_limits<float>::max(); float3 p{}, n{}; int node = -1; } best[3];
    forEachTriangle(model, only, skip, [&](int node, float3 a, float3 b, float3 c) {
        const float3 n = render::normalize(render::cross(b - a, c - a));
        auto offer = [&](int kind, float3 q) {
            const float d = render::length(q - point);
            if (d < best[kind].d) best[kind] = {d, q, n, node};
        };
        for (float3 q : {a, b, c}) offer(0, q);
        offer(1, closestOnSegment(point, a, b));
        offer(1, closestOnSegment(point, b, c));
        offer(1, closestOnSegment(point, c, a));
        offer(2, closestOnTriangle(point, a, b, c));
    });
    auto r = Json::object();
    for (auto &t : targets) {
        const int kind = t == "vertex" ? 0 : t == "edge" ? 1 : t == "face" ? 2 : 3;
        if (kind == 3) {
            if (grid <= 0) continue;
            const float3 q{std::round(point.x / grid) * grid, std::round(point.y / grid) * grid, std::round(point.z / grid) * grid};
            r.set("kind", Json::string("grid"));
            r.set("position", array3(q));
            r.set("distance", Json::number(double(render::length(q - point)), 6));
            return r;
        }
        if (best[kind].node < 0 || best[kind].d > radius) continue;
        r.set("kind", Json::string(t));
        r.set("position", array3(best[kind].p));
        r.set("normal", array3(best[kind].n));
        r.set("node", Json::string(model.nodes[size_t(best[kind].node)].name));
        r.set("distance", Json::number(double(best[kind].d), 6));
        return r;
    }
    r.set("kind", Json::string("none"));
    r.set("position", array3(point));
    r.set("distance", Json::number(int64_t(0)));
    return r;
}

// Rotation turning +Y to `up` with `forward` (projected) as +Z; quaternion from the basis columns.
quat basisRotation(float3 up, float3 forward) {
    const float3 y = render::normalize(up);
    float3 z = forward - y * render::dot(forward, y);
    if (render::length(z) < 1e-5f) {
        const float3 alt = std::fabs(y.y) < .9f ? float3{0, 1, 0} : float3{0, 0, 1};
        z = alt - y * render::dot(alt, y);
    }
    z = render::normalize(z);
    const float3 x = render::cross(y, z);
    const float m00 = x.x, m11 = y.y, m22 = z.z, trace = m00 + m11 + m22;
    quat q{};
    if (trace > 0) {
        const float s = std::sqrt(trace + 1) * 2;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s * .25f};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {s * .25f, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(y.x + x.y) / s, s * .25f, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, s * .25f, (x.y - y.x) / s};
    }
    return render::qnormalize(q);
}

// ---- placeOnSurface: options {origin, direction (ray; default: closest point to origin), offset, align, spin,
// forward}. Sets the node's translation (and rotation when align) in its parent's space; returns the new document.
Json placeOnSurface(const Json &document, const std::string &nodeId, const std::string &onto, const Json &options,
                    GeometryCache *cache) {
    require(nodeId != onto, "a node cannot be placed on itself");
    Json doc = document;
    Json *target = nullptr;
    for (auto &n : doc.member("nodes").itemsMut())
        if (n.getStr("id") == nodeId) target = &n;
    require(target != nullptr, "unknown node '" + nodeId + "'");
    const auto built = build(document, nullptr, cache);
    const auto &model = *built.model;
    require(model.findNode(onto) >= 0, "unknown surface node '" + onto + "'");
    const int index = model.findNode(nodeId);
    require(index >= 0, "node is not part of the built model");
    const float3 origin = vector3(options["origin"], {0, 0, 0}, "place origin");
    bool found = false;
    float3 position{}, normal{};
    if (options.has("direction")) {
        const float3 dir = render::normalize(vector3(options["direction"], {0, -1, 0}, "place direction"));
        float best = std::numeric_limits<float>::max();
        forEachTriangle(model, onto, "", [&](int, float3 a, float3 b, float3 c) {
            const float3 e1 = b - a, e2 = c - a, pv = render::cross(dir, e2);
            const float det = render::dot(e1, pv);
            if (std::fabs(det) < 1e-12f) return;
            const float inv = 1.f / det;
            const float3 tv = origin - a;
            const float u = render::dot(tv, pv) * inv;
            if (u < 0 || u > 1) return;
            const float3 qv = render::cross(tv, e1);
            const float v = render::dot(dir, qv) * inv;
            if (v < 0 || u + v > 1) return;
            const float t = render::dot(e2, qv) * inv;
            if (t <= 0 || t >= best) return;
            best = t;
            found = true;
            position = origin + dir * t;
            normal = render::normalize(render::cross(e1, e2));
            if (render::dot(normal, dir) > 0) normal = -normal;
        });
        require(found, "place ray misses '" + onto + "'");
    } else {
        auto opts = Json::object();
        opts.set("node", Json::string(onto));
        opts.set("radius", Json::number(1e6));
        auto targets = Json::array();
        targets.push(Json::string("face"));
        opts.set("targets", targets);
        auto s = snapPoint(model, origin, opts);
        require(s.getStr("kind") == "face", "surface node '" + onto + "' has no faces");
        position = vector3(s["position"], {}, "position");
        normal = vector3(s["normal"], {0, 1, 0}, "normal");
        // Closed surfaces: face the side the origin is on.
        if (render::length(origin - position) > 1e-6f && render::dot(origin - position, normal) < 0) normal = -normal;
    }
    const float offset = number(options["offset"], 0, "place offset");
    const int parent = model.nodes[size_t(index)].parent;
    const render::mat4 parentInverse = parent >= 0 ? model.bindWorld[size_t(parent)].inverse() : render::mat4{};
    auto toParentDir = [&](float3 v) { return parentInverse.transformPoint(v) - parentInverse.transformPoint({}); };
    target->set("translation", array3(parentInverse.transformPoint(position + normal * offset)));
    if (options["align"].isNull() || options["align"].boolean()) {
        const float3 forward = vector3(options["forward"], {0, 0, 1}, "place forward");
        quat q = basisRotation(render::normalize(toParentDir(normal)), toParentDir(forward));
        const float spin = number(options["spin"], 0, "place spin");
        if (spin != 0) q = render::qnormalize(q * quat::axisAngle({0, 1, 0}, spin * kPi / 180.f));
        target->set("rotation", quatJson(q));
    }
    return doc;
}

// ---- mirrorNode: a copy of a top-level node reflected across its parent's plane axis = 0. Translation and rotation
// are reflected (S R S keeps a proper rotation) and the geometry gets a reflect modifier in local space; children are
// not copied (mirror them one by one).
Json mirrorNode(const Json &document, const std::string &nodeId, const std::string &newId, const std::string &axis) {
    const int ax = axisIndex(axis, "mirror");
    require(!newId.empty() && newId != nodeId, "mirror needs a new node id");
    Json doc = document;
    const Json *source = nullptr;
    for (auto &n : doc["nodes"].items()) {
        require(n.getStr("id") != newId, "node '" + newId + "' already exists");
        if (n.getStr("id") == nodeId) source = &n;
    }
    require(source != nullptr, "unknown node '" + nodeId + "'");
    require(!source->has("instance"), "mirror an instance by mirroring its pattern or part instead");
    Json copy = *source;
    copy.set("id", Json::string(newId));
    if (copy["translation"].isArray()) {
        Json t = copy["translation"];
        require(t.size() == 3 && t[size_t(ax)].isNumber(), "mirror needs a plain numeric translation");
        t.itemsMut()[size_t(ax)] = Json::number(-t[size_t(ax)].toDouble(), 8);
        copy.set("translation", t);
    }
    if (copy["rotation"].isArray()) {
        Json r = copy["rotation"];
        for (int k = 0; k < 3; ++k)
            if (k != ax) {
                require(r.size() == 4 && r[size_t(k)].isNumber(), "mirror needs a plain numeric rotation");
                r.itemsMut()[size_t(k)] = Json::number(-r[size_t(k)].toDouble(), 8);
            }
        copy.set("rotation", r);
    }
    if (copy["geometry"].isObject()) {
        Json g = copy["geometry"];
        Json mods = g["modifiers"].isArray() ? g["modifiers"] : Json::array();
        auto m = Json::object();
        m.set("kind", Json::string("reflect"));
        m.set("axis", Json::string(axis));
        mods.push(m);
        g.set("modifiers", mods);
        copy.set("geometry", g);
    }
    doc.member("nodes").push(copy);
    return doc;
}
} // namespace aiverse::modeling
