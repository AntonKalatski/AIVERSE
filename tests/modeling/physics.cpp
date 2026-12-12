// Modeling library M8: collision shapes (fits, physics scene bodies, real Box3D drops) and pre-fractured pieces.
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#ifdef AIVERSE_MODELING_TEST_BOX3D
#include "engine/physics/Scene.h"
#endif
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
static Json doc(const std::string &nodes) {
    return Json::parse(R"({"version":1,"parameters":{},"materials":[{"id":"default"},{"id":"stone"}],"clips":[],"skins":[],"graph":null,"nodes":)" +
                       nodes + "}");
}
static double volumeOf(const Model &m, const std::string &prefix) {
    double v = 0;
    for (size_t i = 0; i < m.nodes.size(); ++i) {
        if (m.nodes[i].mesh < 0 || m.nodes[i].name.rfind(prefix, 0) != 0) continue;
        for (auto &p : m.meshes[size_t(m.nodes[i].mesh)].primitives)
            for (uint32_t j = p.firstIndex; j < p.firstIndex + p.indexCount; j += 3)
                v += dot(m.vertices[m.indices[j]].pos, cross(m.vertices[m.indices[j + 1]].pos, m.vertices[m.indices[j + 2]].pos)) / 6.;
    }
    return v;
}
static const Json *shapeOf(const Json &c, const std::string &node) {
    for (auto &s : c["shapes"].items())
        if (s.getStr("node") == node) return &s;
    return nullptr;
}
#ifdef AIVERSE_MODELING_TEST_BOX3D
// Drop a small ball over (x, z) from y onto the bodies and return where it settles.
static float drop(const Json &bodies, float x, float y, float z, float radius = 0.05f) {
    auto scene = Json::object();
    scene.set("bodies", bodies);
    auto s = physics::Scene::fromJson(scene);
    physics::BodyDesc d;
    d.shape = physics::ShapeKind::Sphere;
    d.radius = radius;
    d.motion = physics::Motion::Dynamic;
    d.position = {x, y, z};
    const auto ball = s->create(d);
    check(ball != physics::kNoBody, "ball created");
    for (int k = 0; k < 600; ++k) s->step();
    return s->position(ball).y;
}
#endif
int main() {
    try {
        // A rotated box part: the node-frame fit is exact.
        const auto rotated = build(doc(R"([{"id":"b","translation":[0,0.5,0],"rotation":[0,0.3826834,0,0.9238795],)"
                                        R"("geometry":{"kind":"box","size":[2,1,0.5]}}])"));
        const auto c1 = collisionShapes(*rotated.model);
        const auto *b = shapeOf(c1, "b");
        check(b && b->getStr("shape") == "box" && std::abs((*b)["excess"].toDouble()) < 1e-3, "rotated box fits exactly");
        check(std::abs((*b)["size"][0].toDouble() - 2) < 1e-4 && std::abs((*b)["size"][2].toDouble() - 0.5) < 1e-4, "box size kept");
        check(std::abs(std::abs((*b)["rotation"][1].toDouble()) - 0.3826834) < 1e-4, "box rotation is the node rotation");
        // A sphere fits as a sphere, a long cylinder as a capsule along its axis.
        const auto round = build(doc(R"([{"id":"s","geometry":{"kind":"sphere","radius":0.3,"segments":32,"rings":16}},)"
                                      R"({"id":"c","translation":[2,0,0],"rotation":[0,0,0.7071068,0.7071068],)"
                                      R"("geometry":{"kind":"cylinder","radius":0.1,"height":2,"segments":24}}])"));
        const auto c2 = collisionShapes(*round.model);
        check(shapeOf(c2, "s")->getStr("shape") == "sphere" && std::abs((*shapeOf(c2, "s"))["radius"].toDouble() - 0.3) < 1e-3, "sphere fit");
        const auto *cap = shapeOf(c2, "c");
        check(cap->getStr("shape") == "capsule" && std::abs((*cap)["radius"].toDouble() - 0.1) < 2e-3, "capsule fit radius");
        // Capsule axis (local Y rotated) lies along world X for the rotated cylinder.
        {
            quat q{float((*cap)["rotation"][0].toDouble()), float((*cap)["rotation"][1].toDouble()),
                   float((*cap)["rotation"][2].toDouble()), float((*cap)["rotation"][3].toDouble())};
            check(std::abs(std::abs(q.rotate({0, 1, 0}).x) - 1) < 1e-4f, "capsule axis along the cylinder");
        }
        // Mesh mode welds vertices; bodies follow the physics scene format.
        const auto mesh = collisionShapes(*rotated.model, Json::parse(R"({"mode":"mesh"})"));
        check(mesh["mesh"]["vertices"].size() == 8 && mesh["mesh"]["indices"].size() == 36, "welded box mesh");
        const auto staticBodies = physicsBodies(c2, "props", "static");
        check(staticBodies.size() == 2 && staticBodies[0].getStr("id") == "props.s" && staticBodies[1].has("axis"), "static bodies per part");
        const auto dynamicBody = physicsBodies(c2, "props", "dynamic");
        check(dynamicBody.size() == 1 && dynamicBody[0].getStr("motion") == "dynamic", "dynamic object is one body");
        check(throws([&] { physicsBodies(c2, "p", "floating", {}); }), "unknown motion rejected");
        check(throws([&] { collisionShapes(*rotated.model, Json::parse(R"({"mode":"voxels"})")); }), "unknown mode rejected");

        // Example table as static scenery: per-part bodies (top + legs).
        std::ifstream in(std::filesystem::path(AIVERSE_MODELING_EXAMPLES) / "table.lua");
        std::stringstream text;
        text << in.rdbuf();
        const auto table = build(runModelingScript(text.str()));
        const auto tableShapes = collisionShapes(*table.model);
        check(tableShapes["shapes"].size() == 7 && std::abs(tableShapes["whole"]["size"][1].toDouble() - 0.75) < 1e-3,
              "table shapes and overall height");
#ifdef AIVERSE_MODELING_TEST_BOX3D
        auto ground = Json::parse(R"({"id":"ground","motion":"static","shape":"box","position":[0,-0.5,0],"size":[20,1,20]})");
        auto withGround = [&](Json bodies) {
            bodies.push(ground);
            return bodies;
        };
        const float onTop = drop(withGround(physicsBodies(tableShapes, "table", "static")), 0.3f, 1.5f, 0.1f);
        check(std::abs(onTop - 0.8f) < 0.02f, "ball rests on the table top: " + std::to_string(onTop));
        const float under = drop(withGround(physicsBodies(tableShapes, "table", "static")), 0.0f, 0.3f, 0.0f);
        check(std::abs(under - 0.05f) < 0.02f, "ball under the table falls to the floor: " + std::to_string(under));
        // Static mesh body: the rotated box's top face at y = 1.
        const float onMesh = drop(withGround(physicsBodies(mesh, "slab", "static")), 0.1f, 2.f, 0.f);
        check(std::abs(onMesh - 1.05f) < 0.02f, "ball rests on the mesh body: " + std::to_string(onMesh));
        // Dynamic object: the whole sphere falls and rests on the ground at its radius.
        {
            auto bodies = physicsBodies(collisionShapes(*build(doc(R"([{"id":"s","translation":[0,2,0],"geometry":{"kind":"sphere","radius":0.3}}])")).model),
                                        "rock", "dynamic");
            bodies.push(ground);
            auto scene = Json::object();
            scene.set("bodies", bodies);
            auto s = physics::Scene::fromJson(scene);
            for (int k = 0; k < 600; ++k) s->step();
            // The only dynamic body; find it through a ray down the centre.
            physics::QueryFilter filter;
            const auto hit = s->raycast({0, 5, 0}, {0, -10, 0}, filter);
            check(hit.body != physics::kNoBody && std::abs(hit.point.y - 0.6f) < 0.03f,
                  "dynamic sphere settles on the ground: " + std::to_string(hit.point.y));
        }
#else
        std::cout << "note: Box3D drop checks skipped (AIVERSE::physics not built)\n";
#endif

        // Fracture a box into pieces: volumes add up, bonds join existing pieces, same seed = same document.
        const auto block = doc(R"([{"id":"wall","material":"stone","translation":[0,0.5,0],"geometry":{"kind":"box","size":[1,1,0.3]}}])");
        const auto f1 = fractureDocument(block, "wall", 8, 7);
        const auto pieces = build(f1["document"]);
        check(f1["pieces"].size() >= 2 && f1["pieces"].size() <= 8, "pieces kept: " + std::to_string(f1["pieces"].size()));
        check(std::abs(volumeOf(*pieces.model, "wall.piece") - 0.3) < 1e-3,
              "piece volumes add up to the wall: " + std::to_string(volumeOf(*pieces.model, "wall.piece")));
        check(pieces.model->findNode("wall") >= 0 && pieces.model->nodes[size_t(pieces.model->findNode("wall"))].mesh < 0,
              "original becomes construction");
        std::map<std::string, int> seen;
        for (auto &p : f1["pieces"].items()) seen[p.getStr("id")] = 1;
        check(f1["bonds"].size() >= f1["pieces"].size() - 1, "enough bonds to connect pieces");
        for (auto &bnd : f1["bonds"].items())
            check(seen.count(bnd.getStr("a")) && seen.count(bnd.getStr("b")) && bnd["area"].toDouble() > 0, "bond joins pieces");
        check(fractureDocument(block, "wall", 8, 7)["document"].dump(-1) == f1["document"].dump(-1), "deterministic for a seed");
        check(fractureDocument(block, "wall", 8, 8)["document"].dump(-1) != f1["document"].dump(-1), "seed changes the cut");
        check(pieces.model->materials[size_t(pieces.model->meshes[size_t(pieces.model->nodes[size_t(pieces.model->findNode(f1["pieces"][0].getStr("id")))].mesh)].primitives[0].material)].name == "stone",
              "pieces keep the material");
        // Pieces stay where the wall was (children of the construction node).
        const auto all = describeModel(*pieces.model);
        check(std::abs(all["min"][1].toDouble()) < 1e-4 && std::abs(all["max"][1].toDouble() - 1) < 1e-4, "pieces in place");
        // A rounded shape: cells outside the sphere drop out, volumes still add up.
        const auto ball = doc(R"([{"id":"ball","geometry":{"kind":"sphere","radius":0.5,"segments":16,"rings":8}}])");
        const double ballVolume = volumeOf(*build(ball).model, "ball");
        const auto f2 = fractureDocument(ball, "ball", 12, 3);
        check(std::abs(volumeOf(*build(f2["document"]).model, "ball.piece") - ballVolume) < 2e-3, "sphere pieces add up");
        check(throws([&] { fractureDocument(block, "wall", 1, 0); }), "too few pieces");
        check(throws([&] { fractureDocument(block, "nope", 4, 0); }), "unknown node");
        // SHATTER D2: the fractured wall as a destruction asset that the engine parser accepts.
        {
            const auto asset = destructionAsset(f1, "wall", Json::parse(R"({"interiorMaterial":"stone-inner"})"));
            check(asset.getStr("format") == "aiverse.destruction" && asset.getInt("version") == 1, "asset format");
            const auto &chunks = asset["chunks"];
            check(chunks.size() == f1["pieces"].size() + 1, "intact chunk + one chunk per piece");
            check(chunks[0].getInt("parent") == -1 && chunks[0].getBool("anchored"), "intact chunk is the anchored root");
            int anchoredPieces = 0;
            for (size_t i = 1; i < chunks.size(); ++i) {
                check(chunks[i].getInt("parent") == 0 && chunks[i].getInt("health") >= 1, "pieces are children of the root");
                anchoredPieces += chunks[i].getBool("anchored") ? 1 : 0;
                check(chunks[i]["box"][1].toDouble() > -1e-4, "piece boxes sit on or above the ground");
            }
            check(anchoredPieces >= 1 && anchoredPieces < int(chunks.size()) - 1, "bottom pieces anchored, top ones not");
            check(asset["bonds"].size() == f1["bonds"].size(), "one bond per shared face");
            for (auto &bnd : asset["bonds"].items())
                check(bnd.getInt("a") >= 1 && bnd.getInt("b") >= 1 && bnd.getInt("strength") >= 1, "bonds join pieces");
            const auto loose = destructionAsset(f1, "wall", Json::parse(R"({"intact":false,"healthPerCubicMeter":10})"));
            check(loose["chunks"].size() == f1["pieces"].size() && loose["chunks"][0].getInt("parent") == -1,
                  "intact:false gives top-level pieces");
            check(destructionAsset(f1, "wall").dump(-1) == destructionAsset(f1, "wall").dump(-1), "export is deterministic");
            check(throws([&] { destructionAsset(Json::object(), "wall"); }), "rejects a non-fracture input");
        }
        std::cout << "modeling physics: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
