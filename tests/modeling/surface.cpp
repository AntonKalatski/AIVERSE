// Modeling library M4: seam-aware UV unwrap, material presets and part material slots, LOD chains.
#include <aiverselib/modeling/MeshOps.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <set>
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
static Json doc(const std::string &materials, const std::string &nodes, const std::string &extra = "") {
    return Json::parse(R"({"version":1,"parameters":{},"clips":[],"skins":[],"graph":null,"materials":)" + materials + R"(,"nodes":)" + nodes +
                       extra + "}");
}
static const Material &materialOf(const Model &m, const std::string &node) {
    const int n = m.findNode(node);
    check(n >= 0 && m.nodes[size_t(n)].mesh >= 0, "node with mesh: " + node);
    return m.materials[size_t(m.meshes[size_t(m.nodes[size_t(n)].mesh)].primitives[0].material)];
}
int main() {
    try {
        // Unwrap: UVs in [0,1], charts span faces (far fewer UV islands than triangles), hard normals kept, packed
        // area below 1 (no overlap means the summed UV area cannot exceed the square).
        const Mesh unwrapped = geometry(Json::parse(R"({"kind":"cylinder","radius":0.4,"height":1,"segments":32,"modifiers":[{"kind":"unwrap","resolution":512}]})"));
        double uvArea = 0;
        for (size_t i = 0; i < unwrapped.indices.size(); i += 3) {
            const auto &a = unwrapped.vertices[unwrapped.indices[i]].uv, &b = unwrapped.vertices[unwrapped.indices[i + 1]].uv,
                       &c = unwrapped.vertices[unwrapped.indices[i + 2]].uv;
            uvArea += .5 * std::abs(double(b.x - a.x) * (c.y - a.y) - double(c.x - a.x) * (b.y - a.y));
        }
        for (const auto &v : unwrapped.vertices) check(v.uv.x >= 0 && v.uv.x <= 1 && v.uv.y >= 0 && v.uv.y <= 1, "unwrap UV in [0,1]");
        check(uvArea > 0.3 && uvArea <= 1.0001, "unwrap packs without overlap: area " + std::to_string(uvArea));
        // Island count from UV-space connectivity: shared (position, uv) corners join triangles.
        std::vector<uint32_t> parent(unwrapped.vertices.size());
        for (uint32_t k = 0; k < parent.size(); ++k) parent[k] = k;
        std::function<uint32_t(uint32_t)> root = [&](uint32_t u) { return parent[u] == u ? u : parent[u] = root(parent[u]); };
        for (size_t i = 0; i < unwrapped.indices.size(); i += 3) {
            parent[root(unwrapped.indices[i + 1])] = root(unwrapped.indices[i]);
            parent[root(unwrapped.indices[i + 2])] = root(unwrapped.indices[i]);
        }
        // Flat-shaded faces split vertices by normal: corners with the same position and uv are one chart point.
        std::map<std::array<float, 5>, uint32_t> same;
        for (uint32_t k = 0; k < unwrapped.vertices.size(); ++k) {
            const auto &v = unwrapped.vertices[k];
            auto [it, fresh] = same.emplace(std::array<float, 5>{v.pos.x, v.pos.y, v.pos.z, v.uv.x, v.uv.y}, k);
            if (!fresh) parent[root(k)] = root(it->second);
        }
        std::set<uint32_t> islands;
        for (uint32_t k = 0; k < parent.size(); ++k) islands.insert(root(k));
        check(islands.size() < unwrapped.indices.size() / 3 / 8, "unwrap charts span faces: " + std::to_string(islands.size()) + " islands");
        bool sideNormal = false, capNormal = false;
        for (const auto &v : unwrapped.vertices) {
            sideNormal |= std::abs(v.nrm.y) < 1e-3f;
            capNormal |= std::abs(std::abs(v.nrm.y) - 1) < 1e-3f;
        }
        check(sideNormal && capNormal, "unwrap keeps hard-edge normals");
        check(throws([] { geometry(Json::parse(R"({"kind":"box","modifiers":[{"kind":"unwrap","resolution":16}]})")); }), "tiny atlas rejected");
        // Material presets with explicit overrides.
        const auto presets = build(doc(R"([{"id":"a","preset":"steel"},{"id":"b","preset":"steel","roughness":0.9},{"id":"g","preset":"glass"}])",
                                       R"([{"id":"n1","material":"a","geometry":{"kind":"box"}},{"id":"n2","material":"b","geometry":{"kind":"box"}},)"
                                       R"({"id":"n3","material":"g","geometry":{"kind":"box"}}])"));
        check(materialOf(*presets.model, "n1").metallic == 1 && std::abs(materialOf(*presets.model, "n1").roughness - 0.35f) < 1e-6f, "steel preset");
        check(std::abs(materialOf(*presets.model, "n2").roughness - 0.9f) < 1e-6f, "explicit key overrides the preset");
        check(materialOf(*presets.model, "n3").thinTransmission > 0.5f, "glass preset transmits");
        check(throws([] { build(doc(R"([{"id":"x","preset":"unobtainium"}])", "[]")); }), "unknown preset rejected");
        check(catalog()["materialPresets"].size() >= 10, "catalog lists material presets");
        // Part material slots: the part names "body" and "trim"; the instance maps them.
        const std::string part = R"(,"parts":[{"id":"knob","nodes":[{"id":"base","material":"body","geometry":{"kind":"cylinder"}},)"
                                 R"({"id":"cap","material":"trim","translation":[0,0.6,0],"geometry":{"kind":"sphere","radius":0.3}},)"
                                 R"({"id":"pin","translation":[0,-0.6,0],"geometry":{"kind":"box","size":[0.1,0.2,0.1]}}]}])";
        const auto knob = build(doc(R"([{"id":"default"},{"id":"red","preset":"paint"},{"id":"gold","preset":"gold"},{"id":"rubber","preset":"rubber"}])",
                                    R"([{"id":"k","instance":{"part":"knob","material":"rubber","materials":{"body":"red","trim":"gold"}}}])", part));
        check(materialOf(*knob.model, "k.base").name == "red" && materialOf(*knob.model, "k.cap").name == "gold" &&
                  materialOf(*knob.model, "k.pin").name == "rubber",
              "instance maps part material slots and fills the rest");
        // LOD chain: decreasing triangle counts, per-node opt-out, budgets, exported and read back.
        const auto lodDoc = doc(R"([{"id":"default"}])",
                                R"([{"id":"ball","geometry":{"kind":"sphere","radius":1,"segments":64,"rings":48}},)"
                                R"({"id":"flat","lod":false,"translation":[3,0,0],"geometry":{"kind":"box"}}])",
                                R"(,"lod":{"levels":[{"ratio":0.5,"maxPixels":300},{"ratio":0.15,"maxPixels":80}]})");
        const auto lods = build(lodDoc);
        const auto &ball = lods.model->meshes[size_t(lods.model->nodes[size_t(lods.model->findNode("ball"))].mesh)];
        check(ball.lods.size() == 2, "two LOD levels");
        const uint32_t t0 = ball.primitives[0].indexCount, t1 = lods.model->meshes[size_t(ball.lods[0].mesh)].primitives[0].indexCount,
                       t2 = lods.model->meshes[size_t(ball.lods[1].mesh)].primitives[0].indexCount;
        check(t1 < t0 * 0.6 && t2 < t1 * 0.5 && t2 > 0, "LOD triangle counts decrease: " + std::to_string(t0) + " " + std::to_string(t1) + " " + std::to_string(t2));
        check(ball.lods[0].maxPixels == 300 && ball.lods[1].maxPixels == 80, "LOD thresholds kept");
        check(lods.model->meshes[size_t(lods.model->nodes[size_t(lods.model->findNode("flat"))].mesh)].lods.empty(), "node opt-out");
        const auto bytes = exportGlb(*lods.model);
        check(bytes.find("aiverseLods") != std::string::npos, "GLB carries the LOD levels");
        auto loaded = loadModel("lods.glb", [&](const std::string &, std::string &s) { s = bytes; return true; });
        int withLods = 0;
        for (const auto &mesh : loaded->meshes) withLods += !mesh.lods.empty();
        check(withLods == 1, "LOD levels read back from GLB");
        check(throws([&] {
                  auto bad = lodDoc;
                  bad.set("lod", Json::parse(R"({"levels":[{"maxPixels":100},{"maxPixels":200}]})"));
                  build(bad);
              }),
              "increasing maxPixels rejected");
    } catch (const std::exception &e) {
        std::cerr << "modeling surface FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling surface PASS (" << checks << " checks)\n";
    return 0;
}
