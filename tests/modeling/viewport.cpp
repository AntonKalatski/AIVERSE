// Modeling library M6: authoring viewport (preview framing, ray pick, drag gizmos).
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <functional>
#include <iostream>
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
    return Json::parse(R"({"version":1,"parameters":{"w":1},"materials":[{"id":"default"}],"clips":[],"skins":[],"graph":null,"nodes":)" +
                       nodes + "}");
}
static float3 at(const Json &a) { return {float(a[0].toDouble()), float(a[1].toDouble()), float(a[2].toDouble())}; }
int main() {
    try {
        // Two boxes side by side; front view (yaw 0 looks along -Z from +Z).
        const auto d = doc(R"([{"id":"left","translation":[-1,0,0],"geometry":{"kind":"box","size":[1,1,1]}},)"
                           R"({"id":"right","translation":[1,0,0],"geometry":{"kind":"box","size":[1,1,1]}},)"
                           R"({"id":"arm","parent":"right","translation":[0,1,0],"rotation":[0,0.7071068,0,0.7071068],)"
                           R"("geometry":{"kind":"box","size":[0.2,0.2,0.2]}}])");
        const auto built = build(d);
        const auto &m = *built.model;
        const auto front = previewCamera(m, 0, 0);
        check(std::abs(front.target.x) < 1e-5f && front.eye().z > front.target.z, "framing centred, eye on +Z");
        // The centre of the view hits nothing (gap between boxes), left third hits "left" on its +Z face.
        check(!pickModel(m, front, .5f, .5f).hit, "gap between boxes");
        float2 s;
        check(front.worldToScreen({-1, 0, .5f}, 1, 1, s), "project left face centre");
        const auto left = pickModel(m, front, s.x, s.y);
        check(left.hit && m.nodes[size_t(left.node)].name == "left", "pick left box");
        check(std::abs(left.position.z - .5f) < 1e-4f && std::abs(left.normal.z - 1) < 1e-4f, "front face point and normal");
        check(front.worldToScreen({1, 0, .5f}, 1, 1, s), "project right face centre");
        const auto right = pickModel(m, front, s.x, s.y);
        check(right.hit && m.nodes[size_t(right.node)].name == "right", "pick right box");
        // Picked selection feeds the extrude modifier.
        const auto picked = pickJson(m, right);
        check(picked.getStr("node") == "right" && std::abs(picked["select"]["normal"][2].toDouble() - 1) < 1e-4, "pick json");
        auto withExtrude = d;
        auto op = Json::object();
        op.set("kind", Json::string("extrude"));
        op.set("distance", Json::number(0.5, 3));
        op.set("select", picked["select"]);
        auto modifiers = Json::array();
        modifiers.push(op);
        withExtrude.member("nodes").at(1).member("geometry").set("modifiers", modifiers);
        const auto extruded = build(withExtrude);
        check(extruded.model->indices.size() > m.indices.size(), "extruded picked face adds geometry");
        // Child pick: local normal of the rotated arm is in node space.
        check(front.worldToScreen({1, 1, .1f}, 1, 1, s), "project arm");
        const auto arm = pickModel(m, front, s.x, s.y);
        check(arm.hit && m.nodes[size_t(arm.node)].name == "arm", "pick child node");
        check(std::abs(std::abs(arm.localNormal.x) - 1) < 1e-3f, "child local normal rotated into node space");
        // Translate gizmo: dragging right by a quarter view moves "left" along +X by a quarter of the visible extent.
        const float extent = 2 * front.distance * std::tan(front.fovY * .5f);
        const auto moved = gizmoEdit(d, "left", "translate", .25f, 0, 0, 0);
        check(std::abs(at(moved["nodes"][0]["translation"]).x - (-1 + .25f * extent)) < 1e-4f, "translate along view right");
        const auto lifted = gizmoEdit(d, "left", "translate", 0, -.1f, 0, 0);
        check(std::abs(at(lifted["nodes"][0]["translation"]).y - .1f * extent) < 1e-4f, "drag up moves up");
        // Child translation is in parent space: the arm's parent is unrotated, so world == parent axes here.
        const auto armMoved = gizmoEdit(d, "arm", "translate", .1f, 0, 0, 0);
        check(std::abs(at(armMoved["nodes"][2]["translation"]).x - .1f * extent) < 1e-4f, "child moves in parent space");
        // Rotate: horizontal half view = quarter turn around up (Y).
        const auto turned = gizmoEdit(d, "left", "rotate", .5f, 0, 0, 0);
        const auto &q = turned["nodes"][0]["rotation"];
        check(std::abs(std::abs(q[1].toDouble()) - std::sin(3.14159265 / 4)) < 1e-4 && std::abs(q[3].toDouble() - std::cos(3.14159265 / 4)) < 1e-4,
              "rotate quarter turn about Y");
        // Scale: drag up grows by e^(2*0.25).
        const auto grown = gizmoEdit(d, "left", "scale", 0, -.25f, 0, 0);
        check(std::abs(at(grown["nodes"][0]["scale"]).x - std::exp(.5f)) < 1e-4f, "scale up");
        check(build(grown).model->findNode("left") >= 0, "edited document builds");
        // Errors.
        check(throws([&] { gizmoEdit(d, "nope", "translate", .1f, 0, 0, 0); }), "unknown node");
        check(throws([&] { gizmoEdit(d, "left", "shear", .1f, 0, 0, 0); }), "unknown mode");
        check(throws([&] { gizmoEdit(d, "left", "translate", NAN, 0, 0, 0); }), "non-finite drag");
        const auto bound = doc(R"([{"id":"b","translation":[{"param":"w"},0,0],"geometry":{"kind":"box","size":[1,1,1]}}])");
        check(throws([&] { gizmoEdit(bound, "b", "translate", .1f, 0, 0, 0); }), "parameter-bound translation refused");
        check(throws([&] { pickModel(m, front, 2, .5f); }), "pick outside view");
        std::cout << "modeling viewport: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
