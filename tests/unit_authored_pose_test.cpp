// The unit runtime applies the Studio-authored map Transform (components.Transform):
// Y rotation -> unit facing, height / X-Z tilt / per-axis scale -> AuthoredPose,
// persisted and checksummed; GameView turns it into the same world frame Studio shows.
#include "engine/data/JsonCompose.h"
#include "engine/game/GameCore.h"
#include "engine/world/nereid/NereidSphereWater.h"
#include "engine/view/game/GameView.h"
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
using namespace aiverse;
namespace g = aiverse::game;
static void check(bool yes, const std::string& what) { if (!yes) throw std::runtime_error(what); }
static Json baseMap(const std::string& base) { return Json::parseFile(base + "maps/duel.json"); }
static std::unique_ptr<Simulation> make(const Json& map, const std::string& base) {
    Json rules = readComposedJson(base + "rules.json", fileReader());
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<g::GameCore>());
    sim->setup(rules, map);
    return sim;
}
// Buildings snap to their footprint at spawn (GameCore::spawn), so the map
// position is only close to the entity's: take the nearest one within a cell.
static Entity findAt(Simulation& sim, float x, float z) {
    Entity found;
    double best = 1.0;
    sim.world().each<Transform>([&](Entity e, Transform& t) {
        const double dx = t.pos.x.toDouble() - x, dz = t.pos.z.toDouble() - z, d = std::sqrt(dx * dx + dz * dz);
        if (d < best) { best = d; found = e; }
    });
    return found;
}
// aiverse_runtime (renderer, platform) supplies main() and calls aiverseMain, like tests/deferred_loading.cpp.
static void checkPlanetSeaPose() {
    namespace nw = aiverse::lib::nereid;
    const auto rules = Json::parse(R"({"victory":{"mode":"survive","seconds":300},
        "types":{"boat":{"health":{"max":100},"move":{"speed":3,"layer":"naval"}}}})");
    const auto map = Json::parse(R"({
        "world":{"start":"sea","bodies":[{"id":"sea","kind":"planet","radius":64,"faceSize":16,
          "seaLevel":4,"nereid":{"waves":{"amplitude":2,"period":4,"cycles":0}}}]},
        "players":[{"start":{"body":"sea","face":0,"x":4,"y":4}},{"start":{"body":"sea","face":1,"x":4,"y":4}}],
        "entities":[{"type":"boat","owner":1,"at":{"body":"sea","face":4,"x":8,"y":8}}]
    })");
    Simulation sim(SimConfig{7,20,0,true},std::make_unique<g::GameCore>());
    sim.setup(rules,map);
    const auto ship=static_cast<g::GameCore&>(sim.module()).mapPlaced().at(0);
    g::GameScene frame;
    for (int tick=0;tick<=60;++tick) {
        sim.step();
        if (tick!=20 && tick!=60) continue;
        const auto before=sim.checksum();
        g::sceneFromSim(sim,frame,1,0);
        check(frame.planetSwells.size()==1,"missing body swell");
        const auto& contact=sim.world().get<nw::WaterSphereContactComponent>(ship);
        const float expected=float(contact.sample.surfaceRadius.toDouble())-68.f;
        check(std::abs(expected-(tick==20?2.f:-2.f))<.001f,"wrong signed sea level");
        bool found=false;
        for (const auto& obj:frame.objects) if (obj.entity==ship) {
            found=true;
            check(std::abs(obj.navalSwell-expected)<.001f,"boat pose and water diverged");
        }
        check(found && before==sim.checksum(),"view mutated simulation or lost vessel");
    }
}

