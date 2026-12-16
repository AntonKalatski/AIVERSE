#pragma once

#include "apps/studio-native/StudioRuntimeInspect.h"
#include "apps/studio-native/StudioSession.h"
#include "engine/xr/XrTools.h"
#include "tests/TestCheck.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

inline void studioXrContract() {
    using namespace aiverse;
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("studio-xr-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    AIVERSE_TEST_CHECK(fs::create_directory(root));
    auto write = [&](const char* name, const std::string& data) {
        std::ofstream out(root/name, std::ios::binary);
        out << data;
        AIVERSE_TEST_CHECK(out.good());
    };
    write("game.json", R"({"name":"XR","module":"game","rules":"rules.json","maps":[{"file":"floor.json"}]})");
    write("rules.json", R"({"types":{"unit":{"health":{"max":100}}}})");
    editor::MapDoc map;
    map.reset(16, 16);
    AIVERSE_TEST_CHECK(map.save((root/"floor.json").string(), nullptr));

    xr::ArRecorder recorder;
    xr::ArFrame frame;
    frame.tracking = xr::ArTracking::Limited;
    recorder.add(frame);
    frame.time = 1;
    frame.tracking = xr::ArTracking::Tracking;
    xr::ArPlaneState floor;
    floor.id = 7;
    floor.pose = {{0, -1, 0}, {0, 0, 0, 1}, true};
    floor.extentX = floor.extentZ = 3;
    frame.planes.push_back(floor);
    recorder.add(frame);
    write("recording.json", recorder.json());

    {
        studio::StudioSession session(".", root.string());
        auto& ws = session.workspace();
        auto dispatch = [&](const char* method, Json params) {
            Json request = Json::object();
            request.set("id", Json::number(int64_t(1)));
            request.set("method", Json::string(method));
            request.set("params", std::move(params));
            return session.dispatch(request);
        };
        const auto panel = dispatch("studio.ops", Json::parse(R"({"panel":"xr"})"));
        const auto& ops = panel["result"]["ops"];
        AIVERSE_TEST_CHECK(ops.size() == 3);
        for (const auto& op : ops.items()) AIVERSE_TEST_CHECK(op.getBool("readOnly"));
        const auto revision = ws.map.revision;
        const auto undo = ws.map.undoDepth();
        auto call = [&](const char* name, const char* json) {
            Json q = Json::object();
            q.set("op", Json::string(name));
            q.set("params", Json::parse(json));
            q.set("expectedProject", Json::string(ws.project.dir));
            auto reply = dispatch("studio.op", std::move(q));
            AIVERSE_TEST_CHECK(!reply.has("error") && !reply["result"].getBool("changed", true));
            return reply["result"]["result"];
        };
        AIVERSE_TEST_CHECK(call("xr_bindings", "{}")["asset"]["contexts"].size() == 3);
        AIVERSE_TEST_CHECK(call("xr_ar_recording_info", R"({"path":"recording.json"})").getInt("frames") == 2);
        const auto hit = call("xr_ar_recording_hit", R"({"path":"recording.json","time":1,"origin":[0,0,0],"direction":[0,-1,0]})");
        AIVERSE_TEST_CHECK(hit["hits"].size() == 1 && hit["hits"][0].getInt("plane") == 7);
        AIVERSE_TEST_CHECK(ws.map.revision == revision && ws.map.undoDepth() == undo);

        Simulation live({1,20,0}, std::make_unique<game::GameCore>());
        live.setup(ws.project.rulesJson, map.toJson());
        auto& world = live.world();
        const auto entity = world.create();
        const auto ref = std::to_string(editor::worldRef(entity));
        studio::StudioRuntimeInspect inspector;
        auto inspect = [&] { return inspector.inspect(&live, "xr", "xr", ref); };
        AIVERSE_TEST_CHECK(!inspect()["components"].has("XrRig"));
        xr::XrRig rig;
        rig.turnMode = xr::XrTurnMode::Smooth;
        world.add<xr::XrRig>(entity, rig);
        world.add<xr::XrTeleporter>(entity);
        xr::XrGrabbable grab;
        grab.allowRemote = true;
        world.add<xr::XrGrabbable>(entity, grab);
        xr::XrHeld held;
        held.hands = 3;
        world.add<xr::XrHeld>(entity, held);
        xr::XrWorldPanel ui;
        ui.document = "ui/menu.rml";
        world.add<xr::XrWorldPanel>(entity, ui);
        world.add<xr::ArAttached>(entity, xr::ArAttached{9007199254740993ULL, {0, 0.5f, -2}, 0.25f});
        const auto row = inspect();
        const auto& components = row["components"];
        AIVERSE_TEST_CHECK(components["XrRig"].getStr("turnMode") == "smooth");
        AIVERSE_TEST_CHECK(components["XrTeleporter"]["maxDistance"].isNumber());
        AIVERSE_TEST_CHECK(components["XrGrabbable"].getBool("allowRemote"));
        AIVERSE_TEST_CHECK(components["XrHeld"].getStr("hands") == "both hands");
        AIVERSE_TEST_CHECK(components["XrWorldPanel"].getStr("document") == "ui/menu.rml");
        const auto& attachment = components["ArAttached"];
        AIVERSE_TEST_CHECK(attachment.getStr("anchor") == "9007199254740993");
        AIVERSE_TEST_CHECK(attachment["offset"][1].toDouble() == 0.5);
        AIVERSE_TEST_CHECK(attachment["yawOffsetTurns"].toDouble() == 0.25);
        world.remove<xr::ArAttached>(entity);
        AIVERSE_TEST_CHECK(!inspect()["components"].has("ArAttached"));
        world.remove<xr::XrHeld>(entity);
        AIVERSE_TEST_CHECK(!inspect()["components"].has("XrHeld"));
    }
    std::error_code ignored;
    fs::remove_all(root, ignored);
    std::cout << "Studio XR: 3 read-only operations, unchanged map history and 6 live component readers passed\n";
}
