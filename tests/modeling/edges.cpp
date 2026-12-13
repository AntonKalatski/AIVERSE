// Modeling library M10: edge bevels and fillets on any manifold mesh (convex and concave edges, corners, tapering
// crease ends), symmetrize / reflect / mirrored nodes, curve offset, curve patterns, snapping, gizmo snap steps and
// placement on a surface, Lua rotation helpers, mirror() and place().
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <cstdlib>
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
    if (std::getenv("EDGES_TRACE")) std::cerr << checks << " " << s << "\n";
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
static Json docWith(const std::string &nodes, const std::string &extra = "") {
    Json d = emptyDocument();
    d.set("nodes", Json::parse(nodes));
    if (!extra.empty()) {
        const Json more = Json::parse(extra); // never range-for over a temporary's members()
        for (auto &[k, v] : more.members()) d.set(k, v);
    }
    return d;
}
static float3 bmin(const Mesh &m) {
    float3 lo{1e9f, 1e9f, 1e9f};
    for (auto &v : m.vertices) lo = min3(lo, v.pos);
    return lo;
}
static float3 bmax(const Mesh &m) {
    float3 hi{-1e9f, -1e9f, -1e9f};
    for (auto &v : m.vertices) hi = max3(hi, v.pos);
    return hi;
}
static bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }
static float3 v3(const Json &j) { return {float(j[0].toDouble()), float(j[1].toDouble()), float(j[2].toDouble())}; }

