// Modeling library 4.1.0: texture baking (TextureBake.h kernels, document "bake" key, materials, LODs, GLB export).
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/TextureBake.h>
#include <cmath>
#include <cstring>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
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
static BakeSource sourceOf(const Mesh &m, uint32_t aoSamples) {
    const auto t = meshTopology(m);
    const auto k = weldedCurvature(t);
    std::vector<float3> p, n;
    std::vector<float> c;
    for (size_t v = 0; v < m.vertices.size(); ++v) {
        p.push_back(m.vertices[v].pos);
        n.push_back(normalize(m.vertices[v].nrm));
        c.push_back(k[t.remap[v]]);
    }
    return makeBakeSource(p, n, c, m.indices, aoSamples);
}
static BakeTexel texel(float3 p, float3 n, float3 tan, uint32_t key) {
    BakeTexel t;
    t.pos = bakeF4(p);
    t.nrm = bakeF4(normalize(n));
    t.tan = bakeF4(tan, 1);
    t.key = {key, 0, 0, 0};
    return t;
}
static float3 decode(const BakeTexel &t, const BakeSample &s) {
    const float3 N{t.nrm[0], t.nrm[1], t.nrm[2]};
    float3 T{t.tan[0], t.tan[1], t.tan[2]};
    T = normalize(T - N * dot(N, T));
    const float3 B = cross(N, T);
    return normalize(T * s.normal[0] + B * s.normal[1] + N * s.normal[2]);
}
static Json parse(const char *s) { return Json::parse(s); }

