// Stage M9: curves and curve-driven geometry (docs/modeling.md "Curves").
// sampleCurve turns a curve description (point list, centripetal Catmull-Rom, cubic Bezier, circle, rounded
// rectangle, rounded polyline corners, arclength resampling) into points; sweepGeometry, loftGeometry and
// latheGeometry build surfaces on a (ring x profile) grid with caps, twist, scale, UVs along arclength and optional
// smooth normals. The `extrude`, `sweep` and `lathe` geometry kinds route here; plain point lists keep their meaning.
//
// GPU-TWIN: exempt — authoring-time construction from a bounded description (at most 4096 path and 512 profile
// samples, evaluated once per document build and cached by GeometryCache); the frame transport along a path is
// sequential. Bulk work on the result goes through the twinned mesh operations (GpuMeshOps.h).
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
namespace aiverse::modeling {
namespace {
constexpr float pi = 3.14159265358979323846f;
constexpr size_t kMaxPathSamples = 4096, kMaxProfileSamples = 512;

float3 point(const Json &v, int dims, const char *what) {
    require(v.isArray() && int(v.size()) == dims, std::string(what) + " point needs " + std::to_string(dims) + " coordinates");
    float3 p{number(v[0], 0, what), number(v[1], 0, what), dims == 3 ? number(v[2], 0, what) : 0.f};
    return p;
}
std::vector<float3> points(const Json &j, int dims, size_t minimum, const char *what) {
    require(j.isArray() && j.size() >= minimum && j.size() <= 1024,
            std::string(what) + " needs " + std::to_string(minimum) + "..1024 points");
    std::vector<float3> out;
    for (auto &v : j.items())
        out.push_back(point(v, dims, what));
    return out;
}
int samplesOf(const Json &s, int fallback, int lo, int hi, const char *what) {
    const auto n = s.getInt("samples", fallback);
    require(n >= lo && n <= hi, std::string(what) + " samples outside " + std::to_string(lo) + ".." + std::to_string(hi));
    return int(n);
}
// Centripetal Catmull-Rom (Barry-Goldman) between p1 and p2 at u in [0, 1].
float3 catmullRom(float3 p0, float3 p1, float3 p2, float3 p3, float u) {
    auto knot = [](float3 a, float3 b) { return std::max(std::sqrt(length(b - a)), 1e-4f); };
    const float t0 = 0, t1 = t0 + knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
    const float t = t1 + (t2 - t1) * u;
    auto mix = [](float3 a, float3 b, float ta, float tb, float tt) { return a * ((tb - tt) / (tb - ta)) + b * ((tt - ta) / (tb - ta)); };
    const float3 a1 = mix(p0, p1, t0, t1, t), a2 = mix(p1, p2, t1, t2, t), a3 = mix(p2, p3, t2, t3, t);
    const float3 b1 = mix(a1, a2, t0, t2, t), b2 = mix(a2, a3, t1, t3, t);
    return mix(b1, b2, t1, t2, t);
}
float3 bezier(float3 a, float3 b, float3 c, float3 d, float t) {
    const float s = 1 - t;
    return a * (s * s * s) + b * (3 * s * s * t) + c * (3 * s * t * t) + d * (t * t * t);
}
// Polyline with every corner replaced by a circular arc of `radius` (clamped to half of the shorter adjacent edge).
std::vector<float3> roundCorners(const std::vector<float3> &p, bool closed, float radius, int steps) {
    std::vector<float3> out;
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) {
        const bool end = !closed && (i == 0 || i + 1 == n);
        if (end) { out.push_back(p[i]); continue; }
        const float3 prev = p[(i + n - 1) % n], cur = p[i], next = p[(i + 1) % n];
        const float3 a = cur - prev, b = next - cur;
        const float la = length(a), lb = length(b);
        if (la < 1e-6f || lb < 1e-6f) { out.push_back(cur); continue; }
        const float3 da = a * (1 / la), db = b * (1 / lb);
        const float cosTurn = std::clamp(dot(da, db), -1.f, 1.f), turn = std::acos(cosTurn);
        if (turn < 1e-3f || turn > pi - 1e-3f) { out.push_back(cur); continue; }
        // Tangent length from the corner for an arc of radius r: r * tan(turn / 2).
        const float r = std::min(radius, std::min(la, lb) * .5f / std::tan(turn * .5f));
        const float cut = r * std::tan(turn * .5f);
        const float3 s = cur - da * cut, e = cur + db * cut;
        const float3 bis = normalize(db - da);
        const float3 centre = cur + bis * (r / std::cos(turn * .5f));
        const float3 u = s - centre, w = e - centre;
        for (int k = 0; k <= steps; ++k) {   // slerp between the two radii keeps the arc circular
            const float t = float(k) / float(steps), angle = turn;
            const float sa = std::sin(angle);
            out.push_back(centre + u * (std::sin((1 - t) * angle) / sa) + w * (std::sin(t * angle) / sa));
        }
    }
    return out;
}
std::vector<float3> resample(const std::vector<float3> &p, bool closed, int count) {
    require(count >= 2 && size_t(count) <= kMaxPathSamples, "resample count outside 2..4096");
    std::vector<float> acc{0};
    const size_t edges = closed ? p.size() : p.size() - 1;
    for (size_t i = 0; i < edges; ++i)
        acc.push_back(acc.back() + length(p[(i + 1) % p.size()] - p[i]));
    require(acc.back() > 1e-6f, "curve has zero length");
    std::vector<float3> out;
    const int steps = closed ? count : count - 1;
    size_t seg = 0;
    for (int k = 0; k < count; ++k) {
        const float target = acc.back() * float(k) / float(steps);
        while (seg + 1 < edges && acc[seg + 1] < target) ++seg;
        const float span = acc[seg + 1] - acc[seg], t = span > 0 ? std::clamp((target - acc[seg]) / span, 0.f, 1.f) : 0.f;
        out.push_back(p[seg] + (p[(seg + 1) % p.size()] - p[seg]) * t);
    }
    return out;
}
bool flag(const Json &s, const char *key, bool fallback) {
    if (!s.has(key)) return fallback;
    require(s[key].type() == Json::Type::Bool, std::string(key) + " must be boolean");
    return s[key].boolean();
}
float2 xy(float3 p) { return {p.x, p.y}; }
float cross2(float2 a, float2 b, float2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
float signedArea(const std::vector<float2> &p) {
    float a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const auto u = p[i], v = p[(i + 1) % p.size()];
        a += u.x * v.y - u.y * v.x;
    }
    return a * .5f;
}
// Ear clipping of a simple polygon given counter-clockwise. Collinear vertices that no ear can take are dropped.
std::vector<std::array<int, 3>> triangulateCcw(const std::vector<float2> &p) {
    for (size_t i = 0; i < p.size(); ++i)
        for (size_t j = i + 1; j < p.size(); ++j) {
            const size_t ni = (i + 1) % p.size(), nj = (j + 1) % p.size();
            if (ni == j || nj == i) continue;
            require(!(cross2(p[i], p[ni], p[j]) * cross2(p[i], p[ni], p[nj]) < 0 &&
                      cross2(p[j], p[nj], p[i]) * cross2(p[j], p[nj], p[ni]) < 0),
                    "self-intersecting profile");
        }
    std::vector<int> ids(p.size());
    std::iota(ids.begin(), ids.end(), 0);
    std::vector<std::array<int, 3>> out;
    while (ids.size() > 3) {
        bool found = false;
        for (size_t k = 0; k < ids.size() && !found; ++k) {
            const int a = ids[(k + ids.size() - 1) % ids.size()], b = ids[k], c = ids[(k + 1) % ids.size()];
            if (cross2(p[a], p[b], p[c]) <= 1e-9f) continue;
            bool inside = false;
            for (int v : ids)
                if (v != a && v != b && v != c && cross2(p[a], p[b], p[v]) >= 0 && cross2(p[b], p[c], p[v]) >= 0 &&
                    cross2(p[c], p[a], p[v]) >= 0)
                    inside = true;
            if (inside) continue;
            out.push_back({a, b, c});
            ids.erase(ids.begin() + ptrdiff_t(k));
            found = true;
        }
        if (found) continue;
        for (size_t k = 0; k < ids.size() && !found; ++k) {   // drop a collinear vertex
            const int a = ids[(k + ids.size() - 1) % ids.size()], b = ids[k], c = ids[(k + 1) % ids.size()];
            if (std::abs(cross2(p[a], p[b], p[c])) <= 1e-7f) { ids.erase(ids.begin() + ptrdiff_t(k)); found = true; }
        }
        require(found, "cannot triangulate profile (duplicate or overlapping edges)");
    }
    if (std::abs(cross2(p[ids[0]], p[ids[1]], p[ids[2]])) > 1e-12f) out.push_back({ids[0], ids[1], ids[2]});
    return out;
}

void emitTriangle(Mesh &m, const std::array<ModelVertex, 3> &v) {
    for (const auto &x : v) {
        m.indices.push_back(uint32_t(m.vertices.size()));
        m.vertices.push_back(x);
    }
    require(m.vertices.size() <= 500000 && m.indices.size() <= 1500000, "geometry budget exceeded");
}
ModelVertex vertex(float3 p, float3 n, float2 uv) {
    ModelVertex v{};
    v.pos = p;
    v.nrm = n;
    v.uv = uv;
    return v;
}
// Degenerate: two corners coincide exactly (pole and axis points), or the area is ~0. The exact test comes first: with
// fused multiply-add (arm64, -ffp-contract) cross(b - a, c - a) of a triangle with b == c is not exactly zero.
bool degenerate(float3 a, float3 b, float3 c) {
    auto same = [](float3 p, float3 q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    return same(a, b) || same(b, c) || same(a, c) || length(cross(b - a, c - a)) < 1e-10f;
}
void flatTriangle(Mesh &m, float3 a, float3 b, float3 c, float2 ua, float2 ub, float2 uc) {
    if (degenerate(a, b, c)) return;
    auto n = cross(b - a, c - a);
    n = normalize(n);
    emitTriangle(m, {vertex(a, n, ua), vertex(b, n, ub), vertex(c, n, uc)});
}

// A surface on a grid: rings (j) of profile points (k). Quads (j,k) (j,k+1) (j+1,k+1) (j+1,k); `flip` reverses them.
// UVs: u = profile arclength fraction, v = ring distance in metres.
struct Grid {
    std::vector<std::vector<float3>> rings;
    bool closedRings = false, closedProfile = false, flip = false, smooth = false;
};
void emitGrid(Mesh &m, const Grid &g) {
    const size_t J = g.rings.size(), K = g.rings.front().size();
    const size_t qj = g.closedRings ? J : J - 1, qk = g.closedProfile ? K : K - 1;
    auto at = [&](size_t j, size_t k) { return g.rings[j % J][k % K]; };
    // u per profile column (mean over rings), v per ring (mean distance between consecutive rings)
    std::vector<float> u(K + 1, 0.f), v(J + 1, 0.f);
    for (size_t k = 0; k < qk; ++k) {
        float d = 0;
        for (size_t j = 0; j < J; ++j) d += length(at(j, k + 1) - at(j, k));
        u[k + 1] = u[k] + d / float(J);
    }
    if (u[qk] > 1e-9f) for (auto &x : u) x /= u[qk];
    for (size_t j = 0; j < qj; ++j) {
        float d = 0;
        for (size_t k = 0; k < K; ++k) d += length(at(j + 1, k) - at(j, k));
        v[j + 1] = v[j] + d / float(K);
    }
    std::vector<float3> normals;
    if (g.smooth) {
        normals.assign(J * K, float3{});
        for (size_t j = 0; j < qj; ++j)
            for (size_t k = 0; k < qk; ++k) {
                const float3 a = at(j, k), b = at(j, k + 1), c = at(j + 1, k + 1), d = at(j + 1, k);
                float3 n = cross(b - a, c - a) + cross(c - a, d - a);
                if (g.flip) n = n * -1.f;
                for (auto [jj, kk] : {std::pair{j, k}, std::pair{j, k + 1}, std::pair{j + 1, k + 1}, std::pair{j + 1, k}})
                    normals[(jj % J) * K + kk % K] = normals[(jj % J) * K + kk % K] + n;
            }
        for (auto &n : normals) n = length(n) > 1e-12f ? normalize(n) : float3{0, 1, 0};
    }
    // Smooth surfaces share one vertex per grid point (the seam column and row are separate for their UVs).
    std::vector<uint32_t> shared;
    if (g.smooth) shared.assign((qj + 1) * (qk + 1), UINT32_MAX);
    auto sharedVertex = [&](size_t j, size_t k) {
        uint32_t &id = shared[j * (qk + 1) + k];
        if (id == UINT32_MAX) {
            id = uint32_t(m.vertices.size());
            m.vertices.push_back(vertex(at(j, k), normals[(j % J) * K + k % K], float2{u[k], v[j]}));
            require(m.vertices.size() <= 500000, "geometry budget exceeded");
        }
        return id;
    };
    for (size_t j = 0; j < qj; ++j)
        for (size_t k = 0; k < qk; ++k) {
            std::array<std::pair<size_t, size_t>, 4> c{{{j, k}, {j, k + 1}, {j + 1, k + 1}, {j + 1, k}}};
            if (g.flip) std::swap(c[1], c[3]);
            auto pos = [&](int i) { return at(c[i].first, c[i].second); };
            auto uv = [&](int i) { return float2{u[c[i].second], v[c[i].first]}; };
            for (auto tri : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
                if (!g.smooth) {
                    flatTriangle(m, pos(tri[0]), pos(tri[1]), pos(tri[2]), uv(tri[0]), uv(tri[1]), uv(tri[2]));
                    continue;
                }
                if (degenerate(pos(tri[0]), pos(tri[1]), pos(tri[2]))) continue;
                for (int i = 0; i < 3; ++i) m.indices.push_back(sharedVertex(c[tri[i]].first, c[tri[i]].second));
                require(m.indices.size() <= 1500000, "geometry budget exceeded");
            }
        }
}
// Flat cap: polygon (CCW in the local 2D frame) mapped to 3D; `outward` is the side the cap must face.
void emitCap(Mesh &m, const std::vector<float2> &poly, const std::vector<std::array<int, 3>> &tris, const std::vector<float3> &world,
             float3 outward) {
    float2 lo{1e30f, 1e30f}, hi{-1e30f, -1e30f};
    for (auto p : poly) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)}; }
    const float s = std::max({hi.x - lo.x, hi.y - lo.y, 1e-6f});
    auto uv = [&](int i) { return float2{(poly[i].x - lo.x) / s, (poly[i].y - lo.y) / s}; };
    for (auto t : tris) {
        auto a = t[0], b = t[1], c = t[2];
        if (dot(cross(world[b] - world[a], world[c] - world[a]), outward) < 0) std::swap(b, c);
        flatTriangle(m, world[a], world[b], world[c], uv(a), uv(b), uv(c));
    }
}
bool smoothType(const Json &spec) {
    if (!spec.isObject()) return false;
    const auto type = spec.getStr("type", "polyline");
    return type == "catmullRom" || type == "bezier" || type == "circle" || (type == "polyline" && spec.has("round"));
}
float3 rotateDegrees(float3 p, float3 euler) {
    const float k = pi / 180;
    const quat q = quat::axisAngle({0, 1, 0}, euler.y * k) * quat::axisAngle({1, 0, 0}, euler.x * k) * quat::axisAngle({0, 0, 1}, euler.z * k);
    return q.rotate(p);
}
float2 scale2(const Json &v, const char *what) {
    if (v.isNull()) return {1, 1};
    if (v.isNumber()) { const float s = number(v, 1, what); require(s > 0, std::string(what) + " must be positive"); return {s, s}; }
    require(v.isArray() && v.size() == 2, std::string(what) + " must be a number or [x, y]");
    const float2 s{number(v[0], 1, what), number(v[1], 1, what)};
    require(s.x > 0 && s.y > 0, std::string(what) + " must be positive");
    return s;
}
// Profile in 2D, counter-clockwise when closed (returns whether it was reversed).
std::vector<float2> profile2(const Json &spec, bool closedDefault, bool &closed) {
    const auto c = sampleCurve(spec, 2, closedDefault);
    closed = c.closed;
    require(c.points.size() >= (closed ? 3u : 2u) && c.points.size() <= kMaxProfileSamples, "profile needs 3..512 samples");
    std::vector<float2> p;
    for (auto q : c.points) p.push_back(xy(q));
    if (closed) {
        const float a = signedArea(p);
        require(std::abs(a) > 1e-9f, "profile has zero area");
        if (a < 0) std::reverse(p.begin(), p.end());
    }
    return p;
}
} // namespace

