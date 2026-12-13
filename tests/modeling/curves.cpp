// Modeling library M9: curves (polyline rounding, Catmull-Rom, Bezier, circle, rect, resample) and the geometry they
// drive (sweep with twist/scale/closed paths, loft, lathe with partial angle and caps). Surfaces are checked for
// watertightness (welded edge use), outward orientation (positive enclosed volume) and analytic volumes.
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
static int checks = 0;
static void check(bool b, const std::string &s) {
    ++checks;
    if (!b) throw std::runtime_error(s);
}
static bool throws(const std::function<void()> &f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
static const double pi = 3.14159265358979323846;
static double volume(const Mesh &m) {
    double v = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3) {
        const auto &a = m.vertices[m.indices[i]].pos, &b = m.vertices[m.indices[i + 1]].pos, &c = m.vertices[m.indices[i + 2]].pos;
        v += (double(a.x) * (double(b.y) * c.z - double(b.z) * c.y) - double(a.y) * (double(b.x) * c.z - double(b.z) * c.x) +
              double(a.z) * (double(b.x) * c.y - double(b.y) * c.x)) / 6;
    }
    return v;
}
// Directed edges after welding positions (1e-4 grid): closed and consistently wound means every edge (a,b) appears
// exactly once and (b,a) exactly once.
static size_t openEdges(const Mesh &m) {
    std::map<std::array<long, 3>, int> ids;
    auto id = [&](float3 p) {
        std::array<long, 3> k{std::lround(p.x * 1e4), std::lround(p.y * 1e4), std::lround(p.z * 1e4)};
        return ids.try_emplace(k, int(ids.size())).first->second;
    };
    std::map<std::pair<int, int>, int> edges;
    for (size_t i = 0; i < m.indices.size(); i += 3) {
        int v[3];
        for (int k = 0; k < 3; ++k) v[k] = id(m.vertices[m.indices[i + k]].pos);
        for (int k = 0; k < 3; ++k)
            if (v[k] != v[(k + 1) % 3]) ++edges[{v[k], v[(k + 1) % 3]}];
    }
    size_t bad = 0;
    for (auto &[e, n] : edges) {
        auto it = edges.find({e.second, e.first});
        if (n != 1 || it == edges.end() || it->second != 1) ++bad;
    }
    return bad;
}
static Mesh geo(const std::string &json) { return geometry(Json::parse(json)); }
static float3 at(const Json &curve, int dims, size_t i) {
    return sampleCurve(curve, dims).points[i];
}

