// Modeling 4.1.0: moving parts and joints. Hinge / slider / ball / fixed joints baked into node transforms (limits,
// parameters, clamping), joint clip channels (pivot stays fixed, keys subdivided), joint list and edits, Lua, the range
// sweep (lid closing into its box is blocked, opening is free) with the CPU reference kernel, and, with the physics owner
// built, the exported Box3D scene: a lid on a limited hinge falls shut, a drawer on a spring slider settles at its target.
#include <aiverselib/modeling/Joints.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <functional>
#include <iostream>
#ifdef AIVERSE_MODELING_TEST_BOX3D
#include "engine/physics/World.h"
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
static bool near(render::float3 a, render::float3 b, float e) {
    return std::fabs(a.x - b.x) <= e && std::fabs(a.y - b.y) <= e && std::fabs(a.z - b.z) <= e;
}
static int nodeOf(const Model &m, const std::string &name) {
    for (size_t i = 0; i < m.nodes.size(); ++i)
        if (m.nodes[i].name == name) return int(i);
    throw std::runtime_error("no node " + name);
}
static render::float3 worldPoint(const Model &m, const std::string &node, render::float3 local) {
    return m.bindWorld[size_t(nodeOf(m, node))].transformPoint(local);
}
// A chest: base box 1 x 0.5 x 0.6 standing on y = 0, a lid hinged at its back top edge (opens with positive degrees), a
// drawer in a slider along +Z and a knob on a ball joint, a plate welded to the base.
static Json chest() {
    return Json::parse(R"({"version":1,"parameters":{"open":0},
      "materials":[{"id":"wood","color":[0.6,0.4,0.25,1]}],
      "nodes":[
        {"id":"base","material":"wood","translation":[0,0.25,0],"geometry":{"kind":"box","size":[1,0.5,0.6]}},
        {"id":"lid","parent":"base","material":"wood","translation":[0,0.275,0],"geometry":{"kind":"box","size":[1,0.05,0.6]},
         "joint":{"type":"hinge","axis":[-1,0,0],"pivot":[0,0.25,-0.3],"limits":[0,110],"value":{"param":"open"},
                  "physics":{"density":300}}},
        {"id":"drawer","parent":"base","material":"wood","translation":[0,-0.1,0.25],"geometry":{"kind":"box","size":[0.8,0.2,0.1]},
         "joint":{"type":"slider","axis":[0,0,1],"limits":[0,0.4],"value":0,"physics":{"spring":{"hertz":2,"damping":1,"target":0.1}}}},
        {"id":"knob","parent":"drawer","material":"wood","translation":[0,0,0.08],"geometry":{"kind":"sphere","radius":0.03,"segments":12,"rings":8},
         "joint":{"type":"ball","axis":[0,0,1],"cone":30,"value":[0,0,0]}},
        {"id":"plate","parent":"base","material":"wood","translation":[0.52,0,0],"geometry":{"kind":"box","size":[0.04,0.3,0.3]},
         "joint":{"type":"fixed"}}],
      "clips":[],"skins":[],"graph":null})");
}