CurveSamples sampleCurve(const Json &spec, int dims, bool closedDefault) {
    require(dims == 2 || dims == 3, "curve dimension must be 2 or 3");
    CurveSamples out;
    out.closed = closedDefault;
    if (spec.isArray()) {
        out.points = points(spec, dims, 2, "curve");
    } else {
        require(spec.isObject(), "curve must be a point list or an object");
        const auto type = spec.getStr("type", "polyline");
        if (spec.has("closed")) {
            require(spec["closed"].type() == Json::Type::Bool, "curve closed must be boolean");
            out.closed = spec["closed"].boolean();
        }
        const float3 centre = spec.has("center") ? point(spec["center"], dims, "curve center") : float3{};
        auto planar = [&](float a, float b) { return dims == 2 ? float3{a, b, 0} : float3{a, 0, b}; };
        if (type == "polyline") {
            out.points = points(spec["points"], dims, 2, "polyline");
            if (spec.has("round")) {
                const float r = number(spec["round"], 0, "round");
                require(r >= 0, "round must be nonnegative");
                if (r > 0) out.points = roundCorners(out.points, out.closed, r, samplesOf(spec, 6, 1, 64, "round"));
            }
        } else if (type == "catmullRom") {
            const auto p = points(spec["points"], dims, 2, "catmullRom");
            const int steps = samplesOf(spec, 8, 1, 64, "catmullRom");
            const size_t n = p.size(), segs = out.closed ? n : n - 1;
            // axisEnds (set by lathe): an end on the axis (x = 0) mirrors its neighbour across the axis, so the
            // revolved surface meets the axis at a right angle (a dome, not a point).
            const bool axisEnds = spec.getBool("axisEnds", false);
            auto get = [&](long i) {
                if (out.closed) return p[size_t((i % long(n) + long(n)) % long(n))];
                if (i < 0) return axisEnds && std::abs(p[0].x) < 1e-6f ? float3{-p[1].x, p[1].y, p[1].z} : p[0] * 2.f - p[1];
                if (i >= long(n))
                    return axisEnds && std::abs(p[n - 1].x) < 1e-6f ? float3{-p[n - 2].x, p[n - 2].y, p[n - 2].z} : p[n - 1] * 2.f - p[n - 2];
                return p[size_t(i)];
            };
            for (size_t s = 0; s < segs; ++s)
                for (int k = 0; k < steps; ++k)
                    out.points.push_back(catmullRom(get(long(s) - 1), get(long(s)), get(long(s) + 1), get(long(s) + 2), float(k) / float(steps)));
            if (!out.closed) out.points.push_back(p.back());
        } else if (type == "bezier") {
            const auto p = points(spec["points"], dims, 3, "bezier");
            const int steps = samplesOf(spec, 12, 1, 64, "bezier");
            require(out.closed ? p.size() % 3 == 0 : p.size() % 3 == 1,
                    "bezier needs anchor, handle, handle, anchor ... (3k+1 points open, 3k closed)");
            const size_t segs = out.closed ? p.size() / 3 : (p.size() - 1) / 3;
            for (size_t s = 0; s < segs; ++s)
                for (int k = 0; k < steps; ++k)
                    out.points.push_back(bezier(p[3 * s], p[3 * s + 1], p[3 * s + 2], p[(3 * s + 3) % p.size()], float(k) / float(steps)));
            if (!out.closed) out.points.push_back(p.back());
        } else if (type == "circle") {
            const float r = number(spec["radius"], .5f, "circle radius");
            require(r > 0, "circle radius must be positive");
            const int n = samplesOf(spec, 32, 3, 1024, "circle");
            const float arc = number(spec["angle"], 360, "circle angle");
            require(arc > 0 && arc <= 360, "circle angle outside (0, 360]");
            const bool full = arc >= 360;
            out.closed = full ? (spec.has("closed") ? out.closed : true) : out.closed;
            for (int k = 0; k < (full ? n : n + 1); ++k) {
                const float a = arc * pi / 180 * float(k) / float(n);
                out.points.push_back(centre + planar(r * std::cos(a), r * std::sin(a)));
            }
        } else if (type == "rect") {
            const auto size = spec["size"];
            require(size.isArray() && size.size() == 2, "rect size must be [width, height]");
            const float w = number(size[0], 1, "rect size") * .5f, h = number(size[1], 1, "rect size") * .5f;
            require(w > 0 && h > 0, "rect size must be positive");
            out.closed = spec.has("closed") ? out.closed : true;
            std::vector<float3> p{centre + planar(-w, -h), centre + planar(w, -h), centre + planar(w, h), centre + planar(-w, h)};
            const float r = number(spec["radius"], 0, "rect radius");
            require(r >= 0, "rect radius must be nonnegative");
            out.points = r > 0 ? roundCorners(p, true, std::min(r, std::min(w, h)), samplesOf(spec, 6, 1, 64, "rect")) : p;
        } else {
            require(false, "unknown curve type " + type + " (polyline, catmullRom, bezier, circle, rect)");
        }
        if (spec.has("resample")) {
            const auto count = spec.getInt("resample", 0);
            require(count >= 2 && count <= int(kMaxPathSamples), "resample outside 2..4096");
            out.points = resample(out.points, out.closed, int(count));
        }
    }
    // Drop consecutive duplicates (rounded corners and closing points can repeat).
    std::vector<float3> clean;
    for (auto p : out.points)
        if (clean.empty() || length(p - clean.back()) > 1e-6f) clean.push_back(p);
    if (out.closed && clean.size() > 1 && length(clean.front() - clean.back()) <= 1e-6f) clean.pop_back();
    out.points = std::move(clean);
    require(out.points.size() >= 2 && out.points.size() <= kMaxPathSamples, "curve needs 2..4096 samples");
    // offset (stage M10): parallel curve at a signed distance, mitred joins (limit 4x). 2D curves in (x, y), 3D curves
    // in (x, z) with y kept; positive is to the right of travel, i.e. outward for counter-clockwise closed curves.
    if (spec.isObject() && spec.has("offset")) {
        const float d = number(spec["offset"], 0, "curve offset");
        require(std::abs(d) <= 1000, "curve offset must be within +/-1000");
        auto ab = [&](float3 p) { return dims == 2 ? float2{p.x, p.y} : float2{p.x, p.z}; };
        const size_t n = out.points.size();
        auto rightOf = [&](size_t i, size_t j) {
            const float2 a = ab(out.points[i]), b = ab(out.points[j]);
            const float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
            return l > 1e-12f ? float2{dy / l, -dx / l} : float2{0, 0};
        };
        std::vector<float3> moved(n);
        for (size_t i = 0; i < n; ++i) {
            const bool first = i == 0 && !out.closed, last = i + 1 == n && !out.closed;
            const float2 n1 = first ? rightOf(0, 1) : rightOf((i + n - 1) % n, i);
            const float2 n2 = last ? rightOf(n - 2, n - 1) : rightOf(i, (i + 1) % n);
            float2 m{n1.x + n2.x, n1.y + n2.y};
            const float ml = std::sqrt(m.x * m.x + m.y * m.y);
            float k = d;
            if (ml > 1e-6f) {
                m = {m.x / ml, m.y / ml};
                const float c = m.x * n1.x + m.y * n1.y;
                k = d / std::max(c, .25f);
            } else {
                m = n1;
            }
            const float3 p = out.points[i];
            moved[i] = dims == 2 ? float3{p.x + m.x * k, p.y + m.y * k, p.z} : float3{p.x + m.x * k, p.y, p.z + m.y * k};
        }
        out.points = std::move(moved);
    }
    out.length.assign(1, 0.f);
    const size_t edges = out.closed ? out.points.size() : out.points.size() - 1;
    for (size_t i = 0; i < edges; ++i)
        out.length.push_back(out.length.back() + length(out.points[(i + 1) % out.points.size()] - out.points[i]));
    return out;
}

