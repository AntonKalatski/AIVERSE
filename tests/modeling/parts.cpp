// Modeling library M3: parametric parts, instancing with patterns, geometry references, multi-operand booleans,
// selection extrude / inset.
#include <aiverselib/modeling/MeshOps.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <iostream>
#include <functional>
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
static double volume(const Mesh &m) {
    double v = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        v += dot(m.vertices[m.indices[i]].pos, cross(m.vertices[m.indices[i + 1]].pos, m.vertices[m.indices[i + 2]].pos)) / 6.;
    return v;
}
// Volume of one built node's primitive (node-local coordinates).
static double nodeVolume(const Model &m, const std::string &name) {
    const int n = m.findNode(name);
    check(n >= 0 && m.nodes[size_t(n)].mesh >= 0, "node with mesh: " + name);
    const auto &p = m.meshes[size_t(m.nodes[size_t(n)].mesh)].primitives[0];
    double v = 0;
    for (uint32_t i = p.firstIndex; i < p.firstIndex + p.indexCount; i += 3)
        v += dot(m.vertices[m.indices[i]].pos, cross(m.vertices[m.indices[i + 1]].pos, m.vertices[m.indices[i + 2]].pos)) / 6.;
    return v;
}
static float3 worldPosition(const Model &m, const std::string &name) {
    const int n = m.findNode(name);
    check(n >= 0, "node exists: " + name);
    const auto &w = m.bindWorld[size_t(n)];
    return {w.at(0, 3), w.at(1, 3), w.at(2, 3)};
}
static bool closed(const Mesh &m) {
    const auto t = meshTopology(m);
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = t.remap[m.indices[i + k]], b = t.remap[m.indices[i + (k + 1) % 3]];
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    for (const auto &[e, n] : uses)
        if (n != 2) return false;
    return true;
}
static Json doc(const std::string &nodes, const std::string &extra = "") {
    return Json::parse(R"({"version":1,"parameters":{"size":0.05},"materials":[{"id":"default"},{"id":"steel","metallic":1}],)"
                       R"("clips":[],"skins":[],"graph":null,"nodes":)" + nodes + extra + "}");
}
int main() {
    try {
        const double pi = 3.14159265358979;
        // Every built-in part builds alone with geometry.
        const auto parts = builtinParts();
        check(parts.size() >= 6, "built-in part library");
        for (auto &p : parts.items()) {
            const auto b = build(doc(R"([{"id":"x","instance":{"part":")" + p.getStr("id") + R"("}}])"));
            check(!b.model->indices.empty(), "built-in part builds: " + p.getStr("id"));
        }
        // Overrides and a document parameter drive the part: bolt shaft volume follows "size" (shaft length).
        auto boltDoc = [&](double size) {
            auto d = doc(R"([{"id":"b","instance":{"part":"bolt","material":"steel","parameters":{"length":{"param":"size","scale":2},"shaftRadius":0.01}}}])");
            d.member("parameters").set("size", Json::number(size, 6));
            return build(d);
        };
        const auto b1 = boltDoc(0.05), b2 = boltDoc(0.1);
        const double v1 = nodeVolume(*b1.model, "b.shaft"), v2 = nodeVolume(*b2.model, "b.shaft");
        check(std::abs(v2 / v1 - 2) < 1e-3, "document parameter scales the instance: " + std::to_string(v2 / v1));
        check(std::abs(v1 - pi * 0.0001 * 0.1 * std::sin(2 * pi / 20) * 20 / (2 * pi)) < 1e-6, "shaft volume from overrides");
        check(b1.model->materials[size_t(b1.model->meshes[size_t(b1.model->nodes[size_t(b1.model->findNode("b.head"))].mesh)].primitives[0].material)].name == "steel",
              "instance material applies to part nodes");
        // Linear and radial patterns.
        const auto row = build(doc(R"([{"id":"w","translation":[0,1,0],"instance":{"part":"wheel","pattern":{"kind":"linear","count":4,"offset":[0,0,1.5]}}}])"));
        for (int k = 0; k < 4; ++k) {
            const auto p = worldPosition(*row.model, "w." + std::to_string(k) + ".tyre");
            check(std::abs(p.z - 1.5f * k) < 1e-5f && std::abs(p.y - 1) < 1e-5f, "linear pattern copy " + std::to_string(k));
        }
        const auto ring = build(doc(R"([{"id":"r","instance":{"part":"bolt","pattern":{"kind":"radial","count":6,"radius":0.5,"axis":"y"}}}])"));
        for (int k = 0; k < 6; ++k) {
            const auto p = worldPosition(*ring.model, "r." + std::to_string(k));
            check(std::abs(std::hypot(p.x, p.z) - 0.5) < 1e-5 && std::abs(p.y) < 1e-6, "radial pattern copy on the circle");
        }
        // Document-local part nesting a built-in part; references inside the part are prefixed.
        const std::string local = R"(,"parts":[{"id":"bracket","parameters":{"w":0.4},"nodes":[)"
                                  R"({"id":"plate","construction":true,"geometry":{"kind":"box","size":[{"param":"w"},0.05,0.2]}},)"
                                  R"({"id":"hole","construction":true,"geometry":{"kind":"cylinder","radius":0.03,"height":0.2}},)"
                                  R"({"id":"cut","geometry":{"kind":"boolean","operation":"subtract","a":"plate","b":"hole"}},)"
                                  R"({"id":"pin","translation":[0.15,0.03,0],"instance":{"part":"bolt"}}]}])";
        const auto nested = build(doc(R"([{"id":"k","instance":{"part":"bracket","parameters":{"w":0.6}}}])", local));
        check(nested.model->findNode("k.cut") >= 0 && nested.model->findNode("k.pin.head") >= 0, "nested instances expand with prefixes");
        check(std::abs(nodeVolume(*nested.model, "k.cut") - (0.6 * 0.05 * 0.2 - 0.05 * pi * 0.0009 * 24 * std::sin(2 * pi / 24) / (2 * pi))) < 2e-4,
              "part boolean uses its own operands: " + std::to_string(nodeVolume(*nested.model, "k.cut")));
        // Errors.
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"nope"}}])")); }), "unknown part rejected");
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"bolt","parameters":{"bogus":1}}}])")); }), "unknown part parameter rejected");
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"loop"}}])", R"(,"parts":[{"id":"loop","nodes":[{"id":"again","instance":{"part":"loop"}}]}])")); }),
              "self-instancing part rejected");
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"bolt","pattern":{"count":300}}}])")); }), "pattern over 256 rejected");
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"bolt","pattern":{"count":200}}}])")); }), "expansion over 512 nodes rejected");
        check(throws([&] { build(doc(R"([{"id":"x","instance":{"part":"bolt"},"geometry":{"kind":"box"}}])")); }), "instance with geometry rejected");
        // Geometry references and multi-operand booleans.
        const auto refs = build(doc(R"([{"id":"a","geometry":{"kind":"box"}},)"
                                    R"({"id":"b","geometry":{"kind":"ref","node":"a","modifiers":[{"kind":"transform","scale":[2,1,1]}]}},)"
                                    R"({"id":"c1","construction":true,"geometry":{"kind":"box","modifiers":[{"kind":"transform","translation":[0.5,0,0]}]}},)"
                                    R"({"id":"c2","construction":true,"geometry":{"kind":"box","modifiers":[{"kind":"transform","translation":[1,0,0]}]}},)"
                                    R"({"id":"u","geometry":{"kind":"boolean","operation":"union","operands":["a","c1","c2"]}}])"));
        check(std::abs(nodeVolume(*refs.model, "b") - 2) < 1e-5, "ref reuses a mesh with more modifiers");
        check(std::abs(nodeVolume(*refs.model, "u") - 2) < 1e-4, "three-operand union: " + std::to_string(nodeVolume(*refs.model, "u")));
        check(throws([&] { build(doc(R"([{"id":"b","geometry":{"kind":"ref","node":"later"}},{"id":"later","geometry":{"kind":"box"}}])")); }),
              "forward ref rejected");
        // Selection extrude: box top up by 0.5; inset + pocket; side faces untouched by a narrow normal cone.
        const Mesh tall = geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"extrude","select":{"normal":[0,1,0],"angle":10},"distance":0.5}]})"));
        check(std::abs(volume(tall) - 1.5) < 1e-5 && closed(tall), "extrude top face: " + std::to_string(volume(tall)));
        const Mesh pocket = geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"extrude","select":{"normal":[0,1,0],"angle":10},"distance":0,"scale":0.5},)"
                                                 R"({"kind":"extrude","select":{"normal":[0,1,0],"angle":10,"min":[-0.3,0.4,-0.3],"max":[0.3,0.6,0.3]},"distance":-0.2}]})"));
        check(std::abs(volume(pocket) - (1 - 0.25 * 0.2)) < 1e-5 && closed(pocket), "inset then pocket: " + std::to_string(volume(pocket)));
        const Mesh taper = geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"extrude","select":{"normal":[0,1,0]},"distance":1,"scale":0.5,"direction":[0,1,0]}]})"));
        check(std::abs(volume(taper) - (1 + (1 + 0.25 + 0.5) / 3)) < 1e-4, "tapered extrude is a frustum: " + std::to_string(volume(taper)));
        check(throws([&] { geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"extrude","select":{"normal":[0,1,0],"min":[5,5,5]}}]})")); }),
              "empty selection rejected");
        check(throws([&] { geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"extrude","distance":0}]})")); }), "no-op extrude rejected");
        // Catalog and edits.
        const auto cat = catalog();
        check(cat["parts"].size() == parts.size() && cat["geometry"].dump(-1).find("\"ref\"") != std::string::npos, "catalog lists parts and ref");
        auto edited = edit(emptyDocument(), Json::parse(R"([{"op":"put","collection":"parts","id":"leg","value":{"parameters":{"h":0.7},)"
                                                        R"("nodes":[{"id":"post","geometry":{"kind":"box","size":[0.05,{"param":"h"},0.05]}}]}},)"
                                                        R"({"op":"put","collection":"nodes","id":"l1","value":{"instance":{"part":"leg","parameters":{"h":0.9}}}}])"));
        check(std::abs(nodeVolume(*build(edited).model, "l1.post") - 0.05 * 0.05 * 0.9) < 1e-7, "parts edited through the document API");
    } catch (const std::exception &e) {
        std::cerr << "modeling parts FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling parts PASS (" << checks << " checks)\n";
    return 0;
}