int main() {
    try {
        const float pi = 3.14159265f;
        // --- bind pose and values ---
        {
            auto doc = chest();
            auto closed = build(doc);
            // lid front-top edge at value 0: (0, 0.55, 0.3)
            check(near(worldPoint(*closed.model, "lid", {0, 0.025f, 0.3f}), {0, 0.55f, 0.3f}, 1e-5f), "closed lid front edge");
            doc.member("parameters").set("open", Json::number(60.0));
            auto open = build(doc);
            // the lid turns about the back edge (y 0.5, z -0.3): front-bottom corner (z 0.3, y 0.5) goes to
            // z = -0.3 + 0.6 cos 60, y = 0.5 + 0.6 sin 60
            const auto p = worldPoint(*open.model, "lid", {0, -0.025f, 0.3f});
            check(near(p, {0, 0.5f + 0.6f * std::sin(pi / 3), -0.3f + 0.6f * std::cos(pi / 3)}, 1e-4f), "lid opened 60 degrees about its back edge");
            check(near(worldPoint(*open.model, "lid", {0, -0.025f, -0.3f}), {0, 0.5f, -0.3f}, 1e-5f), "hinge edge stays put");
            // slider and ball
            auto values = Json::parse(R"({"drawer":0.3,"knob":[20,0,0]})");
            auto posed = setJointValues(doc, values);
            auto b = build(posed);
            check(near(worldPoint(*b.model, "drawer", {}), {0, 0.15f, 0.55f}, 1e-5f), "drawer slid 0.3 m");
            check(near(worldPoint(*b.model, "knob", {}), {0, 0.15f, 0.63f}, 1e-5f), "knob rides with the drawer");
            const auto tip = worldPoint(*b.model, "knob", {0, 0, 0.03f}) - worldPoint(*b.model, "knob", {});
            check(std::fabs(tip.y + 0.03f * std::sin(20 * pi / 180)) < 1e-5f, "ball turned 20 degrees about X");
            // clamping and refusals
            auto clamped = setJointValues(doc, Json::parse(R"({"lid":150,"drawer":-1,"knob":[50,0,0]})"));
            check(std::fabs(clamped["parameters"]["open"].toDouble() - 110) < 1e-4, "hinge value clamped to the limit, written to its parameter");
            const auto list = jointList(clamped)["joints"];
            check(list.size() == 4, "four joints listed");
            check(std::fabs(list[1]["value"].toDouble()) < 1e-6, "slider clamped to 0");
            const auto knob = list[2]["value"];
            check(knob[0].toDouble() > 29.5 && knob[0].toDouble() <= 30.01, "ball value scaled into its cone");
            check(throws([&] { setJointValues(doc, Json::parse(R"({"lid":150})"), false); }), "unclamped out-of-range value refused");
            check(throws([&] { setJointValues(doc, Json::parse(R"({"plate":1})")); }), "fixed joint has no value");
            check(throws([&] { setJointValues(doc, Json::parse(R"({"base":1})")); }), "node without joint refused");
            doc.member("parameters").set("open", Json::number(120.0));
            check(throws([&] { build(doc); }), "value outside limits refused by build");
            auto bad = chest();
            bad.member("nodes").at(1).member("joint").set("axis", Json::parse("[0,0,0]"));
            check(throws([&] { build(bad); }), "zero axis refused");
            bad = chest();
            bad.member("nodes").at(1).member("joint").set("type", Json::string("spring"));
            check(throws([&] { build(bad); }), "unknown joint type refused");
            bad = chest();
            bad.member("nodes").at(3).member("joint").set("value", Json::parse("[45,0,0]"));
            check(throws([&] { build(bad); }), "ball value outside its cone refused");
        }
        // --- joint list ---
        {
            const auto list = jointList(chest())["joints"];
            const auto &lid = list[0];
            check(lid["node"].str() == "lid" && lid["type"].str() == "hinge" && lid["parameter"].str() == "open", "lid joint listed with its parameter");
            check(std::fabs(lid["worldPivot"][1].toDouble() - 0.5) < 1e-5 && std::fabs(lid["worldPivot"][2].toDouble() + 0.3) < 1e-5, "world pivot");
            check(lid["moving"].size() == 1, "lid moves alone");
            check(list[1]["moving"].size() == 2, "the knob moves with the drawer");
            check(list[1]["unit"].str() == "m" && lid["unit"].str() == "deg", "units");
        }
        // --- setJoint ---
        {
            auto doc = setJoint(chest(), "plate", Json());
            check(jointList(doc)["joints"].size() == 3, "joint removed");
            doc = setJoint(doc, "plate", Json::parse(R"({"type":"hinge","axis":[0,1,0],"limits":[-90,90],"value":45})"));
            check(jointList(doc)["joints"].size() == 4, "joint added");
            check(throws([&] { setJoint(doc, "missing", Json::parse(R"({"type":"hinge"})")); }), "unknown node");
        }
        // --- clips ---
        {
            auto doc = jointClip(chest(), Json::parse(R"({"clip":"Open","keys":{"lid":[[0,0],[1,90]],"drawer":[[0,0],[1,0.4]]}})"));
            auto built = build(doc);
            check(built.model->clips.size() == 1, "clip built");
            const auto &clip = built.model->clips[0];
            size_t rotationKeys = 0;
            for (const auto &c : clip.channels)
                if (c.path == AnimChannel::Rotation) rotationKeys = c.times.size();
            check(rotationKeys == 19, "90 degrees subdivided into 5 degree keys: " + std::to_string(rotationKeys));
            const int lid = nodeOf(*built.model, "lid");
            for (float t : {0.f, 0.37f, 0.5f, 1.f}) {
                auto request = Json::object();
                request.set("clip", Json::string("Open"));
                request.set("time", Json::number(double(t)));
                const auto pose = samplePose(*built.model, request);
                // local lid transform at time t vs the bind pose built at value 90 t
                auto ref = chest();
                ref.member("parameters").set("open", Json::number(double(90 * t)));
                auto rb = build(ref);
                const auto &want = rb.model->nodes[size_t(lid)];
                const auto &got = pose[size_t(lid)];
                check(near(got.t, want.t, 7e-4f), "clip translation (chord between 5 degree keys) matches the joint at t=" + std::to_string(t));
                const float d = std::fabs(got.r.x * want.r.x + got.r.y * want.r.y + got.r.z * want.r.z + got.r.w * want.r.w);
                check(d > 1 - 1e-5f, "clip rotation matches the joint at t=" + std::to_string(t));
            }
            check(throws([&] { jointClip(chest(), Json::parse(R"({"clip":"X","keys":{"lid":[[0,0],[1,200]]}})")); }), "clip key outside limits");
            check(throws([&] { jointClip(chest(), Json::parse(R"({"clip":"X","keys":{"base":[[0,0]]}})")); }), "clip on a node without joint");
            auto both = doc;
            both.member("clips").at(0).member("channels").push(Json::parse(R"({"node":"lid","path":"rotation","times":[0],"values":[[0,0,0,1]]})"));
            check(throws([&] { build(both); }), "joint and rotation channels on one node refused");
            // step interpolation: no subdivision
            auto step = jointClip(chest(), Json::parse(R"({"clip":"Snap","interpolation":"step","keys":{"lid":[[0,0],[1,90]]}})"));
            auto sb = build(step);
            for (const auto &c : sb.model->clips[0].channels) check(c.times.size() == 2, "step keys kept as given");
        }
        // --- Lua ---
        {
            Json log;
            const auto doc = runModelingScript(R"(
                local base = node{id="base", translation={0,0.25,0}, geometry={kind="box", size={1,0.5,0.6}}}
                node{id="lid", parent=base, translation={0,0.275,0}, geometry={kind="box", size={1,0.05,0.6}},
                     joint={type="hinge", axis={-1,0,0}, pivot={0,0.25,-0.3}, limits={0,110}, value=parameter("open", 30)}}
            )", Json::parse(R"({"open":45})"), &log);
            const auto list = jointList(doc)["joints"];
            check(list.size() == 1 && std::fabs(list[0]["value"].toDouble() - 45) < 1e-4, "Lua node joint with a parameter");
        }
        // --- sweep: closing the lid into the box is blocked, opening is free ---
        {
            auto r = jointSweep(chest(), "lid", Json::parse(R"({"from":-30,"to":110,"samples":15})"));
            check(!r["blocked"].boolean(), "closed lid is not blocked (touching is allowed)");
            check(std::fabs(r["freeRange"][0].toDouble()) < 1e-4 && std::fabs(r["freeRange"][1].toDouble() - 110) < 1e-4, "free from 0 to 110 degrees");
            check(std::fabs(r["hitBelow"].toDouble() + 10) < 1e-4, "closing past 0 hits the base");
            check(r["samples"][0]["penetrating"].integer() > 0 && r["samples"][0]["depth"].toDouble() > 0.01, "penetration reported");
            check(r["samples"][14]["penetrating"].integer() == 0, "open lid does not penetrate (it touches only along the hinge)");
            // slider into the back wall: a block behind the drawer
            auto doc = chest();
            doc.member("nodes").push(Json::parse(R"({"id":"stop","parent":"base","translation":[0,-0.1,0.5],"geometry":{"kind":"box","size":[0.8,0.2,0.05]}})"));
            auto s = jointSweep(doc, "drawer", Json::parse(R"({"samples":9,"against":["stop"]})"));
            check(!s["blocked"].boolean() && s.has("hitAbove"), "drawer runs into the stop");
            check(s["freeRange"][1].toDouble() < 0.2, "drawer free travel ends before the stop: " + s["freeRange"].dump(-1));
            check(throws([&] { jointSweep(chest(), "knob"); }), "ball joints are not swept");
        }
        // --- physics export ---
        {
            auto doc = chest();
            doc.member("parameters").set("open", Json::number(80.0));
            auto built = build(doc);
            auto phys = jointPhysics(*built.model, doc, Json::parse(R"({"prefix":"chest"})"));
            check(phys["bodies"].size() == 5, "five rigid groups: base, lid, drawer, knob, plate");
            check(phys["joints"].size() == 4, "four joints");
            const auto &hinge = phys["joints"][0];
            check(hinge["kind"].str() == "hinge" && hinge["a"].str() == "chest.root" && hinge["b"].str() == "chest.lid", "hinge between base and lid");
            check(std::fabs(hinge["value"].toDouble() - 80 * pi / 180) < 1e-5, "hinge value in radians");
            check(std::fabs(hinge["limits"][1].toDouble() - 110 * pi / 180) < 1e-5, "hinge limits in radians");
            check(std::fabs(hinge["axis"][0].toDouble() + 1) < 1e-5, "world hinge axis");
            check(phys["joints"][2]["a"].str() == "chest.drawer", "the knob hangs on the drawer body");
            check(phys["groups"]["chest.root"].size() == 1, "base alone in the root group");
#ifdef AIVERSE_MODELING_TEST_BOX3D
            auto scene = Json::object();
            scene.set("bodies", phys["bodies"]);
            scene.set("joints", phys["joints"]);
            physics::World w(scene);
            check(std::fabs(w.jointValue(0) - 80 * pi / 180) < 1e-4f, "physics reads the authored hinge angle");
            for (int i = 0; i < 300; ++i) w.step();
            const float lid = w.jointValue(0) * 180 / pi, drawer = w.jointValue(1);
            std::cout << "physics: lid " << lid << " deg, drawer " << drawer << " m\n";
            check(std::fabs(lid) < 3, "lid fell shut onto its lower limit: " + std::to_string(lid));
            check(std::fabs(drawer - 0.1f) < 0.01f, "drawer settled at the spring target: " + std::to_string(drawer));
            const auto plate = b3Body_GetPosition(w.find("chest.plate")->body);
            check(std::fabs(plate.y - 0.25f) < 0.01f, "welded plate stays on the static base");
#endif
            check(throws([&] { jointPhysics(*built.model, Json::parse(R"({"version":1,"nodes":[{"id":"a","geometry":{"kind":"box","size":[1,1,1]}}],"materials":[],"clips":[],"skins":[]})"), Json()); }),
                  "model without joints refused");
        }
        {
            const auto cat = catalog();
            check(cat["joints"]["types"].size() == 4, "catalog lists joint types");
        }
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
    std::cout << "modeling joints: " << checks << " checks passed\n";
    return 0;
}