Json curveJson(const CurveSamples &c) {
    Json pts = Json::array();
    for (auto p : c.points) {
        Json q = Json::array();
        for (float x : {p.x, p.y, p.z}) q.push(Json::number(double(x), 5));
        pts.push(q);
    }
    Json r = Json::object();
    r.set("points", pts);
    r.set("closed", Json::fromBool(c.closed));
    r.set("length", Json::number(double(c.length.back()), 5));
    r.set("count", Json::number(int64_t(c.points.size())));
    return r;
}

Mesh sweepGeometry(const Json &s, const std::vector<float3> *fixedPath) {
    bool closedProfile = true;
    auto p = profile2(s["profile"], true, closedProfile);
    CurveSamples path;
    if (fixedPath) {
        path.points = *fixedPath;
        path.length = {0, length((*fixedPath)[1] - (*fixedPath)[0])};
    } else {
        require(!s["path"].isNull(), "sweep needs a path");
        path = sampleCurve(s["path"], 3, false);
    }
    const size_t N = path.points.size();
    const bool closedPath = path.closed;
    require(N >= (closedPath ? 3u : 2u), "sweep path needs at least 2 points (3 when closed)");
    const float total = path.length.back();
    const float twist = number(s["twist"], 0, "twist") * pi / 180;
    // scale: number, [start, end] numbers, or [[sx, sy], [sx, sy]] (profile axes), linear in path length.
    float2 s0{1, 1}, s1{1, 1};
    const auto &sv = s["scale"];
    if (sv.isArray() && sv.size() == 2 && (sv[0].isArray() || sv[0].isNumber())) {
        s0 = scale2(sv[0], "scale");
        s1 = scale2(sv[1], "scale");
    } else if (!sv.isNull()) {
        s0 = s1 = scale2(sv, "scale");
    }
    const bool fixedUp = s.has("up");
    const float3 up = fixedUp ? vector3(s["up"], {0, 1, 0}, "up") : float3{0, 1, 0};
    require(!fixedUp || length(up) > 1e-6f, "up must be nonzero");
    // Frames: parallel transport from u = +X (the original sweep), or `up` fixed (u = normalize(up x tangent)).
    std::vector<float3> T(N), U(N);
    float3 previous{1, 0, 0};
    for (size_t j = 0; j < N; ++j) {
        float3 t;
        if (closedPath) t = path.points[(j + 1) % N] - path.points[(j + N - 1) % N];
        else if (j == 0) t = path.points[1] - path.points[0];
        else if (j + 1 == N) t = path.points[j] - path.points[j - 1];
        else t = path.points[j + 1] - path.points[j - 1];
        require(length(t) > 1e-6f, "duplicate path points");
        t = normalize(t);
        float3 u;
        if (fixedUp) {
            u = cross(up, t);
            if (length(u) < 1e-4f) u = previous - t * dot(previous, t);
        } else {
            u = previous - t * dot(previous, t);
        }
        if (length(u) < 1e-4f) u = cross(std::abs(t.y) < .9f ? float3{0, 1, 0} : float3{1, 0, 0}, t);
        u = normalize(u);
        T[j] = t;
        U[j] = u;
        previous = u;
    }
    // Closed path: spread the transport's holonomy so the last ring meets the first without a seam twist.
    float closure = 0;
    if (closedPath && !fixedUp) {
        float3 u = U[N - 1] - T[0] * dot(U[N - 1], T[0]);
        if (length(u) > 1e-6f) {
            u = normalize(u);
            closure = std::atan2(dot(cross(u, U[0]), T[0]), dot(u, U[0]));
        }
    }
    const float closedTotal = closedPath ? path.length.back() : total;
    Grid g;
    g.closedRings = closedPath;
    g.closedProfile = closedProfile;
    g.smooth = flag(s, "smooth", (smoothType(s["profile"]) || smoothType(s["path"])));
    for (size_t j = 0; j < N; ++j) {
        const float f = closedTotal > 0 ? path.length[j] / closedTotal : 0;
        const float angle = twist * f + closure * f;
        const float2 sc{s0.x + (s1.x - s0.x) * f, s0.y + (s1.y - s0.y) * f};
        const float3 u0 = U[j], v0 = cross(T[j], U[j]);
        const float3 u = u0 * std::cos(angle) + v0 * std::sin(angle), v = v0 * std::cos(angle) - u0 * std::sin(angle);
        std::vector<float3> ring;
        for (auto q : p) ring.push_back(path.points[j] + u * (q.x * sc.x) + v * (q.y * sc.y));
        g.rings.push_back(std::move(ring));
    }
    Mesh m;
    const bool caps = closedProfile && !closedPath && (flag(s, "caps", true));
    if (caps) {
        const auto tris = triangulateCcw(p);
        emitCap(m, p, tris, g.rings.front(), T.front() * -1.f);
        emitCap(m, p, tris, g.rings.back(), T.back());
    }
    emitGrid(m, g);
    return m;
}

