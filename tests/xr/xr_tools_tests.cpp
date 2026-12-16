// AIVERSE XR stage X10b: tool helpers behind the xr_* MCP ops — recording summary, hit test on a recording at a
// time, reference bindings JSON that InputFlow reads back.
#include "engine/xr/XrTools.h"
#include "engine/platform/InputFlow.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
#define CHECK(x) do { if (!(x)) { std::cerr << "XR tools failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }

int main() {
    ax::ArRecorder rec;
    ax::ArFrame f;
    f.tracking = ax::ArTracking::Limited;
    rec.add(f);
    f.time = 1; f.tracking = ax::ArTracking::Tracking;
    ax::ArPlaneState floor; floor.id = 4; floor.pose = {{0, -1.0f, -1.0f}, {0, 0, 0, 1}, true}; floor.extentX = 2; floor.extentZ = 3;
    f.planes = {floor};
    rec.add(f);
    f.time = 3;
    ax::ArPlaneState wall; wall.id = 5; wall.kind = ax::ArPlaneKind::Vertical; wall.pose = {{0, 0, -4}, {0.70710678f, 0, 0, 0.70710678f}, true};
    wall.extentX = 1; wall.extentZ = 1;
    f.planes.push_back(wall);
    f.light.valid = true;
    rec.add(f);
    const std::string text = rec.json();
    auto reversed = aiverse::Json::parse(text);
    auto& frames = reversed.member("frames").itemsMut();
    std::reverse(frames.begin(), frames.end());
    CHECK(ax::arRecordingInfo(reversed.dump()) == ax::arRecordingInfo(text));

    const auto info = ax::arRecordingInfo(text);
    CHECK(info.getInt("frames") == 3 && near(info["seconds"].toDouble(), 3) && near(info["trackedSeconds"].toDouble(), 2));
    CHECK(info["light"].boolean() && info["planes"].size() == 2 && info["planes"][0]["kind"].str() == "floor" && near(info["planes"][0]["maxArea"].toDouble(), 6));
    CHECK(info["summary"].str() == "3 frames, 2 planes (1 floor, 1 wall, 0 ceiling)");
    bool threw = false;
    try { ax::arRecordingInfo("{\"format\":\"x\"}"); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);

    auto hit = ax::arRecordingHit(text, 1.5, {0, 0, 0}, {0, -1, -1});  // 45° down: floor at z = −1
    CHECK(hit["hits"].size() == 1 && hit["hits"][0].getInt("plane") == 4 && near(hit["hits"][0]["point"][2].toDouble(), -1));
    hit = ax::arRecordingHit(text, 0.5, {0, 0, 0}, {0, -1, -1});      // before the floor was found
    CHECK(hit["hits"].size() == 0 && hit["summary"].str() == "no plane hit");
    hit = ax::arRecordingHit(text, 10, {0, 0, 0}, {0, 0, -2});        // wall, direction normalised
    CHECK(hit["hits"].size() == 1 && hit["hits"][0]["kind"].str() == "wall" && near(hit["hits"][0]["distance"].toDouble(), 4));
    threw = false;
    try { ax::arRecordingHit(text, 1, {0, 0, 0}, {0, 0, 0}); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);

    const auto bindings = ax::xrReferenceBindings();
    std::string err;
    aiverse::platform::enhanced_config::Asset asset;
    CHECK(aiverse::platform::enhanced_config::readAsset(bindings, asset, &err));
    CHECK(asset.contexts.size() == 3 && asset.actions.size() == aiverse::platform::enhanced_presets::xrReference().actions.size());
    ei::InputFlow input;
    CHECK(aiverse::platform::enhanced_config::installAsset(input, asset, &err) && input.isContextActive("XR.Locomotion"));
    // ---- Inspector rows: every listed field is present with the right kind ----
    {
        auto kindOk = [](const aiverse::Json& v, const std::string& kind) {
            if (kind == "number" || kind == "integer") return v.isNumber();
            if (kind == "boolean") return v.boolean(true) == v.boolean(false);  // a real bool ignores the default
            if (kind == "text") return v.isString();
            if (kind == "vec3") return v.isArray() && v.size() == 3;
            return false;
        };
        auto check = [&](const std::string& id, const aiverse::Json& row) {
            const auto& fields = ax::xrInspectorFields(id);
            CHECK(!fields.empty());
            for (const auto& f : fields) CHECK(row.has(f.id) && kindOk(row[f.id], f.kind));
        };
        ax::XrRig rig; rig.turnMode = ax::XrTurnMode::Smooth;
        check("XrRig", ax::xrInspect(rig));
        CHECK(ax::xrInspect(rig)["turnMode"].str() == "smooth" && std::abs(ax::xrInspect(rig)["moveSpeed"].toDouble() - 2.0) < 1e-3);
        ax::XrGrabbable g; g.allowRemote = true;
        check("XrGrabbable", ax::xrInspect(g));
        CHECK(ax::xrInspect(g)["allowRemote"].boolean());
        ax::XrHeld h; h.hands = 3;
        check("XrHeld", ax::xrInspect(h));
        CHECK(ax::xrInspect(h)["hands"].str() == "both hands");
        check("XrTeleporter", ax::xrInspect(ax::XrTeleporter{}));
        ax::XrWorldPanel p; p.document = "ui/menu.rml";
        check("XrWorldPanel", ax::xrInspect(p));
        CHECK(ax::xrInspect(p)["document"].str() == "ui/menu.rml" && ax::xrInspect(p)["pixelWidth"].toDouble() == 1200);
        const auto attached = ax::xrInspect(ax::ArAttached{9007199254740993ULL, {0.5f, -2, 1}, -0.25f});
        check("ArAttached", attached);
        CHECK(attached.getStr("anchor") == "9007199254740993");
        CHECK(near(attached["offset"][0].toDouble(), 0.5) && near(attached["offset"][1].toDouble(), -2));
        CHECK(near(attached["yawOffsetTurns"].toDouble(), -0.25));
        CHECK(ax::xrInspectorFields("Transform").empty());
    }
    std::cout << "XR tools: recording info, recording hit test, reference bindings, inspector rows passed\n";
    return 0;
}