int main() {
    try {
        // --- curves ---
        {
            auto c = sampleCurve(Json::parse(R"({"type":"catmullRom","points":[[0,0],[1,1],[2,0],[3,1]],"samples":10})"), 2);
            check(c.points.size() == 31, "catmullRom sample count");
            for (int k = 0; k < 4; ++k) {
                const auto p = c.points[size_t(k) * 10];
                check(std::abs(p.x - float(k)) < 1e-5f && std::abs(p.y - float(k % 2)) < 1e-5f, "catmullRom passes through control points");
            }
            auto closed = sampleCurve(Json::parse(R"({"type":"catmullRom","points":[[1,0],[0,1],[-1,0],[0,-1]],"closed":true,"samples":16})"), 2);
            check(closed.closed && closed.points.size() == 64, "closed catmullRom");
            double r = 0, rmin = 9, rmax = 0;
            for (auto p : closed.points) { r = std::hypot(p.x, p.y); rmin = std::min(rmin, r); rmax = std::max(rmax, r); }
            check(rmin > .8 && rmax < 1.05, "closed catmullRom through a diamond stays near the unit circle " + std::to_string(rmin));
            check(std::abs(closed.length.back() - 2 * pi) < .5, "closed catmullRom length");
        }
        {
            auto b = sampleCurve(Json::parse(R"({"type":"bezier","points":[[0,0,0],[0,1,0],[1,1,0],[1,0,0]],"samples":20})"), 3);
            check(b.points.size() == 21, "bezier samples");
            check(std::abs(b.points[10].x - .5f) < 1e-6f && std::abs(b.points[10].y - .75f) < 1e-6f, "bezier midpoint");
            check(throws([] { sampleCurve(Json::parse(R"({"type":"bezier","points":[[0,0],[1,1],[2,2],[3,3],[4,4]]})"), 2); }),
                  "bezier point count must be 3k+1");
        }
        {
            auto c = sampleCurve(Json::parse(R"({"type":"circle","radius":2,"samples":64})"), 2);
            check(c.closed && c.points.size() == 64, "circle closed by default");
            check(std::abs(c.length.back() - 4 * pi) < .02, "circle perimeter");
            auto xz = sampleCurve(Json::parse(R"({"type":"circle","radius":1,"samples":8})"), 3);
            check(std::abs(xz.points[2].z - 1) < 1e-6f && xz.points[2].y == 0, "3D circle lies in XZ");
            auto arc = sampleCurve(Json::parse(R"({"type":"circle","radius":1,"angle":90,"samples":9})"), 2);
            check(!arc.closed && arc.points.size() == 10, "arc is open with both ends");
            auto rect = sampleCurve(Json::parse(R"({"type":"rect","size":[2,1],"radius":0.25,"samples":8})"), 2);
            double area = 0;
            for (size_t i = 0; i < rect.points.size(); ++i) {
                auto a = rect.points[i], b = rect.points[(i + 1) % rect.points.size()];
                area += (double(a.x) * b.y - double(a.y) * b.x) / 2;
            }
            const double want = 2 - (4 - pi) * .0625;
            check(std::abs(area - want) < 2e-3, "rounded rect area " + std::to_string(area));
            auto rounded = sampleCurve(Json::parse(R"({"points":[[0,0],[1,0],[1,1]],"round":0.3,"samples":4})"), 2);
            check(rounded.points.size() == 7, "polyline corner rounding");
            auto res = sampleCurve(Json::parse(R"({"type":"rect","size":[2,2],"resample":40})"), 2);
            check(res.points.size() == 40, "resample count");
            for (size_t i = 0; i < 40; ++i) {
                const auto d = res.points[(i + 1) % 40] - res.points[i];
                check(std::abs(std::hypot(d.x, d.y) - .2) < 1e-4, "resample spacing is uniform");
            }
            check(throws([] { sampleCurve(Json::parse(R"({"type":"spiral"})"), 2); }), "unknown curve type rejected");
            check(throws([] { sampleCurve(Json::parse(R"({"type":"circle","samples":5000})"), 2); }), "sample limit");
            check(throws([] { sampleCurve(Json::parse(R"([[0,0,0]])"), 3); }), "single point rejected");
            check(at(Json::parse(R"([[1,2,3],[4,5,6]])"), 3, 1).z == 6, "point list is a polyline");
        }
        // --- sweep ---
        {
            // Circle along a straight path: a capped cylinder.
            auto m = geo(R"({"kind":"sweep","profile":{"type":"circle","radius":0.5,"samples":48},"path":[[0,0,0],[0,2,0]]})");
            check(openEdges(m) == 0, "swept cylinder is closed and consistently wound");
            const double want = 48 * .5 * .25 * std::sin(2 * pi / 48) * 2;
            check(std::abs(volume(m) - want) < 1e-4, "swept cylinder volume " + std::to_string(volume(m)));
            // Torus: circle swept along a closed circle; no caps, holonomy-free seam.
            auto t = geo(R"({"kind":"sweep","profile":{"type":"circle","radius":0.25,"samples":24},"path":{"type":"circle","radius":1,"samples":64}})");
            check(openEdges(t) == 0, "torus sweep is closed (seam matches)");
            const double tv = volume(t), analytic = 2 * pi * pi * 1 * .0625;
            check(tv > 0 && std::abs(tv - analytic) < .03 * analytic, "torus volume " + std::to_string(tv));
            // Helix (Catmull-Rom path), square profile with twist and taper.
            std::string helix = "[";
            for (int k = 0; k <= 24; ++k)
                helix += (k ? "," : "") + std::string("[") + std::to_string(std::cos(k * .5)) + "," + std::to_string(k * .1) + "," +
                         std::to_string(std::sin(k * .5)) + "]";
            helix += "]";
            auto h = geo(R"({"kind":"sweep","profile":{"type":"rect","size":[0.2,0.1]},"path":{"type":"catmullRom","points":)" + helix +
                         R"(,"samples":4},"twist":180,"scale":[1,0.5]})");
            check(openEdges(h) == 0 && volume(h) > 0, "twisted tapered helix sweep is closed and outward");
            // Open profile: a ribbon without caps.
            auto ribbon = geo(R"({"kind":"sweep","profile":{"points":[[-0.5,0],[0.5,0]],"closed":false},"path":[[0,0,0],[0,0,1],[1,0,2]]})");
            check(ribbon.indices.size() == 2 * 2 * 3, "open profile ribbon");
            // Fixed up: profile frames keep +Y up along a flat path.
            auto road = geo(R"({"kind":"sweep","profile":{"type":"rect","size":[2,0.1]},"path":{"type":"catmullRom","points":[[0,0,0],[5,0,2],[10,0,0]]},"up":[0,1,0]})");
            float ylo = 1e9f, yhi = -1e9f;
            for (auto &v : road.vertices) { ylo = std::min(ylo, v.pos.y); yhi = std::max(yhi, v.pos.y); }
            check(std::abs(ylo + .05f) < 1e-4f && std::abs(yhi - .05f) < 1e-4f, "fixed up keeps the road flat");
            // Smooth normals follow the surface (circle profile defaults to smooth).
            float worst = 0;
            for (auto &v : m.vertices)
                if (std::abs(v.nrm.y) < .5f) worst = std::max(worst, std::abs(std::hypot(v.nrm.x, v.nrm.z) - 1.f) + std::abs(v.nrm.x * v.pos.z - v.nrm.z * v.pos.x));
            check(worst < 1e-3f, "smooth sweep normals are radial");
            check(throws([] { geo(R"({"kind":"sweep","profile":[[0,0],[1,0],[1,1]],"path":[[0,0,0],[0,0,0]]})"); }), "duplicate path points");
            check(throws([] { geo(R"({"kind":"sweep","profile":[[0,0],[1,1],[1,0],[0,1]],"path":[[0,0,0],[0,0,1]]})"); }), "self-intersecting profile");
            check(throws([] { geo(R"({"kind":"sweep","profile":[[0,0],[1,0],[1,1]],"path":[[0,0,0],[0,0,1]],"caps":1})"); }), "caps must be boolean");
        }
        // --- extrude (sweep along a fixed path) ---
        {
            auto e = geo(R"({"kind":"extrude","profile":[[0,0],[1,0],[1,1],[0,1]],"height":2})");
            check(openEdges(e) == 0 && std::abs(volume(e) - 2) < 1e-5, "extruded square");
            auto rr = geo(R"({"kind":"extrude","profile":{"type":"rect","size":[1,1],"radius":0.2},"height":0.5})");
            check(openEdges(rr) == 0 && std::abs(volume(rr) - .5 * (1 - (4 - pi) * .04)) < 2e-3, "extruded rounded rect");
        }
        // --- loft ---
        {
            auto l = geo(R"({"kind":"loft","sections":[
                {"profile":{"type":"rect","size":[2,2]},"at":[0,0,0],"rotate":[-90,0,0]},
                {"profile":{"type":"circle","radius":0.5,"samples":32},"at":[0,2,0],"rotate":[-90,0,0]}],"samples":64})");
            check(openEdges(l) == 0, "square-to-circle loft is closed");
            const double lv = volume(l);
            check(lv > 2.5 && lv < 4.5, "square-to-circle loft volume " + std::to_string(lv));
            // Three circles with a smooth interpolation: a vase-like body; rings increase with steps.
            auto vase = geo(R"({"kind":"loft","sections":[
                {"profile":{"type":"circle","radius":0.4},"at":[0,0,0],"rotate":[90,0,0]},
                {"profile":{"type":"circle","radius":0.7},"at":[0,1,0],"rotate":[90,0,0]},
                {"profile":{"type":"circle","radius":0.3},"at":[0,2,0],"rotate":[90,0,0]}],"steps":6})");
            check(openEdges(vase) == 0 && volume(vase) > 0, "vase loft closed and outward (flip handled)");
            float bulge = 0;
            for (auto &v : vase.vertices) bulge = std::max(bulge, std::hypot(v.pos.x, v.pos.z));
            check(bulge > .69f && bulge < .8f, "smooth loft bulges through the middle section");
            auto stacked = geo(R"({"kind":"loft","sections":[{"profile":{"type":"rect","size":[1,1]}},{"profile":{"type":"rect","size":[1,1]},"scale":0.5}]})");
            check(openEdges(stacked) == 0 && volume(stacked) > 0, "default placement stacks sections along +Z");
            check(throws([] { geo(R"({"kind":"loft","sections":[{"profile":{"type":"circle"}}]})"); }), "loft needs two sections");
        }
        // --- lathe ---
        check(throws([] { geo(R"({"kind":"lathe","profile":[[-1,0],[1,1]]})"); }), "negative lathe radius rejected");
        {
            std::string arc = "[";
            for (int k = 0; k <= 32; ++k)
                arc += (k ? "," : "") + std::string("[") + std::to_string(std::sin(pi * k / 32)) + "," + std::to_string(-std::cos(pi * k / 32)) + "]";
            arc += "]";
            auto sphere = geo(R"({"kind":"lathe","profile":)" + arc + R"(,"segments":64})");
            check(openEdges(sphere) == 0, "full lathe sphere is closed (seam shared)");
            const double sv = volume(sphere);
            check(std::abs(sv - 4 * pi / 3) < .02, "lathe sphere volume " + std::to_string(sv));
            auto quarter = geo(R"({"kind":"lathe","profile":)" + arc + R"(,"segments":16,"angle":90})");
            check(openEdges(quarter) == 0, "partial lathe with caps is closed");
            check(std::abs(volume(quarter) - sv / 4) < .01, "quarter lathe volume");
            auto open = geo(R"({"kind":"lathe","profile":)" + arc + R"(,"segments":16,"angle":90,"caps":false})");
            check(openEdges(open) > 0, "caps false leaves the cut open");
            // Closed offset profile: torus by revolution, CCW or CW input.
            auto torus = geo(R"({"kind":"lathe","profile":{"type":"circle","radius":0.25,"center":[1,0],"samples":24},"segments":48})");
            check(openEdges(torus) == 0, "lathe torus closed");
            check(volume(torus) > 0 && std::abs(volume(torus) - 2 * pi * pi * .0625) < .03 * 2 * pi * pi * .0625, "lathe torus volume");
            auto cw = geo(R"({"kind":"lathe","profile":{"points":[[1,0.25],[1.25,0],[1,-0.25],[0.75,0]],"closed":true},"segments":32})");
            check(volume(cw) > 0, "clockwise closed lathe profile is reoriented");
            // Plain list profile stays an open lathe (the original meaning).
            auto cup = geo(R"({"kind":"lathe","profile":[[0,0],[0.5,0],[0.6,1]],"segments":24})");
            check(cup.indices.size() == size_t(2 * 24 * 2 * 3) - 24 * 3, "open lathe profile, apex triangles culled");
        }
        // --- documents, catalog, MCP-facing JSON ---
        {
            const auto cat = catalog();
            bool loft = false;
            for (auto &k : cat["geometry"].items()) loft = loft || k.str() == "loft";
            check(loft && cat["curve"].size() == 5, "catalog lists loft and curve types");
            Json d = Json::parse(R"({"version":1,"parameters":{"r":0.3},"materials":[{"id":"default"}],"clips":[],"skins":[],"graph":null,
                "nodes":[{"id":"pipe","geometry":{"kind":"sweep","profile":{"type":"circle","radius":{"param":"r"}},"path":{"type":"bezier","points":[[0,0,0],[0,1,0],[1,1,0],[1,2,0]]}}}]})");
            auto built = build(d);
            check(built.model && built.report["triangles"].integer() > 0, "document with a parameterised sweep builds");
            auto j = curveJson(sampleCurve(Json::parse(R"({"type":"circle","radius":1,"samples":4})"), 3));
            check(j["count"].integer() == 4 && j["closed"].boolean() && std::abs(j["length"].toDouble() - 4 * std::sqrt(2.)) < 1e-3, "curveJson");
        }
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling curves: " << checks << " checks passed\n";
    return 0;
}