Mesh loftGeometry(const Json &s) {
    const auto &sections = s["sections"];
    require(sections.isArray() && sections.size() >= 2 && sections.size() <= 64, "loft needs 2..64 sections");
    struct Section { std::vector<float2> profile; float3 at, rotate; float2 scale; };
    std::vector<Section> secs;
    bool closed = true;
    size_t most = 0;
    for (size_t i = 0; i < sections.size(); ++i) {
        const auto &x = sections[i];
        require(x.isObject(), "loft section must be an object");
        bool c = true;
        Section sec{profile2(x["profile"], true, c), vector3(x["at"], {0, 0, float(i)}, "section at"),
                    vector3(x["rotate"], {0, 0, 0}, "section rotate"), scale2(x["scale"], "section scale")};
        require(i == 0 || c == closed, "loft sections must all be closed or all open");
        closed = c;
        most = std::max(most, sec.profile.size());
        secs.push_back(std::move(sec));
    }
    const auto count = s.getInt("samples", int64_t(std::max<size_t>(most, closed ? 3 : 2)));
    require(count >= (closed ? 3 : 2) && size_t(count) <= kMaxProfileSamples, "loft samples outside 3..512");
    // Resample every profile to `count` points by arclength; closed ones start at the point nearest +X of the centroid.
    std::vector<std::vector<float2>> local;
    for (auto &sec : secs) {
        std::vector<float3> q;
        for (auto p : sec.profile) q.push_back({p.x, p.y, 0});
        if (closed) {
            float3 c{};
            for (auto p : q) c = c + p;
            c = c * (1.f / float(q.size()));
            size_t best = 0;
            float bestAngle = 1e9f;
            for (size_t k = 0; k < q.size(); ++k) {
                const float a = std::abs(std::atan2(q[k].y - c.y, q[k].x - c.x));
                if (a < bestAngle - 1e-6f) { bestAngle = a; best = k; }
            }
            std::rotate(q.begin(), q.begin() + ptrdiff_t(best), q.end());
        }
        const auto r = resample(q, closed, int(count));
        std::vector<float2> p;
        for (auto x : r) p.push_back({x.x * sec.scale.x, x.y * sec.scale.y});
        local.push_back(std::move(p));
    }
    auto place = [&](size_t i, float2 p) { return secs[i].at + rotateDegrees({p.x, p.y, 0}, secs[i].rotate); };
    const bool smooth = flag(s, "smooth", true);
    const int steps = smooth && secs.size() > 2 ? int(s.getInt("steps", 8)) : 1;
    require(steps >= 1 && steps <= 64, "loft steps outside 1..64");
    Grid g;
    g.closedProfile = closed;
    g.smooth = flag(s, "smoothNormals", smooth);
    const size_t S = secs.size();
    for (size_t i = 0; i + 1 < S; ++i)
        for (int k = 0; k < steps; ++k) {
            const float t = float(k) / float(steps);
            std::vector<float3> ring;
            for (size_t c = 0; c < size_t(count); ++c) {
                auto get = [&](long j) {
                    if (j < 0) return place(0, local[0][c]) * 2.f - place(1, local[1][c]);
                    if (j >= long(S)) return place(S - 1, local[S - 1][c]) * 2.f - place(S - 2, local[S - 2][c]);
                    return place(size_t(j), local[size_t(j)][c]);
                };
                ring.push_back(steps == 1 ? get(long(i)) : catmullRom(get(long(i) - 1), get(long(i)), get(long(i) + 1), get(long(i) + 2), t));
            }
            g.rings.push_back(std::move(ring));
        }
    {
        std::vector<float3> ring;
        for (size_t c = 0; c < size_t(count); ++c) ring.push_back(place(S - 1, local[S - 1][c]));
        g.rings.push_back(std::move(ring));
    }
    // Sides face outward when the rings advance along the profile's own normal (local +Z).
    const float3 n0 = rotateDegrees({0, 0, 1}, secs.front().rotate);
    g.flip = dot(n0, secs.back().at - secs.front().at) < 0;
    Mesh m;
    const bool caps = closed && (flag(s, "caps", true));
    if (caps) {
        const float sign = g.flip ? -1.f : 1.f;
        for (size_t end : {size_t(0), S - 1}) {
            auto poly = local[end];
            std::vector<float3> world;
            for (auto p : poly) world.push_back(place(end, p));
            const auto tris = triangulateCcw(poly);
            const float3 n = rotateDegrees({0, 0, 1}, secs[end].rotate) * sign;
            emitCap(m, poly, tris, world, end == 0 ? n * -1.f : n);
        }
    }
    emitGrid(m, g);
    return m;
}