int main() {
    try {
        // --- bevelEdges: chamfer of a box ---
        {
            auto m = geo(R"({"kind":"box","size":[1,1,1],"modifiers":[{"kind":"bevelEdges","amount":0.1}]})");
            check(openEdges(m) == 0, "chamfered box is closed");
            check(volume(m) > 0, "chamfered box faces outward");
            check(m.indices.size() / 3 == 12 + 12 * 2 + 8, "chamfer: 12 faces + 12 strips (2 tris) + 8 corner triangles");
            check(near(bmin(m).x, -.5f) && near(bmax(m).y, .5f), "chamfer keeps the box extent");
            check(volume(m) < 1 && volume(m) > .9, "chamfer removes material (" + std::to_string(volume(m)) + ")");
            float far = 0;
            for (auto &v : m.vertices) far = std::max(far, length(v.pos));
            check(far < std::sqrt(.75f) - .05f, "box corners are cut");
        }
        // --- fillet: rounded edges, round corners ---
        {
            auto m = geo(R"({"kind":"box","size":[1,1,1],"modifiers":[{"kind":"fillet","amount":0.1}]})");
            check(openEdges(m) == 0, "filleted box is closed");
            check(volume(m) > 0, "filleted box faces outward");
            // Edge midpoints lie on a circle of radius 0.1 around the inner edge (0.4, 0.4).
            float worst = 0;
            for (auto &v : m.vertices) {
                const float3 p = v.pos;
                if (std::fabs(std::fabs(p.z) - .4f) < 1e-4f && p.x > .4f - 1e-5f && p.y > .4f - 1e-5f) worst = std::max(worst, std::fabs(std::hypot(p.x - .4f, p.y - .4f) - .1f));
            }
            check(worst < 1e-3f, "fillet strips follow a circular arc (error " + std::to_string(worst) + ")");
            auto chamfer = geo(R"({"kind":"box","modifiers":[{"kind":"bevelEdges","amount":0.1}]})");
            check(volume(m) > volume(chamfer), "a fillet keeps more material than a chamfer");
            check(m.indices.size() / 3 > chamfer.indices.size() / 3, "fillet adds segments");
        }
        // --- concave edges (L-shaped extrusion) and selection filters ---
        {
            const std::string L = R"({"kind":"extrude","profile":[[0,0],[2,0],[2,1],[1,1],[1,2],[0,2]],"depth":1)";
            auto all = geo(L + R"(,"modifiers":[{"kind":"bevelEdges","amount":0.1,"segments":3}]})");
            check(openEdges(all) == 0, "beveled L shape is closed (convex + concave edges)");
            auto plain = geo(L + "}");
            check(volume(all) > 0 && volume(all) < volume(plain), "bevel of the L removes material overall");
            auto concaveOnly = geo(L + R"(,"modifiers":[{"kind":"bevelEdges","amount":0.1,"convex":false}]})");
            check(openEdges(concaveOnly) == 0, "concave-only bevel is closed");
            auto convexOnly = geo(L + R"(,"modifiers":[{"kind":"bevelEdges","amount":0.1,"segments":3,"concave":false}]})");
            check(openEdges(convexOnly) == 0, "convex-only bevel is closed");
            check(volume(all) > volume(convexOnly) + 1e-3, "beveling the concave edge adds material (fills the inner corner)");
            check(concaveOnly.indices.size() >= plain.indices.size(), "a concave-only selection tapers at its ends");
            auto region = geo(R"({"kind":"box","modifiers":[{"kind":"bevelEdges","amount":0.1,"min":[-1,0.4,-1]}]})");
            check(openEdges(region) == 0, "region-limited bevel is closed");
            check(region.indices.size() < geo(R"({"kind":"box","modifiers":[{"kind":"bevelEdges","amount":0.1}]})").indices.size(),
                  "min/max limits the beveled edges");
        }
        // --- smooth surfaces: no sharp edge on a sphere, caps of a cylinder ---
        {
            auto s = geo(R"({"kind":"sphere"})");
            auto b = geo(R"({"kind":"sphere","modifiers":[{"kind":"bevelEdges","amount":0.05}]})");
            check(b.indices.size() == s.indices.size(), "a smooth sphere has no edge to bevel");
            auto c = geo(R"({"kind":"cylinder","modifiers":[{"kind":"fillet","amount":0.05}]})");
            check(openEdges(c) == 0 && volume(c) > 0, "filleted cylinder caps stay closed");
            check(throws([] { geo(R"({"kind":"box","modifiers":[{"kind":"bevelEdges","segments":0}]})"); }), "segments are validated");
            check(throws([] { geo(R"({"kind":"box","modifiers":[{"kind":"bevelEdges","amount":-1}]})"); }), "amount is validated");
        }
        // --- symmetrize / reflect / mirror ---
        {
            auto m = geo(R"({"kind":"sphere","modifiers":[{"kind":"transform","translation":[0.2,0,0]},{"kind":"symmetrize","axis":"x"}]})");
            check(near(bmin(m).x, -bmax(m).x, 1e-5f), "symmetrize makes the mesh symmetric");
            check(near(bmax(m).x, .7f, 1e-3f), "symmetrize keeps the positive side");
            check(openEdges(m) == 0 && volume(m) > 0, "symmetrized sphere is closed and outward");
            auto n = geo(R"({"kind":"sphere","modifiers":[{"kind":"transform","translation":[0.2,0,0]},{"kind":"symmetrize","axis":"x","keep":"negative"}]})");
            check(near(bmax(n).x, .3f, 1e-3f), "keep negative keeps the other half");
            check(throws([] { geo(R"({"kind":"box","modifiers":[{"kind":"transform","translation":[5,0,0]},{"kind":"symmetrize","keep":"negative"}]})"); }),
                  "symmetrize with nothing kept is an error");
            auto r = geo(R"({"kind":"cone","modifiers":[{"kind":"transform","translation":[1,0,0]},{"kind":"reflect","axis":"x"}]})");
            check(bmax(r).x < 0 && volume(r) > 0, "reflect mirrors in place and keeps faces outward");
            const Json doc = docWith(R"([{"id":"wing","translation":[1,0.5,0],"rotation":[0,0.38268343,0,0.92387953],"geometry":{"kind":"box","size":[1,0.1,0.3]}}])");
            const Json mirrored = mirrorNode(doc, "wing", "wingR", "x");
            const auto built = build(mirrored);
            const auto &model = *built.model;
            const int a = model.findNode("wing"), b = model.findNode("wingR");
            check(a >= 0 && b >= 0, "mirror adds the node");
            // Every world vertex of the copy mirrors a vertex of the source.
            std::vector<float3> pa, pb;
            for (int which : {a, b}) {
                const auto &prim = model.meshes[size_t(model.nodes[size_t(which)].mesh)].primitives[0];
                for (uint32_t j = 0; j < prim.indexCount; ++j) {
                    const auto p = model.bindWorld[size_t(which)].transformPoint(model.vertices[model.indices[prim.firstIndex + j]].pos);
                    (which == a ? pa : pb).push_back(p);
                }
            }
            float worst = 0;
            for (auto q : pb) {
                float best = 1e9f;
                for (auto p : pa) best = std::min(best, length(float3{-p.x, p.y, p.z} - q));
                worst = std::max(worst, best);
            }
            check(worst < 1e-4f, "mirrored node is the reflection of its source (" + std::to_string(worst) + ")");
            check(throws([&] { mirrorNode(doc, "wing", "wing", "x"); }), "mirror needs a new id");
            check(throws([&] { mirrorNode(doc, "wing", "w2", "q"); }), "mirror axis is validated");
        }
        // --- curve offset ---
        {
            auto c = sampleCurve(Json::parse(R"({"type":"circle","radius":1,"samples":64,"offset":0.5})"), 2);
            float worst = 0;
            for (auto p : c.points) worst = std::max(worst, std::fabs(std::hypot(p.x, p.y) - 1.5f));
            check(worst < 2e-3f, "offset circle grows outward (" + std::to_string(worst) + ")");
            auto in = sampleCurve(Json::parse(R"({"type":"rect","size":[2,2],"offset":-0.25})"), 2);
            check(near(in.points[0].x, -.75f) && near(in.points[0].y, -.75f), "negative offset shrinks a rect (mitred corner)");
            auto open = sampleCurve(Json::parse(R"({"points":[[0,0],[1,0]],"offset":0.2})"), 2);
            check(near(open.points[0].y, -.2f) && near(open.points[1].y, -.2f), "open curve moves to the right of travel");
            auto flat = sampleCurve(Json::parse(R"({"type":"circle","radius":1,"samples":64,"offset":0.5})"), 3);
            check(near(std::hypot(flat.points[3].x, flat.points[3].z), 1.5f, 2e-3f) && flat.points[3].y == 0, "3D offset works in XZ");
        }
        // --- curve pattern ---
        {
            const Json doc = docWith(R"([{"id":"ring","instance":{"part":"post","pattern":{"kind":"curve","count":8,"curve":{"type":"circle","radius":2,"samples":64}}}}])",
                                     R"({"parts":[{"id":"post","nodes":[{"id":"p","geometry":{"kind":"box","size":[0.1,0.4,0.1]}}]}]})");
            const Json flat = expandParts(doc);
            int copies = 0;
            for (auto &n : flat["nodes"].items())
                if (n.getStr("parent") == "ring") {
                    ++copies;
                    const float3 t = v3(n["translation"]);
                    check(near(std::hypot(t.x, t.z), 2.f, 2e-3f) && near(t.y, 0), "curve pattern copies sit on the curve");
                    const auto &r = n["rotation"];
                    const quat q{float(r[0].toDouble()), float(r[1].toDouble()), float(r[2].toDouble()), float(r[3].toDouble())};
                    const float3 fwd = q.rotate({0, 0, 1}), up = q.rotate({0, 1, 0});
                    check(std::fabs(dot(fwd, normalize(t))) < 0.1f && up.y > .99f, "copies follow the tangent, up stays up");
                }
            check(copies == 8, "curve pattern makes count copies");
            check(build(doc).model->findNode("ring.7.p") >= 0, "curve pattern builds");
        }
        // --- snapping, gizmo snap, placement ---
        {
            const Json doc = docWith(R"([{"id":"ground","geometry":{"kind":"box","size":[4,1,4]}},{"id":"crate","translation":[1,3,0.5],"geometry":{"kind":"box","size":[0.5,0.5,0.5]}}])");
            const auto built = build(doc);
            auto opts = Json::parse(R"({"node":"ground","radius":0.2})");
            auto v = snapPoint(*built.model, {1.95f, .45f, 2.05f}, opts);
            check(v.getStr("kind") == "vertex" && near(v3(v["position"]).x, 2) && near(v3(v["position"]).y, .5f), "snap to the nearest vertex");
            auto e = snapPoint(*built.model, {.3f, .55f, 2.05f}, opts);
            check(e.getStr("kind") == "edge" && near(v3(e["position"]).z, 2) && near(v3(e["position"]).x, .3f), "snap to an edge");
            auto f = snapPoint(*built.model, {.3f, .6f, .2f}, opts);
            check(f.getStr("kind") == "face" && near(v3(f["position"]).y, .5f) && v3(f["normal"]).y > .99f, "snap to a face");
            auto g = snapPoint(*built.model, {9.1f, 9.3f, 9.6f}, Json::parse(R"({"grid":0.5})"));
            check(g.getStr("kind") == "grid" && near(v3(g["position"]).x, 9) && near(v3(g["position"]).z, 9.5f), "snap to the grid");
            auto none = snapPoint(*built.model, {9, 9, 9}, Json::parse(R"({"radius":0.1})"));
            check(none.getStr("kind") == "none", "nothing within radius");

            auto moved = gizmoEdit(doc, "crate", "translate", .013f, 0, .65f, .4f, Json::parse(R"({"move":0.25})"));
            for (auto &n : moved["nodes"].items())
                if (n.getStr("id") == "crate")
                    for (int k = 0; k < 3; ++k) {
                        const double c = n["translation"][size_t(k)].toDouble();
                        check(std::fabs(c / .25 - std::round(c / .25)) < 1e-4, "gizmo translation snaps to the grid");
                    }

            auto placed = placeOnSurface(doc, "crate", "ground", Json::parse(R"({"origin":[1,3,0.5],"direction":[0,-1,0]})"));
            for (auto &n : placed["nodes"].items())
                if (n.getStr("id") == "crate") {
                    check(near(float(n["translation"][1].toDouble()), .5f), "place puts the node on the surface");
                    check(near(float(n["rotation"][3].toDouble()), 1, 1e-4f), "on a flat top the rotation stays upright");
                }
            auto side = placeOnSurface(doc, "crate", "ground", Json::parse(R"({"origin":[5,0,0],"offset":0.25})"));
            for (auto &n : side["nodes"].items())
                if (n.getStr("id") == "crate") {
                    check(near(float(n["translation"][0].toDouble()), 2.25f), "nearest-point placement with offset");
                    const auto &r = n["rotation"];
                    const quat q{float(r[0].toDouble()), float(r[1].toDouble()), float(r[2].toDouble()), float(r[3].toDouble())};
                    check(q.rotate({0, 1, 0}).x > .99f, "aligned: +Y along the side normal");
                }
            check(throws([&] { placeOnSurface(doc, "crate", "ground", Json::parse(R"({"origin":[9,3,9],"direction":[0,-1,0]})")); }), "missed ray is an error");
        }
        // --- Lua: rotations, mirror(), place() ---
        {
            Json log;
            const Json d = runModelingScript(R"(
                local q = euler(0, 90, 0)
                print(string.format("%.4f %.4f %.4f %.4f", q[1], q[2], q[3], q[4]))
                local l = lookAt({1, 0, 0})
                local f = qrotate(l, {0, 0, 1})
                print(string.format("%.4f %.4f %.4f", f[1], f[2], f[3]))
                local c = qmul(axisAngle({0, 1, 0}, 45), axisAngle({0, 1, 0}, 45))
                print(string.format("%.4f", c[2]))
                node{id = "ground", geometry = {kind = "box", size = {4, 1, 4}}}
                node{id = "lamp", translation = {1, 0, 0}, geometry = {kind = "cylinder", size = {0.1, 0.6, 0.1}}}
                local t = place("lamp", "ground", {origin = {1, 5, 1}, direction = {0, -1, 0}})
                print(string.format("%.3f", t[2]))
                mirror("lamp", "lamp2", "x")
            )", Json(), &log);
            check(log[0].str() == "0.0000 0.7071 0.0000 0.7071", "euler(0,90,0): " + log[0].str());
            check(log[1].str() == "1.0000 0.0000 0.0000", "lookAt turns +Z toward the direction: " + log[1].str());
            check(log[2].str() == "0.7071", "qmul composes rotations: " + log[2].str());
            check(log[3].str() == "0.500", "place() puts the lamp on the ground: " + log[3].str());
            bool mirrored = false;
            for (auto &n : d["nodes"].items())
                if (n.getStr("id") == "lamp2") mirrored = near(float(n["translation"][0].toDouble()), -1);
            check(mirrored, "mirror() adds the reflected copy");
            check(throws([] { runModelingScript(R"(place("nope", "ground"))"); }), "place() reports unknown nodes");
        }
        // --- catalog ---
        {
            const auto cat = catalog();
            const auto mods = cat["modifiers"].dump(-1);
            check(mods.find("\"bevelEdges\"") != std::string::npos && mods.find("\"symmetrize\"") != std::string::npos, "catalog lists M10 modifiers");
            check(cat["pattern"].dump(-1).find("curve") != std::string::npos, "catalog lists the curve pattern");
        }
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling edges: " << checks << " checks passed\n";
    return 0;
}
