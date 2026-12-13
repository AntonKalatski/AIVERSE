// Modeling library: parametric generators (building, room, stairs, fence, tree, bush, rock), seeded variants,
// generator nodes in documents and the boxes / skeleton / foliage element geometry.
#include <aiverselib/modeling/Generators.h>
#include <aiverselib/modeling/Modeling.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cmath>
#include <functional>
#include <iostream>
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
static double volume(const Mesh &m) {
    double v = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        v += dot(m.vertices[m.indices[i]].pos, cross(m.vertices[m.indices[i + 1]].pos, m.vertices[m.indices[i + 2]].pos)) / 6.;
    return v;
}
static float num(const Json &j) { return float(j.toDouble()); }

int main(int argc, char **argv) {
    try {
        // ---- a face collapsed by a zero taper keeps its nominal axis (rotated), not rounding noise (Metal regression)
        {
            const GenBox ridge{12.5f, 7.f, -18.f, 3.f, 2.f, 4.f, .7f, -1.3f, 2.1f, 0.f, .6f, 0.f, 0.f};
            const auto up = aiverse::modeling::gen_detail::rotateXyz({.7f, -1.3f, 2.1f}, {0, 1, 0});
            for (uint32_t k = 8; k < 12; ++k) {
                const auto n = genBoxVertex(ridge, k).n;
                check(std::abs(n.x - up.x) < 1e-5f && std::abs(n.y - up.y) < 1e-5f && std::abs(n.z - up.z) < 1e-5f,
                      "degenerate top face normal is the rotated +Y axis");
            }
        }
        // ---- element geometry
        {
            auto m = geometry(Json::parse(R"({"kind":"boxes","boxes":[[0,0,0, 2,1,0.5],[3,1,0, 1,1,1, 0.3,0.7,-0.2, 1,1]]})"));
            check(m.vertices.size() == 48 && m.indices.size() == 72, "two boxes: 48 vertices, 72 indices");
            check(std::abs(volume(m) - (1.0 + 1.0)) < 1e-4, "box volumes add up and winding is outward: " + std::to_string(volume(m)));
            for (size_t i = 0; i < m.indices.size(); i += 3) {
                const auto &a = m.vertices[m.indices[i]];
                const auto n = cross(m.vertices[m.indices[i + 1]].pos - a.pos, m.vertices[m.indices[i + 2]].pos - a.pos);
                check(dot(n, a.nrm) > 0, "box triangle faces its stored normal");
            }
            // Wedge (gable roof) and pyramid volumes: 1/2 and 1/3 of the box.
            auto wedge = geometry(Json::parse(R"({"kind":"boxes","boxes":[[0,0,0, 2,1,2, 0,0,0, 1,0]]})"));
            check(std::abs(volume(wedge) - 2.0) < 1e-4, "wedge volume is half the box");
            auto right = geometry(Json::parse(R"({"kind":"boxes","boxes":[[0,0,0, 2,1,2, 0,0,0, 1,0, 0,-1]]})"));
            check(std::abs(volume(right) - 2.0) < 1e-4, "right-angled wedge volume is half the box");
            float topZ = 1e9f;
            for (auto &v : right.vertices) if (v.pos.y > .4f) topZ = std::min(topZ, v.pos.z);
            check(std::abs(topZ + 1) < 1e-5f, "shifted ridge sits on the back edge");
            auto pyramid = geometry(Json::parse(R"({"kind":"boxes","boxes":[[0,0,0, 2,1,2, 0,0,0, 0,0]]})"));
            check(std::abs(volume(pyramid) - 4.0 / 3.0) < 1e-4, "pyramid volume is a third of the box");
            for (auto &v : pyramid.vertices) check(std::isfinite(v.nrm.x) && std::abs(length(v.nrm) - 1) < 1e-4f, "degenerate top keeps unit normals");
            // Tube: ring vertices at their radii, around the axis.
            auto tube = geometry(Json::parse(R"({"kind":"skeleton","sides":8,"segments":[[0,0,0, 0,2,0, 0.3,0.1],[1,0,0, 2,1,0.5, 0.2,0.2]]})"));
            check(tube.vertices.size() == 2 * 18 && tube.indices.size() == 2 * 48, "skeleton vertex / index counts");
            for (int k = 0; k < 18; ++k) {
                const auto &p = tube.vertices[size_t(k)].pos;
                const float r = std::sqrt(p.x * p.x + p.z * p.z);
                check(std::abs(r - (k < 9 ? 0.3f : 0.1f)) < 1e-5f, "tube ring radius");
                check(std::abs(p.y - (k < 9 ? 0.f : 2.f)) < 1e-6f, "tube ring height");
                check(tube.vertices[size_t(k)].nrm.y > 0, "tapered tube normals tilt toward the thin end");
            }
            auto cards = geometry(Json::parse(R"({"kind":"foliage","cards":[[0,1,0, 0,1,0, 0.5,0.3],[2,1,0, 1,1,0, 1,0]]})"));
            check(cards.vertices.size() == 48 && cards.indices.size() == 72, "foliage counts");
            for (size_t k = 0; k < 24; ++k) {
                const auto &p = cards.vertices[k].pos;
                check(std::abs(p.y - 1) <= 0.25f + 1e-5f && std::sqrt(p.x * p.x + p.z * p.z) <= 0.25f + 1e-5f, "card inside its size");
            }
            check(throws([] { geometry(Json::parse(R"({"kind":"boxes","boxes":[[0,0,0,1,-1,1]]})")); }), "negative box size rejected");
            check(throws([] { geometry(Json::parse(R"({"kind":"skeleton","sides":2,"segments":[[0,0,0,0,1,0,1,1]]})")); }), "too few sides rejected");
            check(throws([] { geometry(Json::parse(R"({"kind":"foliage","cards":[]})")); }), "empty foliage rejected");
        }
        // ---- catalog
        const auto cat = generatorCatalog();
        std::set<std::string> ids;
        for (auto &k : cat["kinds"].items()) ids.insert(k.getStr("id"));
        check(ids == std::set<std::string>{"building", "room", "stairs", "fence", "tree", "bush", "rock"}, "catalog lists 7 generators");
        check(catalog()["generators"].size() == 7, "modeling catalog includes generators");
        // ---- every kind and style builds, rests on the ground, is reproducible and varies by seed
        size_t totalTriangles = 0;
        const auto start = std::chrono::steady_clock::now();
        for (auto &k : cat["kinds"].items()) {
            const auto kind = k.getStr("id");
            const int styles = std::max<int>(1, int(k["styles"].size()));
            for (int style = 0; style < styles; ++style)
                for (uint64_t seed : {1ull, 7ull, 123456ull}) {
                    auto params = styles > 1 ? Json::parse("{\"style\":" + std::to_string(style) + "}") : Json::object();
                    if (kind == "rock") params.set("resolution", Json::number(int64_t(20)));
                    const auto doc = generateDocument(kind, params, seed);
                    const std::string tag = kind + " style " + std::to_string(style) + " seed " + std::to_string(seed);
                    check(doc["nodes"].size() >= 1 && doc["nodes"].size() <= 64, tag + ": compact node list");
                    check(generateDocument(kind, params, seed).dump(-1) == doc.dump(-1), tag + ": same seed, same document");
                    auto built = build(doc);
                    check(built.model && !built.model->indices.empty(), tag + ": builds");
                    totalTriangles += built.model->indices.size() / 3;
                    const auto d = describeModel(*built.model);
                    const float bottom = num(d["min"][1]);
                    check(std::abs(bottom) < 0.05f, tag + ": rests on y = 0 (bottom " + std::to_string(bottom) + ")");
                    if (kind != "fence" && kind != "stairs") {
                        const float cx = (num(d["min"][0]) + num(d["max"][0])) * .5f, sx = num(d["size"][0]);
                        check(std::abs(cx) < (kind == "tree" ? 0.5f : 0.35f) * sx + 0.05f, tag + ": roughly centred on x");
                    }
                    if (kind == "building") {
                        check(num(d["max"][1]) > doc["generated"]["parameters"]["floors"].toDouble() * 2.3, tag + ": taller than its floors");
                    }
                    if (kind == "tree") check(num(d["max"][1]) > num(doc["generated"]["parameters"]["height"]) * 0.55f, tag + ": tree height");
                }
            const auto a = generateDocument(kind, Json(), 1), b = generateDocument(kind, Json(), 2);
            check(a.dump(-1) != b.dump(-1), kind + ": another seed gives another object");
            // vary=false keeps defaults: only layout randomness changes.
            const auto fixed = generateDocument(kind, Json(), 99, Json::parse(R"({"vary":false})"));
            for (auto &p : k["parameters"].items())
                check(std::abs(num(fixed["generated"]["parameters"][p.getStr("name")]) - num(p["default"])) < 1e-4f, kind + ": vary=false keeps default " + p.getStr("name"));
        }
        // Many seeds with every parameter varied: each must build (catches out-of-range values drawn by the seed).
        for (auto &k : cat["kinds"].items())
            for (uint64_t seed = 100; seed < 140; ++seed) {
                auto params = k.getStr("id") == "rock" ? Json::parse(R"({"resolution":12})") : Json::object();
                const auto doc = generateDocument(k.getStr("id"), params, seed);
                check(!build(doc).model->indices.empty(), k.getStr("id") + " seed " + std::to_string(seed) + " builds");
            }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::cout << "generators: all kinds x styles x 3 seeds built, " << totalTriangles << " triangles in " << seconds << " s\n";
        // Explicit parameters win over variation.
        {
            const auto doc = generateDocument("building", Json::parse(R"({"floors":5,"width":12})"), 42);
            check(num(doc["generated"]["parameters"]["floors"]) == 5 && num(doc["generated"]["parameters"]["width"]) == 12, "given parameters kept");
            const auto d = describeModel(*build(doc).model);
            check(std::abs(num(d["size"][0]) - 12.1f) < 2.0f, "building width follows the parameter");
            // Changing one parameter does not reshuffle the other drawn parameters.
            const auto e = generateDocument("building", Json::parse(R"({"floors":3,"width":12})"), 42);
            check(num(e["generated"]["parameters"]["depth"]) == num(doc["generated"]["parameters"]["depth"]), "draws are per parameter");
        }
        // Stairs climb to the requested height; spiral stays around its column.
        {
            const auto d = describeModel(*build(generateDocument("stairs", Json::parse(R"({"height":3,"style":0,"railing":0,"solid":1})"), 3)).model);
            check(std::abs(num(d["max"][1]) - 3) < 0.01f, "straight stairs reach the height: " + std::to_string(num(d["max"][1])));
            const auto u = describeModel(*build(generateDocument("stairs", Json::parse(R"({"height":3.2,"style":2,"railing":0,"solid":1})"), 3)).model);
            check(std::abs(num(u["max"][1]) - 3.2f) < 0.01f, "U stairs reach the height");
            const auto spiral = generateDocument("stairs", Json::parse(R"({"style":3,"railing":1})"), 3);
            bool rail = false;
            for (auto &n : spiral["nodes"].items()) rail = rail || (n.getStr("id") == "handrail" && n["geometry"].getStr("kind") == "sweep");
            check(rail && !build(spiral).model->indices.empty(), "spiral handrail is a sweep along a curve");
        }
        // Fence along a path follows it.
        {
            Json opts = Json::parse(R"({"path":[[0,0],[6,0],[6,4]]})");
            const auto doc = generateDocument("fence", Json::parse(R"({"style":1})"), 5, opts);
            const auto d = describeModel(*build(doc).model);
            check(num(d["max"][0]) > 5.9f && num(d["max"][2]) > 3.9f && num(d["min"][0]) < 0.1f, "fence covers its path");
            check(throws([] { generateDocument("fence", Json(), 1, Json::parse(R"({"path":[[0,0,0],[1,1,1]]})")); }), "bad fence path rejected");
            // A curve path (M9 curves): a closed circle of radius 5 gets posts all around it.
            const auto ring = generateDocument("fence", Json::parse(R"({"style":1})"), 5, Json::parse(R"({"path":{"type":"circle","radius":5}})"));
            const auto dr = describeModel(*build(ring).model);
            check(std::abs(num(dr["size"][0]) - 10) < 0.4f && std::abs(num(dr["size"][2]) - 10) < 0.4f, "fence follows a circle curve");
            const auto arc = generateDocument("fence", Json::parse(R"({"style":0})"), 5, Json::parse(R"({"path":{"type":"catmullRom","points":[[0,0],[4,2],[8,0],[12,3]]}})"));
            check(num(describeModel(*build(arc).model)["max"][0]) > 11.8f, "fence follows a Catmull-Rom curve");
        }
        // ---- variants
        {
            const auto v = generatorVariants("tree", Json::parse(R"({"style":0})"), 10, 6);
            check(v.size() == 6, "six variants");
            std::set<std::string> dumps;
            std::set<int64_t> seeds;
            for (auto &e : v.items()) {
                dumps.insert(e["document"].dump(-1));
                seeds.insert(e["seed"].integer());
                check(num(e["parameters"]["style"]) == 0, "variants keep the given style");
            }
            check(dumps.size() == 6 && seeds.size() == 6, "variants differ");
            check(v[0]["seed"].integer() == 10, "first variant uses the base seed");
            check(generatorVariants("tree", Json::parse(R"({"style":0})"), 10, 6).dump(-1) == v.dump(-1), "variants reproducible");
            check(throws([] { generatorVariants("rock", Json(), 1, 65); }), "variant count limit");
        }
        // ---- generator nodes inside documents
        {
            Json doc = emptyDocument();
            doc.member("parameters").set("storeys", Json::number(int64_t(3)));
            doc.set("nodes", Json::parse(R"([
              {"id":"house","translation":[10,0,0],"generator":{"kind":"building","seed":4,"parameters":{"floors":{"param":"storeys"},"style":1},"materials":{"roof":"slate"}}},
              {"id":"oak","translation":[-6,0,2],"generator":{"kind":"tree","seed":9,"parameters":{"style":0}}},
              {"id":"path","geometry":{"kind":"box","size":[1,0.05,4]},"translation":[0,0.025,0]}])"));
            doc.member("materials").push(Json::parse(R"({"id":"slate","color":[0.2,0.22,0.25,1]})"));
            const auto x = expandGenerators(doc);
            bool roofSlate = false, houseMat = false, parented = true;
            for (auto &n : x["nodes"].items()) {
                if (n.getStr("id").rfind("house.", 0) == 0) parented = parented && n.getStr("parent") == "house";
                if (n.getStr("id") == "house.roof") roofSlate = n.getStr("material") == "slate";
                check(!n.has("generator"), "no generator keys after expansion");
            }
            for (auto &m : x["materials"].items()) houseMat = houseMat || m.getStr("id") == "house.wall";
            check(roofSlate && houseMat && parented, "generator materials mapped / prefixed, children parented");
            auto built = build(doc);
            const auto d = describeModel(*built.model);
            check(num(d["max"][0]) > 13 && num(d["min"][0]) < -7, "generators placed by their node transform");
            // The document parameter drives the generator.
            Json taller = edit(doc, Json::parse(R"([{"op":"parameters","values":{"storeys":5}}])"));
            const auto dt = describeModel(*build(taller).model);
            check(num(dt["max"][1]) > num(d["max"][1]) + 4, "document parameter changes the generated floors");
            Json badNodes = Json::parse(R"([{"id":"g","generator":{"kind":"castle"}}])");
            Json badDoc = emptyDocument();
            badDoc.set("nodes", badNodes);
            check(throws([&] { build(badDoc); }), "unknown generator rejected");
            badDoc.set("nodes", Json::parse(R"([{"id":"g","generator":{"kind":"rock","parameters":{"size":-1}}}])"));
            check(throws([&] { build(badDoc); }), "parameter outside range rejected");
            badDoc.set("nodes", Json::parse(R"([{"id":"g","generator":{"kind":"rock","parameters":{"colour":1}}}])"));
            check(throws([&] { build(badDoc); }), "unknown parameter rejected");
            badDoc.set("nodes", Json::parse(R"([{"id":"g","generator":{"kind":"rock","seed":-3}}])"));
            check(throws([&] { build(badDoc); }), "negative seed rejected");
            // Compact form round trip: expanded=false gives one generator node that builds the same model.
            const auto compact = generateDocument("bush", Json::parse(R"({"style":1})"), 77, Json::parse(R"({"expanded":false})"));
            check(compact["nodes"].size() == 1 && compact["nodes"][0].has("generator"), "compact generator node");
            const auto full = generateDocument("bush", Json::parse(R"({"style":1})"), 77);
            check(build(compact).model->indices.size() == build(full).model->indices.size(), "compact and expanded build the same mesh");
        }
        // ---- Lua: generator{} and generate()
        {
            Json log;
            const auto doc = runModelingScript(R"(
                for i = 0, 3 do
                  generator{id = "rock" .. i, kind = "rock", seed = i, translation = {i * 2, 0, 0}, parameters = {style = 0, resolution = 16}}
                end
                local g = generate("fence", {style = 2}, 3)
                print(#g.nodes)
            )", Json(), &log);
            int gens = 0;
            for (auto &n : doc["nodes"].items()) gens += n.has("generator") ? 1 : 0;
            check(gens == 4, "Lua generator{} adds generator nodes");
            check(log.size() == 1 && std::stoi(log[0].str()) >= 1, "Lua generate() returns a document");
            check(build(doc).model->indices.size() > 1000, "Lua generator document builds");
        }
        // ---- examples/modeling/generators/*.lua build, are deterministic and rest on the ground
        if (argc > 1) {
            int examples = 0;
            for (auto &e : std::filesystem::directory_iterator(argv[1])) {
                if (e.path().extension() != ".lua") continue;
                std::ifstream in(e.path());
                std::stringstream text;
                text << in.rdbuf();
                const auto doc = runModelingScript(text.str());
                check(runModelingScript(text.str()).dump(-1) == doc.dump(-1), e.path().filename().string() + ": deterministic");
                const auto built = build(doc);
                const auto d = describeModel(*built.model);
                check(std::abs(num(d["min"][1])) < 0.05f, e.path().filename().string() + ": rests on y = 0");
                std::cout << "example " << e.path().filename().string() << ": " << built.model->nodes.size() << " nodes, size "
                          << d["size"].dump(-1) << ", " << built.report.getInt("triangles") << " triangles\n";
                // Optional review dump: world-space triangles with base colours (tools only).
                if (const char *dir = std::getenv("AIVERSE_MODELING_DUMP_DIR")) {
                    std::ofstream out(std::filesystem::path(dir) / (e.path().stem().string() + ".tris"), std::ios::binary);
                    const auto &m = *built.model;
                    for (size_t i = 0; i < m.nodes.size(); ++i) {
                        if (m.nodes[i].mesh < 0) continue;
                        for (auto &p : m.meshes[size_t(m.nodes[i].mesh)].primitives) {
                            const auto c = p.material >= 0 ? m.materials[size_t(p.material)].baseColor : float4{1, 1, 1, 1};
                            for (uint32_t j = 0; j + 2 < p.indexCount; j += 3) {
                                float v[12];
                                for (int k = 0; k < 3; ++k) {
                                    const auto q = m.bindWorld[i].transformPoint(m.vertices[m.indices[p.firstIndex + j + k]].pos);
                                    v[k * 3] = q.x, v[k * 3 + 1] = q.y, v[k * 3 + 2] = q.z;
                                }
                                v[9] = c.x, v[10] = c.y, v[11] = c.z;
                                out.write(reinterpret_cast<const char *>(v), sizeof v);
                            }
                        }
                    }
                }
                ++examples;
            }
            check(examples >= 3, "at least three generator examples");
        }
        std::cout << "modeling generators: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
}
