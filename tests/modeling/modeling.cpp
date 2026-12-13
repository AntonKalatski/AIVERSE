#include <aiverselib/modeling/Modeling.h>
#include "apps/editor/core/ModelingOps.h"
#include "engine/render/AnimationGraph.h"
#include "engine/render/AnimationRig.h"
#include <iostream>
#include <filesystem>
#include <cmath>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
int checks = 0;
void check(bool b, const char *s) {
    ++checks;
    if (!b)
        throw std::runtime_error(s);
}
template <class F> void rejects(F f, const char *s) {
    bool threw = false;
    try {
        f();
    } catch (const std::exception &) {
        threw = true;
    }
    check(threw, s);
}
double volume(const Mesh &m) {
    double v = 0;
    for (size_t i = 0; i < m.indices.size(); i += 3)
        v += dot(m.vertices[m.indices[i]].pos,
                 cross(m.vertices[m.indices[i + 1]].pos, m.vertices[m.indices[i + 2]].pos)) /
             6.;
    return v;
}
int main() {
    try {
        // Runtime slots are not serializable offline assets even if CPU
        // pixels happen to exist. A retired slot cannot become a GLB texture.
        {
            render::Model procedural;
            render::Image image;image.width=image.height=1;image.rgba={255,255,255,255};
            image.proceduralGraphImage=true;
            procedural.images.push_back(image);
            rejects([&]{exportGlb(procedural);},"runtime graph texture exported");
            procedural.images[0].proceduralGraphRetired=true;
            rejects([&]{exportGlb(procedural);},"retired graph slot exported");
            procedural.images.clear();
            procedural.materials.resize(1);
            procedural.materials[0].proceduralGraphPins=render::withGraphMaterialPin({},0,std::make_shared<const render::ProceduralImagePin>());
            rejects([&]{exportGlb(procedural);},"runtime material pin exported");
        }
        auto cableDoc = emptyDocument();
        cableDoc.set("nodes", Json::parse(R"([{"id":"wire","geometry":{"kind":"cable","anchors":[[0,3,0],[6,4,0],[10,3,3]],"strands":3,"sag":0.5}}])"));
        geometry(Json::parse(R"({"kind":"cable","anchors":[[0,0,0],[3,0,0]],"segments":2})"));
        geometry(Json::parse(R"({"kind":"cable","anchors":[[0,0,0],[3,0,0]],"segments":256})"));
        auto cableBuilt = build(cableDoc);
        auto cableBytes = exportGlb(*cableBuilt.model);
        auto cableLoaded = loadModel("cables.glb", [&](const std::string &, std::string &s) {s=cableBytes;return true;});
        check(cableLoaded->indices.size()==cableBuilt.model->indices.size(), "cable GLB roundtrip");
        rejects([] {geometry(Json::parse(R"({"kind":"cable","anchors":[[0,0,0],[0,0,0]]})"));}, "invalid cable anchors");
        rejects([] {geometry(Json::parse(R"({"kind":"cable","anchors":[[0,0,0],[3,0,0]],"strands":1.5})"));}, "fractional strands");
        rejects([] {geometry(Json::parse(R"({"kind":"cable","anchors":[null,[3,0,0]]})"));}, "null cable anchor");
        auto doc = robotDocument();
        auto b = build(doc);
        check(b.model->nodes.size() == 34, "robot hierarchy");
        check(b.model->clips.size() == 4, "robot clips");
        b.model->materials[0].thinTransmission=.375f;
        auto bytes = exportGlb(*b.model);
        std::vector<std::string> warnings;
        auto loaded = loadModel(
            "robot.glb",
            [&](const std::string &, std::string &s) {
                s = bytes;
                return true;
            },
            &warnings);
        check(loaded->materials[0].thinTransmission==.375f,"thin PBR GLB roundtrip");
        check(loaded->nodes.size() == b.model->nodes.size(), "GLB hierarchy roundtrip");
        check(loaded->clips.size() == 4, "GLB clips roundtrip");
        check(loaded->indices.size() == b.model->indices.size(), "GLB mesh roundtrip");
        auto pose = sample(*loaded, Json::parse(R"({"clip":"Walk","time":0.25})"));
        check(std::abs(pose["nodes"][4]["rotation"][2].toDouble()) > .1, "roundtrip animation moves joints");
        auto box = geometry(Json::parse(R"({"kind":"box"})"));
        check(std::abs(volume(box) - 1) < 1e-5, "box winding and volume");
        for (auto kind : {"sphere", "cylinder", "cone", "bevelBox"}) {
            auto g = Json::object();
            g.set("kind", Json::string(kind));
            check(volume(geometry(g)) > 0, "primitive outward winding");
        }
        auto concave =
            geometry(Json::parse(R"({"kind":"extrude","profile":[[0,0],[2,0],[2,1],[1,1],[1,2],[0,2]],"height":2})"));
        check(std::abs(volume(concave) - 6) < 1e-4, "concave extrude volume");
        rejects([] { geometry(Json::parse(R"({"kind":"extrude","profile":[[0,0],[1,1],[0,1],[1,0]]})")); },
                "self intersection rejected");
        auto bevel = box;
        modifier(bevel, Json::parse(R"({"kind":"bevel","amount":0.1})"));
        check(volume(bevel) > 0.5 && volume(bevel) < 1, "convex bevel removes corners");
        auto smooth = box;
        modifier(smooth, Json::parse(R"({"kind":"smoothSubdivision","levels":2})"));
        check(smooth.indices.size() == box.indices.size() * 16, "Loop subdivision topology");
        modifier(smooth, Json::parse(R"({"kind":"uvAtlas"})"));
        for (auto &v : smooth.vertices)
            check(v.uv.x >= 0 && v.uv.x <= 1 && v.uv.y >= 0 && v.uv.y <= 1, "atlas UV range");
        auto offset = box;
        for (auto &v : offset.vertices)
            v.pos.x += .5f;
        check(std::abs(volume(booleanMesh(box, offset, "union")) - 1.5) < .001, "CSG union volume");
        check(std::abs(volume(booleanMesh(box, offset, "subtract")) - .5) < .001, "CSG subtraction volume");
        check(std::abs(volume(booleanMesh(box, offset, "intersect")) - .5) < .001, "CSG intersection volume");
        auto bad = doc;
        bad.member("nodes").at(0).set("parent", Json::string("left0"));
        rejects([&] { build(bad); }, "cycle rejected");
        auto commands = Json::parse(R"([{"op":"parameters","values":{"legLength":1.1}}])");
        auto changed = edit(doc, commands);
        auto longer = build(changed);
        check(longer.model->nodes[size_t(longer.model->findNode("left0.shin"))].t.y < -.5f,
              "parameters rebuild transforms");
        check(doc["parameters"]["legLength"].toDouble() < 1, "edit preserves input");
        auto skin = emptyDocument();
        skin.set("nodes",
                 Json::parse(
                     R"([{"id":"joint"},{"id":"mesh","geometry":{"kind":"box"},"skin":"skin","bindJoint":"joint"}])"));
        skin.set("skins", Json::parse(R"([{"id":"skin","joints":["joint"]}])"));
        auto sk = build(skin);
        bytes = exportGlb(*sk.model);
        loaded = loadModel(
            "skin.glb",
            [&](const std::string &, std::string &s) {
                s = bytes;
                return true;
            },
            &warnings);
        check(loaded->skins.size() == 1 && loaded->vertices[0].weights[0] == 255, "skin roundtrip");
        auto& morphMesh=sk.model->meshes[0];
        morphMesh.morphTargetNames={"jawOpen","eyeBlinkLeft"};morphMesh.weights={.1f,.2f};
        for(auto& primitive:morphMesh.primitives) {
            primitive.morphTargets=2;primitive.morphDeltas.resize(size_t(primitive.vertexCount)*12,.025f);
        }
        const int owner=sk.model->findNode("mesh");sk.model->nodes[size_t(owner)].weights[0]=.4f;
        AnimClip face;face.name="Expression";face.duration=1;
        AnimChannel channel;channel.node=owner;channel.path=AnimChannel::Weights;channel.comps=2;
        channel.times={0,1};channel.values={0,0,1,.5f};face.channels.push_back(channel);sk.model->clips.push_back(face);
        bytes=exportGlb(*sk.model);
        loaded=loadModel("face.glb",[&](const std::string&,std::string& s){s=bytes;return true;});
        check(loaded && loaded->meshes[0].morphTargetNames==morphMesh.morphTargetNames,"facial semantic names roundtrip");
        check(loaded->meshes[0].primitives[0].morphTargets==2 &&
              std::abs(loaded->meshes[0].primitives[0].morphDeltas[0]-.025f)<1e-6f,"facial deltas roundtrip");
        check(std::abs(loaded->nodes[size_t(owner)].weights[0]-.4f)<1e-6f,"node morph weight roundtrip");
        check(loaded->clips.back().channels[0].path==AnimChannel::Weights &&
              loaded->clips.back().channels[0].values==channel.values,"morph animation roundtrip");
        auto graph = Json::parse(R"({"nodes":[{"id":"walk","kind":"clip","clip":"Walk"}],"output":"walk"})");
        doc.set("graph", graph);
        auto baked = bake(doc, Json::parse(R"({"clip":"Baked","duration":1,"fps":12})"));
        check(baked["channels"].size() == doc["nodes"].size() * 3, "graph baked all node transforms");
        auto angular = Json::parse(
            R"({"nodes":[{"id":"base","kind":"bind"},{"id":"rig","kind":"rig","input":"base","units":[{"op":"transform","bone":"body","rotation":[0,0,1]},{"op":"angularLimit","bone":"body","min":[0,0,-0.2],"max":[0,0,0.2]}]}],"output":"rig"})");
        auto anglePose = sample(*b.model, Json::parse("{\"graph\":" + angular.dump(-1) + "}"));
        check(std::abs(anglePose["nodes"][0]["rotation"][2].toDouble() - std::sin(.1)) < .001,
              "joint angular limits clamp rotation");
        auto generated = generateClip(
            doc,
            Json::parse(
                R"({"clip":"Turn","duration":2,"fps":12,"tracks":[{"node":"turret","wave":"spin","axis":[0,1,0],"amplitude":1,"frequency":0.5}]})"));
        check(generated["channels"][0]["times"].size() == 25, "procedural clip generation");
        auto automatic = autoWeights(skin, Json::parse(R"({"node":"mesh","skin":"skin"})"));
        check(automatic["nodes"][1]["weights"].size() == 36, "automatic editable vertex weights");
        build(automatic);
        auto duplicate = duplicateParts(doc, Json::parse(R"({"node":"left0","prefix":"copy."})"));
        check(duplicate["nodes"].size() == doc["nodes"].size() + 5, "duplicate preserves rigid subtree");
        build(duplicate);
        namespace fs = std::filesystem;
        auto root = fs::temp_directory_path() / "aiverse-modeling-test";
        fs::remove_all(root);
        fs::create_directories(root);
        editor::Workspace ws;
        ws.project.dir = root.string();
        auto call = [&](const char *op, Json p) {
            auto r = ws.call(op, p);
            if (r.has("error"))
                throw std::runtime_error(r.getStr("error"));
            return r;
        };
        auto p = Json::parse(R"({"name":"robot","preset":"robot"})");
        auto state = call("modeling_create", p);
        check(state.getInt("revision") == 1, "initial revision");
        p.set("expectedRevision", Json::number(int64_t(1)));
        p.set("commands", commands);
        state = call("modeling_edit", p);
        check(state.getInt("revision") == 2, "revision increments");
        check(ws.call("modeling_edit", p).has("error"), "stale edits rejected");
        p.set("expectedRevision", Json::number(int64_t(2)));
        state = call("modeling_undo", p);
        check(state.getInt("revision") == 3, "undo increases revision");
        p.set("expectedRevision", Json::number(int64_t(3)));
        state = call("modeling_redo", p);
        check(state.getInt("revision") == 4, "redo increases revision");
        p.set("expectedRevision", Json::number(int64_t(4)));
        call("modeling_export", p);
        check(fs::file_size(root / "models/robot.glb") > 100, "export persisted");
        p.set("name", Json::string("../outside"));
        check(ws.call("modeling_create", p).has("error"), "path traversal rejected");
        p.set("name", Json::string("robot"));
        p.set("expectedRevision", Json::number(int64_t(4)));
        p.set("commands", Json::parse(R"([{"op":"put","collection":"nodes","id":"body","value":{"parent":"body"}}])"));
        check(ws.call("modeling_edit", p).has("error"), "invalid transaction rejected");
        check(call("modeling_get", p).getInt("revision") == 4, "failed transaction retains revision");
        p.set("async", Json::fromBool(true));
        auto job = call("modeling_build", p);
        auto jp = Json::object();
        jp.set("jobId", job["jobId"]);
        Json status;
        do {
            status = call("modeling_job_status", jp);
        } while (status.getBool("running"));
        check(status["result"].getBool("ok"), "background build result");
        p.set("target", Json::string("robot_lod"));
        p.set("cell", Json::number(.08));
        auto lod = call("modeling_lod", p);
        check(lod["document"]["nodes"].size() == doc["nodes"].size(), "LOD preserves node names");
        auto published = call("modeling_graph_publish", p);
        check(published["graph"].getStr("model") == "models/robot.glb", "publish uses existing animation asset API");
        auto nativeGraph = call("animation_graph_get", p);
        check(nativeGraph.has("graph") && !nativeGraph.has("document"), "native graph API is not shadowed");
        auto imported = call("modeling_graph_import", p);
        check(imported.getInt("revision") == 5 && imported["document"]["graph"].isObject(),
              "graph roundtrip into model source");
        // Stage M5: live packet for livepatch_propose and Lua model scripts through MCP.
        auto live = Json::object();
        live.set("name", Json::string("robot"));
        live.set("target", Json::string("model:robot"));
        auto packet = call("modeling_live_packet", live);
        check(packet.getStr("kind") == "Model" && packet.getStr("target") == "model:robot" &&
                  packet.getStr("payload_base64").rfind("TFBNREwxC", 0) == 0 && packet.getInt("revision") == 5,
              "live packet is an LPMDL1 frame of the saved revision");
        live.set("target", Json::string("robot"));
        check(ws.call("modeling_live_packet", live).has("error"), "live packet needs a model: target");
        auto script = Json::object();
        script.set("source", Json::string("for i=0,parameter('n',3)-1 do node{id='c'..i,translation={i,0,0},"
                                          "geometry={kind='box',size={0.5,0.5,0.5}}} end print('ok')"));
        auto scripted = call("modeling_script", script);
        check(scripted["document"]["nodes"].size() == 3 && scripted["log"][0].str() == "ok", "script returns document");
        script.set("name", Json::string("crates"));
        check(call("modeling_script", script).getInt("revision") == 1, "script creates a model source");
        script.set("parameters", Json::parse(R"({"n":5})"));
        check(ws.call("modeling_script", script).has("error"), "existing model needs expectedRevision");
        script.set("expectedRevision", Json::number(int64_t(1)));
        auto saved = call("modeling_script", script);
        check(saved.getInt("revision") == 2 && saved["document"]["nodes"].size() == 5, "script saves next revision");
        // Stage M6: pick and gizmo through MCP on the scripted crates (c0..c4 along X; c2 is in the view centre).
        auto pick = Json::object();
        pick.set("name", Json::string("crates"));
        pick.set("yaw", Json::number(int64_t(0)));
        pick.set("pitch", Json::number(int64_t(0)));
        auto hit = call("modeling_pick", pick);
        check(hit.getBool("hit") && hit.getStr("node") == "c2" && hit.getInt("revision") == 2, "pick centre crate");
        pick.set("expectedRevision", Json::number(int64_t(2)));
        pick.set("node", Json::string("c0"));
        pick.set("mode", Json::string("translate"));
        pick.set("dy", Json::number(-0.1, 3));
        auto moved = call("modeling_gizmo", pick);
        check(moved.getInt("revision") == 3 && moved["document"]["nodes"][0]["translation"][1].toDouble() > 0.1,
              "gizmo saves the moved node");
        check(ws.call("modeling_gizmo", pick).has("error"), "gizmo needs the current revision");
        // Stage M7: describe reports bounds and flags the crates' bottom below y = 0.
        auto describe = Json::object();
        describe.set("name", Json::string("crates"));
        auto described = call("modeling_describe", describe);
        check(described["parts"].size() == 5 && described.getInt("revision") == 3 &&
                  described["warnings"].dump(-1).find("y = ") != std::string::npos,
              "describe lists parts and the ground warning");
        // Stage M9: curve sampling through MCP.
        auto curve = Json::parse(R"({"dimensions":2,"curve":{"type":"rect","size":[2,1],"radius":0.2,"samples":4}})");
        auto sampled = call("modeling_curve", curve);
        check(sampled.getInt("count") == 20 && sampled["closed"].boolean() && sampled["length"].toDouble() > 5.6 &&
                  sampled["length"].toDouble() < 5.7,
              "modeling_curve samples a rounded rect");
        check(ws.call("modeling_curve", Json::parse(R"({"dimensions":4,"curve":[[0,0],[1,1]]})")).has("error"), "modeling_curve checks dimensions");
        // Stage M8: colliders and fracture through MCP.
        auto collide = Json::object();
        collide.set("name", Json::string("crates"));
        collide.set("motion", Json::string("static"));
        auto colliders = call("modeling_collision", collide);
        check(colliders["shapes"].size() == 5 && colliders["bodies"].size() == 5 &&
                  colliders["bodies"][0].getStr("id") == "crates.c0",
              "collision bodies per crate");
        auto fracture = Json::object();
        fracture.set("name", Json::string("crates"));
        fracture.set("expectedRevision", Json::number(int64_t(3)));
        fracture.set("node", Json::string("c4"));
        fracture.set("pieces", Json::number(int64_t(5)));
        auto fractured = call("modeling_fracture", fracture);
        check(fractured.getInt("revision") == 4 && fractured["pieces"].size() >= 2 && fractured["bonds"].size() >= 1,
              "fracture saves pieces and bonds");
        // 4.1.0 texture baking through MCP: preview without saving, then save the bake key as the next revision.
        auto bake = Json::object();
        bake.set("name", Json::string("crates"));
        bake.set("node", Json::string("c0"));
        bake.set("bake", Json::parse(R"({"resolution":32,"maps":["normal","occlusion"],"aoSamples":8,"wear":"oldMetal"})"));
        bake.set("thumbnail", Json::number(int64_t(16)));
        auto bakedMaps = call("modeling_texture_bake", bake);
        check(bakedMaps.getInt("revision") == 4 && bakedMaps["textureBakes"].size() == 1 &&
                  bakedMaps["textureBakes"][0]["targets"][0]["images"].size() == 3 &&
                  bakedMaps["textureBakes"][0]["targets"][0]["images"][0].getStr("thumbnail").rfind("data:image/png;base64,", 0) == 0,
              "texture bake preview with thumbnails");
        bake.set("save", Json::fromBool(true));
        check(ws.call("modeling_texture_bake", bake).has("error"), "saving a bake needs the current revision");
        bake.set("expectedRevision", Json::number(int64_t(4)));
        auto savedBake = call("modeling_texture_bake", bake);
        check(savedBake.getInt("revision") == 5 && savedBake["document"]["nodes"][0]["bake"]["resolution"].integer(0) == 32,
              "texture bake saved as the next revision");
        // Stage M10: snapping, placement and mirrored copies through MCP (crates c1..c3 of size 0.5 at x = 1..3).
        auto snap = Json::parse(R"({"name":"crates","point":[1.24,0.27,0.26],"radius":0.1,"targets":["vertex","face"]})");
        auto snapped = call("modeling_snap", snap);
        check(snapped.getStr("kind") == "vertex" && snapped.getStr("node") == "c1" && snapped["position"][1].toDouble() == 0.25 &&
                  snapped.getInt("revision") == 5,
              "modeling_snap snaps to a crate corner");
        auto place = Json::parse(R"({"name":"crates","node":"c3","onto":"c2","origin":[2,5,0],"direction":[0,-1,0]})");
        check(ws.call("modeling_place", place).has("error"), "modeling_place needs the current revision");
        place.set("expectedRevision", Json::number(int64_t(5)));
        auto placed = call("modeling_place", place);
        Json c3;
        for (auto &n : placed["document"]["nodes"].items())
            if (n.getStr("id") == "c3") c3 = n;
        check(placed.getInt("revision") == 6 && c3["translation"][0].toDouble() == 2 && c3["translation"][1].toDouble() == 0.25,
              "modeling_place stacks c3 on c2");
        auto mirror = Json::parse(R"({"name":"crates","node":"c1","newId":"c1m","axis":"x","expectedRevision":6})");
        auto mirrored = call("modeling_mirror", mirror);
        check(mirrored.getInt("revision") == 7 && mirrored["document"]["nodes"].dump(-1).find("\"c1m\"") != std::string::npos,
              "modeling_mirror adds the mirrored copy");
        // Joints through MCP: add a hinge at a world pivot, pose it (saved), a clip, physics scene and range sweep.
        auto chest = Json::parse(R"({"name":"chest","document":{"version":1,"parameters":{},"materials":[{"id":"default"}],"clips":[],"skins":[],)"
                                 R"("graph":null,"nodes":[{"id":"base","translation":[0,0.25,0],"geometry":{"kind":"box","size":[1,0.5,0.6]}},)"
                                 R"({"id":"lid","parent":"base","translation":[0,0.275,0],"geometry":{"kind":"box","size":[1,0.05,0.6]}}]}})");
        check(call("modeling_create", chest).getInt("revision") == 1, "chest created");
        auto hinged = call("modeling_joint_set", Json::parse(R"({"name":"chest","expectedRevision":1,"node":"lid",)"
                                                             R"("joint":{"type":"hinge","axisWorld":[-1,0,0],"pivotWorld":[0,0.5,-0.3],"limits":[0,110]}})"));
        check(hinged.getInt("revision") == 2, "modeling_joint_set saves the hinge");
        auto joints = call("modeling_joints", Json::parse(R"({"name":"chest"})"));
        check(joints["joints"].size() == 1 && std::abs(joints["joints"][0]["pivot"][1].toDouble() - 0.25) < 1e-5 &&
                  std::abs(joints["joints"][0]["pivot"][2].toDouble() + 0.3) < 1e-5,
              "world pivot converted into the parent's space");
        auto preview = call("modeling_joint_pose", Json::parse(R"({"name":"chest","values":{"lid":200}})"));
        check(std::abs(preview["joints"][0]["value"].toDouble() - 110) < 1e-4 && !preview.has("document"), "unsaved pose clamps");
        auto posedSave = call("modeling_joint_pose", Json::parse(R"({"name":"chest","expectedRevision":2,"save":true,"values":{"lid":45}})"));
        check(posedSave.getInt("revision") == 3, "saved pose is a revision");
        auto clipped = call("modeling_joint_clip", Json::parse(R"({"name":"chest","expectedRevision":3,"clip":"Open","keys":{"lid":[[0,0],[1,90]]}})"));
        check(clipped.getInt("revision") == 4 && clipped["document"]["clips"][0]["channels"][0]["path"].str() == "joint", "joint clip saved");
        auto phys = call("modeling_joint_physics", Json::parse(R"({"name":"chest"})"));
        check(phys["bodies"].size() == 2 && phys["joints"][0]["b"].str() == "chest.lid", "physics scene from joints");
        auto sweep = call("modeling_joint_sweep", Json::parse(R"({"name":"chest","node":"lid","from":-30,"to":110,"samples":15})"));
        check(std::abs(sweep["freeRange"][0].toDouble()) < 1e-4 && sweep.has("hitBelow"), "sweep finds the closing stop");
        check(ws.call("modeling_joint_set", Json::parse(R"({"name":"chest","expectedRevision":1,"node":"lid","joint":null})")).has("error"),
              "joint edit needs the current revision");
        // Generators through MCP: catalogue, seeded variants with sizes, generate + save as versioned model source.
        check(call("modeling_generators", Json::object())["kinds"].size() == 7, "generator catalogue");
        auto variants = call("modeling_variants", Json::parse(R"({"kind":"rock","seed":3,"count":3,"parameters":{"resolution":16}})"));
        check(variants["variants"].size() == 3 && variants["variants"][1]["summary"]["triangles"].integer() > 0 &&
                  variants["variants"][0]["seed"].integer() == 3 && !variants["variants"][0].has("document"),
              "variants report seeds and sizes");
        auto yard = call("modeling_generate", Json::parse(R"({"kind":"fence","seed":2,"path":[[0,0],[4,0],[4,3]],"name":"yard"})"));
        check(yard.getInt("revision") == 1 && yard["summary"]["size"][2].toDouble() > 2.9, "generate saves a new model along the path");
        rejects([&] { call("modeling_generate", Json::parse(R"({"kind":"fence","seed":3,"name":"yard"})")); }, "replacing needs expectedRevision");
        auto regenerated = call("modeling_generate", Json::parse(R"({"kind":"fence","seed":3,"name":"yard","expectedRevision":1})"));
        check(regenerated.getInt("revision") == 2, "generate replaces through a revision");
        rejects([&] { call("modeling_generate", Json::parse(R"({"kind":"castle"})")); }, "unknown generator");
        // Sculpting through MCP: a preview stroke is one revision; undo removes it; stale revisions are refused.
        auto ball = Json::parse(R"({"name":"ball","document":{"version":1,"parameters":{},"materials":[{"id":"default"}],"clips":[],"skins":[],)"
                                R"("graph":null,"nodes":[{"id":"ball","geometry":{"kind":"sphere","radius":1,"segments":48,"rings":32}}]}})");
        check(call("modeling_create", ball).getInt("revision") == 1, "sculpt model created");
        auto stroke = Json::parse(R"({"name":"ball","expectedRevision":1,"brush":"pull","yaw":0,"pitch":0,"radiusView":0.15,)"
                                  R"("strength":1,"symmetry":"x","points":[[0.45,0.5,1],[0.5,0.5,0.8],[0.55,0.5,1]]})");
        auto sculpted = call("modeling_sculpt", stroke);
        check(sculpted.getInt("revision") == 2 && sculpted.getStr("node") == "ball" && sculpted.getInt("used") == 3 &&
                  sculpted["document"]["nodes"][0]["geometry"]["modifiers"][0]["strokes"].size() == 1,
              "modeling_sculpt saves the stroke as a revision");
        check(ws.call("modeling_sculpt", stroke).has("error"), "sculpt needs the current revision");
        auto local = Json::parse(R"({"name":"ball","expectedRevision":2,"node":"ball","stroke":{"brush":"smooth","radius":0.3,)"
                                 R"("points":[[0,0,1,0,0,1,1]]}})");
        check(call("modeling_sculpt", local)["document"]["nodes"][0]["geometry"]["modifiers"][0]["strokes"].size() == 2,
              "node-local stroke joins the sculpt modifier");
        auto miss = Json::parse(R"({"name":"ball","expectedRevision":3,"brush":"pull","yaw":0,"pitch":0,"points":[[0.01,0.01]]})");
        check(ws.call("modeling_sculpt", miss).has("error"), "a stroke that misses is refused");
        auto undo = Json::parse(R"({"name":"ball","expectedRevision":3})");
        check(call("modeling_undo", undo)["document"]["nodes"][0]["geometry"]["modifiers"][0]["strokes"].size() == 1,
              "undo removes the last stroke");
        auto list = ws.toolList().dump(-1);
        check(list.find("modeling_snap") != std::string::npos && list.find("modeling_place") != std::string::npos &&
                  list.find("modeling_mirror") != std::string::npos && list.find("modeling_joint_sweep") != std::string::npos,
              "M10 and joint tools are listed");
        check(list.find("modeling_preview") != std::string::npos && list.find("animation_bake") != std::string::npos &&
                  list.find("modeling_texture_bake") != std::string::npos &&
                  list.find("modeling_variants") != std::string::npos,
              "headless MCP discovery");
        fs::remove_all(root);
        std::cout << checks << " modeling checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