int aiverseMain(int, char**) {
    checkPlanetSeaPose();
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    // Plain map: no pose component registered, save format unchanged (v9).
    {
        auto plain = make(baseMap(base), base);
        const std::string bytes = plain->serialize();
        check(bytes.size() > 8 && uint8_t(bytes[4])==(aiverse::kDeterministicSimulation?9:15), "map without Transform changed the save version");
    }
    Json map = baseMap(base);
    auto& entities = map.member("entities");
    Json& e0 = entities.at(1);   // a neutral village at [9.6, 18.2]
    e0.set("components", Json::parse(R"({"Transform":{"y":2.5,"rotation":[10,90,-20],"scale":[2,1,0.5]}})"));
    Json& e1 = entities.at(2);   // [9.6, 9.8]: yaw only -> facing, no pose
    e1.set("components", Json::parse(R"({"Transform":{"yaw":90}})"));
    auto sim = make(map, base), peer = make(map, base);
    check(sim->checksum() == peer->checksum(), "authored pose not deterministic");
    const Entity posed = findAt(*sim, 9.6f, 18.2f), yawOnly = findAt(*sim, 9.6f, 9.8f);
    check(posed.valid() && yawOnly.valid(), "authored entities not spawned");
    const auto* pose = sim->world().tryGet<g::AuthoredPose>(posed);
    check(pose && pose->hasY && pose->y == Real::fromRatio(5, 2), "Transform Y not applied");
    check(pose->rotX == Real::fromInt(10) && pose->rotZ == Real::fromInt(-20), "Transform X/Z rotation not applied");
    check(pose->scale.x == Real::fromInt(2) && pose->scale.y == Real::fromInt(1) && pose->scale.z == Real::fromRatio(1, 2), "Transform scale not applied");
    check(!sim->world().tryGet<g::AuthoredPose>(yawOnly), "yaw-only Transform must not add a pose");
    // Transform yaw 90 (counter-clockwise) == map facing 270 (west): forward -X.
    for (Entity e : {posed, yawOnly}) {
        const Vec3 f = sim->world().get<g::Unit>(e).facing;
        check(f.x.toDouble() < -0.999 && std::abs(f.z.toDouble()) < 1e-3, "Transform yaw did not set the unit facing");
    }
    for (int i = 0; i < 6; ++i) { sim->step(); peer->step(); check(sim->checksum() == peer->checksum(), "authored pose replay diverged"); }
    const std::string bytes = sim->serialize();
    check(!bytes.empty(), "save with AuthoredPose failed");
    auto loaded = make(map, base); std::string error;
    check(loaded->deserialize(bytes, &error), "reload: " + error);
    check(loaded->checksum() == sim->checksum(), "reloaded checksum mismatch");
    check(loaded->world().tryGet<g::AuthoredPose>(posed) && loaded->world().get<g::AuthoredPose>(posed).scale.x == Real::fromInt(2), "pose lost on reload");
    // Bad values are rejected at setup, like Studio does.
    Json bad = baseMap(base);
    bad.member("entities").at(1).set("components", Json::parse(R"({"Transform":{"scale":0}})"));
    bool threw = false;
    try { make(bad, base); } catch (const std::exception&) { threw = true; }
    check(threw, "invalid Transform scale accepted");
    // View frame: matches Studio R = T * Ry(yaw) * Rx * Rz * S on top of the unit +X-forward model.
    g::SceneObject o; o.posed = true; o.poseRotX = 10; o.poseRotZ = -20; o.poseScale = {2, 1, .5f};
    const float yawDeg = 90, kDeg = 0.017453292f;
    const render::float3 p{3, 1, 4};
    const render::mat4 unitFrame = g::authoredPoseFrame(o, yawDeg * kDeg + 1.5707963f, p) *
        render::mat4::translate(p) * render::mat4::rotateY(yawDeg * kDeg + 1.5707963f);
    const render::mat4 studio = render::mat4::translate(p) * render::mat4::rotateY(yawDeg * kDeg) *
        render::mat4::rotateX(10 * kDeg) * render::mat4::rotateZ(-20 * kDeg) * render::mat4::scale({2, 1, .5f}) *
        render::mat4::rotateY(1.5707963f);
    for (int i = 0; i < 16; ++i) check(std::abs(unitFrame.m[i] - studio.m[i]) < 1e-4f, "view pose frame differs from Studio");
    g::SceneObject plain;
    const render::mat4 id = g::authoredPoseFrame(plain, 1.0f, p), ident{};
    for (int i = 0; i < 16; ++i) check(id.m[i] == ident.m[i], "unposed object frame not identity");
    std::cout << "PASS unit authored Transform: facing, Y, X/Z tilt, scale, save/reload, view frame\n";
    return 0;
}