Mesh latheGeometry(const Json &s) {
    bool closed = false;
    Json profileSpec = s["profile"];
    if (profileSpec.isObject() && profileSpec.getStr("type") == "catmullRom" && !profileSpec.has("axisEnds"))
        profileSpec.set("axisEnds", Json::fromBool(true));
    auto p = profile2(profileSpec, false, closed);
    for (auto q : p) require(q.x >= 0, "lathe radius must be nonnegative");
    const auto seg = s.getInt("segments", 24);
    require(seg >= 3 && seg <= 256, "segments outside limits");
    const float angle = number(s["angle"], 360, "angle");
    require(angle > 0 && angle <= 360, "angle outside (0, 360]");
    const bool full = angle >= 360;
    const float a = angle * pi / 180;
    auto at = [&](float2 q, float t) { return float3{q.x * std::cos(t), q.y, -q.x * std::sin(t)}; };
    Grid g;
    g.closedRings = full;
    g.closedProfile = closed;
    g.flip = true;   // the original lathe winding: rings run around the axis, profile index upward
    g.smooth = flag(s, "smooth", smoothType(s["profile"]));
    for (long k = 0; k < (full ? seg : seg + 1); ++k) {
        std::vector<float3> ring;
        const float t = a * float(k) / float(seg);
        for (auto q : p) ring.push_back(at(q, t));
        g.rings.push_back(std::move(ring));
    }
    Mesh m;
    if (!full && flag(s, "caps", true)) {
        // Cap: the profile closed against the axis.
        std::vector<float2> poly = p;
        if (!closed) {
            if (poly.back().x > 1e-6f) poly.push_back({0, poly.back().y});
            if (poly.front().x > 1e-6f) poly.push_back({0, poly.front().y});
        }
        std::vector<float2> clean;
        for (auto q : poly)
            if (clean.empty() || std::abs(q.x - clean.back().x) + std::abs(q.y - clean.back().y) > 1e-7f) clean.push_back(q);
        if (clean.size() >= 3 && std::abs(signedArea(clean)) > 1e-9f) {
            if (signedArea(clean) < 0) std::reverse(clean.begin(), clean.end());
            const auto tris = triangulateCcw(clean);
            for (bool start : {true, false}) {
                const float t = start ? 0 : a;
                std::vector<float3> world;
                for (auto q : clean) world.push_back(at(q, t));
                const float3 motion{-std::sin(t), 0, -std::cos(t)};   // d(at)/dt direction for x > 0
                emitCap(m, clean, tris, world, start ? motion * -1.f : motion);
            }
        }
    }
    emitGrid(m, g);
    return m;
}
} // namespace aiverse::modeling