#include <aiverselib/modeling/Fur.h>
#include "fur.inc"

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--fur") {
            testFur();
            std::cout << "FUR checks passed: " << checks << "\n";
            return 0;
        }
        // 1. Kernels: normals of a fine sphere baked onto points of a coarse one, decoded through the target frame.
        {
            const Mesh high = geometry(parse(R"({"kind":"sphere","radius":0.5,"segments":96,"rings":48,"modifiers":[{"kind":"weld"}]})"));
            const auto src = sourceOf(high, 0);
            BakeTraceSettings o;
            o.distance = .05f;
            double worst = 0;
            int n = 0;
            for (int a = 0; a < 24; ++a)
                for (int b = 1; b < 12; ++b) {
                    const float th = 6.2831853f * float(a) / 24.f, ph = 3.1415927f * float(b) / 12.f;
                    const float3 dir{std::sin(ph) * std::cos(th), std::cos(ph), std::sin(ph) * std::sin(th)};
                    // coarse target: a facet normal tilted from the true one and a point 1 cm inside the high surface
                    const float3 facet = normalize(dir + float3{.15f * std::sin(3.f * th), .1f, -.12f * std::cos(2.f * ph)});
                    const float3 tan = normalize(cross(float3{0, 1, 0.3f}, facet));
                    const auto t = texel(dir * .49f, facet, tan, uint32_t(a * 100 + b));
                    const auto s = bakeTraceTexel(src, t, o);
                    check(s.normal[3] == 1.f, "sphere texel hits the source");
                    const float3 H{s.position[0], s.position[1], s.position[2]};
                    const double e = double(length(decode(t, s) - normalize(H)));
                    worst = std::max(worst, e);
                    check(std::abs(s.surface[2] - .01f) < .002f, "signed hit distance outward ~1 cm");
                    check(std::abs(s.surface[1] - 2.f) < .1f, "sphere curvature 1/r = 2");
                    ++n;
                }
            check(worst < .02, "baked sphere normals decode to the analytic normal (worst " + std::to_string(worst) + ")");
            // Inward hit: the target point outside the source.
            const auto t = texel({0, .52f, 0}, {0, 1, 0}, {1, 0, 0}, 7);
            const auto s = bakeTraceTexel(src, t, o);
            check(s.normal[3] == 1.f && s.surface[2] < 0 && std::abs(s.surface[2] + .02f) < .002f, "inward hit has negative distance");
            const auto miss = bakeTraceTexel(src, texel({0, .7f, 0}, {0, 1, 0}, {1, 0, 0}, 8), o);
            check(miss.normal[3] == 0.f && std::abs(miss.normal[2] - 1.f) < 1e-6f, "miss keeps the flat normal");
            std::cout << "sphere normal bake: " << n << " texels, worst decoded error " << worst << "\n";
        }
        // 2. Occlusion and curvature of a cup: inside floor occluded and concave at the wall foot, outside wall open.
        {
            const Mesh cup = geometry(parse(R"({"kind":"lathe","segments":48,
                "profile":[[0,0],[0.5,0],[0.5,0.6],[0.45,0.6],[0.45,0.05],[0,0.05]]})"));
            const auto src = sourceOf(cup, 64);
            BakeTraceSettings o;
            o.distance = .02f;
            o.aoDistance = 1;
            o.eps = 1e-5f;
            const auto floor = bakeTraceTexel(src, texel({0, .056f, 0}, {0, 1, 0}, {1, 0, 0}, 1), o);
            const auto wall = bakeTraceTexel(src, texel({.505f, .3f, 0}, {1, 0, 0}, {0, 0, 1}, 2), o);
            const auto foot = bakeTraceTexel(src, texel({.44f, .06f, .0f}, {-1, 1, 0}, {0, 0, 1}, 3), o);
            check(floor.normal[3] == 1 && floor.surface[0] < .6f, "cup floor occluded (" + std::to_string(floor.surface[0]) + ")");
            check(wall.surface[0] > .97f, "outer wall open (" + std::to_string(wall.surface[0]) + ")");
            check(foot.surface[0] < floor.surface[0], "wall foot more occluded than the floor centre");
            const auto t = meshTopology(cup);
            const auto k = weldedCurvature(t);
            float lo = 0, hi = 0;
            for (float v : k) { lo = std::min(lo, v); hi = std::max(hi, v); }
            check(lo < -1 && hi > 1, "cup has concave and convex curvature (" + std::to_string(lo) + ", " + std::to_string(hi) + ")");
            std::cout << "cup occlusion: floor " << floor.surface[0] << ", foot " << foot.surface[0] << ", wall " << wall.surface[0] << "\n";
            // Same input, same result (hash rotation, fixed direction table).
            const auto again = bakeTraceTexel(src, texel({0, .056f, 0}, {0, 1, 0}, {1, 0, 0}, 1), o);
            check(std::memcmp(&again, &floor, sizeof again) == 0, "trace deterministic");
        }
        // 3. Wear kernel: convex edges wear to the edge colour, cavities collect dirt, flat open faces keep the base.
        {
            WearSettings w;
            w.baseColor = {.1f, .3f, .7f};
            w.roughness = .5f;
            w.curvatureRadius = .02f;
            w.edge = {{.9f, .9f, .9f}, 1.f, .2f, 1.f, .5f};
            w.dirt = {{.2f, .1f, 0.f}, 1.f, 1.f, 0.f, .5f};
            BakeSample flat, edge, cavity;
            flat.surface = {1, 0, 0, 0};
            edge.surface = {1, 100, 0, 0};    // 1/r = 100 >> 1/0.02
            cavity.surface = {.3f, -60, 0, 0};
            flat.position = edge.position = cavity.position = {.2f, .1f, .3f, 0};
            const auto f = bakeWearTexel(flat, w), e = bakeWearTexel(edge, w), c = bakeWearTexel(cavity, w);
            check(std::abs(f.color[0] - .1f) < 1e-6f && f.extra[1] == 0 && f.extra[2] == 0, "flat open face keeps the base colour");
            check(e.extra[1] >= .5f && e.color[0] > .5f && e.extra[0] > .5f, "convex edge wears to metal");
            check(c.extra[2] > .6f && c.color[2] < .4f && c.color[3] > .8f, "cavity collects rough dirt");
            const auto again = bakeWearTexel(edge, w);
            check(std::memcmp(&again, &e, sizeof e) == 0, "wear deterministic");
        }
        // 4. Document: bevelled high box baked onto a plain unwrapped low box with wear, LOD levels, GLB export.
        const Json doc = parse(R"({"version":1,"parameters":{},
          "materials":[{"id":"paint","color":[0.12,0.3,0.55,1],"roughness":0.6}],
          "lod":{"levels":[{"ratio":0.5,"maxPixels":200}]},
          "nodes":[
            {"id":"high","construction":true,"geometry":{"kind":"bevelBox","size":[1,0.6,0.8],"bevel":0.08,"steps":4}},
            {"id":"crate","material":"paint","geometry":{"kind":"sphere","radius":0.55,"segments":24,"rings":12,
               "modifiers":[{"kind":"transform","scale":[1.05,0.62,0.83]},{"kind":"unwrap","resolution":256,"padding":4}]},
             "bake":{"source":"high","resolution":128,"aoSamples":16,"distance":0.3,"maps":["normal","occlusion","curvature"],"lods":true,
                     "wear":{"preset":"paintedMetal","seed":3}}}],
          "clips":[],"skins":[],"graph":null})");
        auto built = build(doc);
        auto &m = *built.model;
        const auto &bakes = built.report["textureBakes"];
        check(bakes.isArray() && bakes.size() == 1, "report lists the bake");
        const auto &targets = bakes[0]["targets"];
        check(targets.size() == 2, "base level and one LOD level baked");
        for (auto &t : targets.items()) {
            check(t["coverage"].toDouble() > .3, "UV coverage " + t["coverage"].dump(-1));
            check(t["hitRatio"].toDouble() > .97, "rays find the bevelled source " + t["hitRatio"].dump(-1));
            check(t["images"].size() == 4, "normal, orm, color, curvature images");
            check(t["meanOcclusion"].toDouble() > .5 && t["meanOcclusion"].toDouble() <= 1, "occlusion range");
        }
        const int mesh = m.nodes[1].mesh;
        const auto &base = m.materials[size_t(m.meshes[size_t(mesh)].primitives[0].material)];
        const auto &lodMesh = m.meshes[size_t(m.meshes[size_t(mesh)].lods.at(0).mesh)];
        const auto &lodMat = m.materials[size_t(lodMesh.primitives[0].material)];
        check(base.name == "paint.crate" && lodMat.name == "paint.crate_lod1", "material copies per level");
        check(base.normalTex >= 0 && base.occlusionTex >= 0 && base.mrTex == base.occlusionTex && base.baseTex >= 0, "maps assigned");
        check(lodMat.normalTex >= 0 && lodMat.normalTex != base.normalTex, "LOD has its own normal map");
        check(base.roughness == 1 && base.metallic == 1 && base.baseColor.x == 1, "factors neutral under baked textures");
        check(m.materials[0].normalTex < 0, "original material untouched");
        const auto &normal = m.images[size_t(base.normalTex)];
        check(normal.width == 128 && normal.rgba.size() == 128 * 128 * 4, "normal map size");
        // Bevelled source on a sphere-ish target: normals bend away from flat in many texels; chips/edges reveal metal.
        size_t bent = 0;
        for (size_t i = 0; i < normal.rgba.size(); i += 4) bent += std::abs(int(normal.rgba[i]) - 128) > 20 || std::abs(int(normal.rgba[i + 1]) - 128) > 20;
        check(bent > 500, "normal map has detail (" + std::to_string(bent) + " bent texels)");
        const auto &orm = m.images[size_t(base.mrTex)];
        int metalMax = 0, aoMin = 255;
        for (size_t i = 0; i < orm.rgba.size(); i += 4) { metalMax = std::max(metalMax, int(orm.rgba[i + 2])); aoMin = std::min(aoMin, int(orm.rgba[i])); }
        check(metalMax > 128, "edge wear / chips reveal metal");
        // Determinism and GLB export.
        auto again = build(doc);
        check(again.model->images.size() == m.images.size(), "same image count");
        for (size_t i = 0; i < m.images.size(); ++i) check(again.model->images[i].rgba == m.images[i].rgba, "bake deterministic: " + m.images[i].name);
        const auto glb = exportGlb(m);
        for (const char *key : {"\"normalTexture\"", "\"occlusionTexture\"", "\"metallicRoughnessTexture\"", "\"baseColorTexture\"", "crate_normal", "crate_lod1_normal"})
            check(glb.find(key) != std::string::npos, std::string("GLB has ") + key);
        // Self bake without source/wear: occlusion only, original factors kept.
        auto self = parse(R"({"version":1,"parameters":{},"materials":[{"id":"m","color":[0.5,0.5,0.5,1],"roughness":0.4}],
          "nodes":[{"id":"cup","material":"m","geometry":{"kind":"lathe","segments":32,
            "profile":[[0,0],[0.5,0],[0.5,0.6],[0.45,0.6],[0.45,0.05],[0,0.05]],"modifiers":[{"kind":"unwrap","resolution":128}]},
            "bake":{"resolution":64,"maps":["occlusion"],"aoSamples":32}}],"clips":[],"skins":[],"graph":null})");
        auto selfBuilt = build(self);
        const auto &sm = selfBuilt.model->materials.back();
        check(sm.occlusionTex >= 0 && sm.normalTex < 0 && sm.mrTex < 0 && std::abs(sm.roughness - .4f) < 1e-6f, "occlusion-only bake");
        check(selfBuilt.report["textureBakes"][0]["targets"][0]["meanOcclusion"].toDouble() < .97, "cup self-occludes");
        // Catalog and errors.
        check(catalog()["textureBake"]["wearPresets"].size() == 3, "catalog lists wear presets");
        auto expectError = [&](const char *patch, const char *what) {
            Json d = doc;
            Json bake = d["nodes"][1]["bake"];
            const Json p = Json::parse(patch);
            for (auto &[k, v] : p.members()) bake.set(k, v);
            d.member("nodes").at(1).set("bake", bake);
            bool threw = false;
            try { build(d); } catch (const std::exception &) { threw = true; }
            check(threw, std::string("rejects ") + what);
        };
        expectError(R"({"source":"nope"})", "unknown source");
        expectError(R"({"resolution":4096})", "resolution");
        expectError(R"({"maps":["albedo"]})", "unknown map");
        expectError(R"({"wear":"rusty"})", "unknown wear preset");
        expectError(R"({"aoSamples":1000})", "too many samples");
        expectError(R"({"colour":1})", "unknown key");
        // Example document: volume CSG crate (grooves, bolts, dents) baked onto a chamfered box and its LOD.
        {
            std::ifstream in(std::string(AIVERSE_MODELING_EXAMPLES) + "/texture-bake.json", std::ios::binary);
            std::stringstream text;
            text << in.rdbuf();
            const Json example = Json::parse(text.str());
            check(example.isObject(), "example parses");
            const auto t0 = std::chrono::steady_clock::now();
            auto ex = build(example);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            const auto &et = ex.report["textureBakes"][0]["targets"];
            check(et.size() == 2 && et[0]["hitRatio"].toDouble() > .98 && et[1]["hitRatio"].toDouble() > .98,
                  "example rays find the detail " + et.dump(-1).substr(0, 300));
            std::cout << "example build with bake: " << ms << " ms, source triangles " << ex.report["textureBakes"][0]["sourceTriangles"].dump(-1)
                      << ", base " << et[0]["milliseconds"].dump(-1) << " ms, lod " << et[1]["milliseconds"].dump(-1) << " ms\n";
            if (const char *dir = std::getenv("AIVERSE_MODELING_DUMP_DIR")) {
                Json plain = example;
                Json crate = plain["nodes"][1];
                auto copy = Json::object();
                for (auto &[k, v] : crate.members())
                    if (k != "bake") copy.set(k, v);
                plain.member("nodes").at(1) = copy;
                std::ofstream(std::string(dir) + "/texture-bake.glb", std::ios::binary) << exportGlb(*ex.model);
                std::ofstream(std::string(dir) + "/texture-bake-plain.glb", std::ios::binary) << exportGlb(*build(plain).model);
                auto detail = example;
                detail.set("lod", Json());
                detail.member("nodes").at(0).set("construction", Json::fromBool(false));
                copy.set("construction", Json::fromBool(true));
                detail.member("nodes").at(1) = copy;
                std::ofstream(std::string(dir) + "/texture-bake-detail.glb", std::ios::binary) << exportGlb(*build(detail).model);
            }
        }
        std::cout << "texture bake: report " << targets[0].dump(-1).substr(0, 200) << "\n";
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling texture bake: " << checks << " checks passed\n";
    return 0;
}
