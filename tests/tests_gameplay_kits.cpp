// aiverse_tests part 7: directly controlled heroes, progression, encounters, map rules, client kit, skill
// objects, driving, arsenal, commerce, career, BW AI, traffic, city, water, city server, rules
// split, colliders, UI plugins.on, game.start, graphics, tight atlases (registered last).
#define AIVERSE_TEST_PART 7
#include "UnitTests.h"
#include "../engine/data/JsonCompose.h"
#include "../engine/roads/RoadNet.h"
#include "engine/pack/PackWriter.h"
#include "engine/audio/Audio.h"
#include "engine/atlas/AtlasFormat.h"
#include "tools/atlas/AtlasBuild.h"
#include "engine/render/Animation.h"
#include "engine/atlas/TextureLibrary.h"
#include "engine/fx/ParticleSystem.h"
#include "engine/fx/GameFx.h"
#include "engine/render/Model.h"
#include "engine/gfx/Gfx.h"
#include "engine/services/Store.h"
#include "engine/platform/Platform.h"
#include "engine/view/game/GameView.h"
#include "engine/game/gen/MapGen.h"
#include "apps/editor/core/Workspace.h"
#include "engine/game/Script.h"
#include "engine/game/ScriptInternal.h"
#include "engine/view/game/GameViewScript.h"
#include "apps/editor/core/NativeBuild.h"
using namespace aiverse::render;   // as from this point of the former single tests.cpp
#include "UnitTestsFiles.h"
#include "UnitTestsAudio.h"
#include "UnitTestsAtlas.h"
#include "UnitTestsModels.h"
#include "UnitTestsFx.h"
#include "UnitTestsRaid.h"
#include "UnitTestsMech.h"

#include "tests_direct_control.inc"   // directly controlled heroes (agent-topdown-control)
#include "tests_progression.inc"   // in-match progression on real units (agent-df-progression-glue)
#include "tests_encounters.inc"   // boss encounters (agent-df-encounters-glue)
#include "tests_maprules.inc"   // per-map overrides of rules blocks (agent-df-engine-sim)
#include "tests_clientkit.inc"   // Spine, gamepads, client services, audio chance, gameplay time scale
#include "tests_skillobjects.inc"   // agent-bw-skills: skill objects

// agent-bw-data: Bunker Wars armories — the bonus is a table by the number owned (1.5, 1.75, 1.9, 2), not mul^n
TEST(bw_player_mods_by_count_table) {
    const char* rules = R"({"victory": "noEntities",
      "types": {
        "soldier": {"move": {"speed": 2, "radius": 0.15}, "health": {"max": 1}, "entersGarrison": true},
        "bunker": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 20, "unit": "soldier", "interval": 3}},
        "armory": {"structure": {"footprint": [2, 2]}, "invulnerable": true, "garrison": {"max": 0, "unit": "soldier"},
                   "playerMods": {"max": 4, "mods": [{"type": "soldier", "stat": "damage", "byCount": [1.5, 1.75, 1.9, 2]},
                                                     {"type": "bunker", "stat": "defense", "mul": 1.25}]}}
      }})";
    auto sim = makeSimJson(rules, flatMap(40, 16, R"(,"entities":[{"type":"bunker","owner":1,"pos":[3,8]},{"type":"bunker","owner":2,"pos":[36,8]}])"));
    auto& m = mod(*sim);
    Entity s = spawnAt(*sim, "soldier", 1, 6, 4);
    Entity b = findType(*sim, "bunker", 1);
    const double want[] = {1.0, 1.5, 1.75, 1.9, 2.0, 2.0};   // the fifth armory adds nothing
    for (int n = 0; n <= 5; ++n) {
        if (n > 0) spawnAt(*sim, "armory", 1, 4 + 4 * n, 13);
        run(*sim, 0.1);
        CHECK(std::fabs(m.stat(*sim, s, game::Stat::Damage).toDouble() - want[n]) < 1e-4);
    }
    // entries without byCount keep mul^n (capped by max): 1.25^4
    CHECK(std::fabs(m.stat(*sim, b, game::Stat::Defense).toDouble() - 2.44140625) < 1e-3);
}
#include "tests_driving.inc"   // vehicles the hero drives (agent-gta2)
#include "tests_arsenal.inc"   // the hero's weapons, ammo, crates and money (agent-gta2)
#include "tests_commerce.inc"  // premises, businesses, the bank (agent-gta2)
#include "tests_career.inc"    // career ladders and perks (agent-gta2)


// Static batching (engine/render/ModelMerge): parts that share a material become one primitive in
// model space; mirrored nodes keep front faces; animated models and kept nodes are left alone.
#include "engine/render/ModelMerge.h"
TEST(model_merge_static_primitives) {
    using namespace aiverse::render;
    auto make = [] {
        Model m;
        m.materials.resize(2);m.materials[0].name = "paint";m.materials[1].name = "glass";
        // one triangle mesh with two primitives (paint, glass), drawn by three nodes
        for (int k = 0; k < 2; ++k) for (int i = 0; i < 3; ++i) { ModelVertex v; v.pos = {float(i == 1), float(k), float(i == 2)}; v.nrm = {0, 1, 0}; m.vertices.push_back(v); }
        m.indices = {0, 1, 2, 3, 4, 5};
        MeshDef mesh; Primitive a; a.firstIndex = 0; a.indexCount = 3; a.material = 0; Primitive b; b.firstIndex = 3; b.indexCount = 3; b.material = 1;
        mesh.primitives = {a, b}; m.meshes.push_back(mesh);
        Node root; root.name = "root"; m.nodes.push_back(root);
        for (int n = 0; n < 3; ++n) { Node node; node.name = "part" + std::to_string(n); node.parent = 0; node.mesh = 0; node.t = {float(n) * 2, 0, 0}; m.nodes.push_back(node); }
        m.nodes[3].s = {-1, 1, 1};   // mirrored copy
        m.finalize();
        return m;
    };
    Model m = make();
    const auto r = mergeStaticPrimitives(m);
    CHECK(r.merged && r.primitivesBefore == 6 && r.primitivesAfter == 2);
    int drawn = 0; for (const auto& n : m.nodes) if (n.mesh >= 0) drawn += int(m.meshes[size_t(n.mesh)].primitives.size());
    CHECK(drawn == 2 && m.vertices.size() == 18 && m.indices.size() == 18);
    // the third paint triangle comes from the mirrored node at x = 4: its winding is flipped back
    const auto& paint = m.meshes[size_t(m.nodes.back().mesh)].primitives[0];
    CHECK(paint.material == 0 && paint.indexCount == 9);
    auto faceUp = [&](uint32_t first) {
        const float3 a = m.vertices[m.indices[first]].pos, b = m.vertices[m.indices[first + 1]].pos, c = m.vertices[m.indices[first + 2]].pos;
        return cross(b - a, c - a).y;
    };
    CHECK(faceUp(paint.firstIndex) * faceUp(paint.firstIndex + 6) > 0);
    CHECK(std::abs(m.boundsMax.x - 4) < 1e-5f && std::abs(m.boundsMin.x - 0) < 1e-5f);
    // both materials are opaque casters: one shadow batch covers both merged primitives
    const auto& mergedMesh = m.meshes[size_t(m.nodes.back().mesh)];
    CHECK(r.shadowBatched == 2 && mergedMesh.shadowBatch.indexCount == 18 && mergedMesh.primitives[0].shadowBatched && mergedMesh.primitives[1].shadowBatched);
    Model masked = make();masked.materials[1].alpha = AlphaMode::Mask;
    const auto rm = mergeStaticPrimitives(masked);
    CHECK(rm.merged && rm.shadowBatched == 0 && masked.meshes[size_t(masked.nodes.back().mesh)].shadowBatch.indexCount == 0);
    Model keep = make();ModelMergeOptions o;o.keepNodes = {"part1"};
    const auto rk = mergeStaticPrimitives(keep, o);
    CHECK(rk.merged && rk.primitivesAfter == 4 && keep.nodes[2].mesh >= 0);
    Model animated = make();animated.clips.resize(1);
    CHECK(!mergeStaticPrimitives(animated).merged && animated.vertices.size() == 6);
    Model big = make();ModelMergeOptions small;small.maxExtent = 1;
    CHECK(!mergeStaticPrimitives(big, small).merged);
}
#include "tests_traffic.inc"   // city traffic: AI cars, signals, pedestrians (agent-traffic)
#include "tests_city.inc"      // city planner (agent-gta2)
#include "tests_water.inc"     // water from splines: shores, baking (docs/water.md)
#include "tests_city_net.inc"  // the city server (agent-gta2)
#include "tests_rules_split.inc"   // rules.json include / extends (engine/data/JsonCompose.h)
#include "tests_colliders.inc"     // static colliders: type "collider" (engine/game/Colliders.h)

// ---------------------------------------------------------------- UI Lua plugins.on (apps/client/ClientServices.cpp)
#include "apps/client/ClientServices.h"
namespace {
struct ChirpPlugin : plugins::NativePlugin {
    void call(const std::string& method, const std::string& args, plugins::Reply r) override {
        if (method == "chirp") plugins::emit("chirp", "sang", args);
        r.ok("{}");
    }
};
} // namespace
TEST(ui_lua_plugins_on_gets_one_plugins_events) {
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    auto alive = std::make_shared<bool>(true);
    std::vector<std::string> any;   // game.on('plugin') keeps working beside it
    client::ClientServices svc;
    svc.attach(L, alive, [&](const char* name, const Json& e) { if (std::string(name) == "plugin") any.push_back(e.getStr("plugin") + ":" + e.getStr("event")); });
    plugins::registerPlugin("chirp", std::make_shared<ChirpPlugin>());
    auto run = [&](const char* code) {
        const bool ok = luaL_dostring(L, code) == LUA_OK;
        if (!ok) { std::printf("    lua: %s\n", lua_tostring(L, -1)); lua_pop(L, 1); }
        return ok;
    };
    CHECK(run(R"(got = {}
        h = function(ev, data, name) got[#got + 1] = ev .. ":" .. tostring(data.n) .. ":" .. name end
        plugins.on("chirp", h)
        plugins.on("chirp", function(ev) got[#got + 1] = "second " .. ev end)
        plugins.on("other", function() got[#got + 1] = "wrong plugin" end))"));
    plugins::call("chirp", "chirp", R"({"n":3})", {});
    plugins::pump();
    plugins::pump();
    auto got = [&] {
        std::string s;
        lua_getglobal(L, "got");
        for (lua_Integer i = 1; i <= lua_Integer(lua_rawlen(L, -1)); ++i) { lua_rawgeti(L, -1, i); s += std::string(lua_tostring(L, -1)) + ";"; lua_pop(L, 1); }
        lua_pop(L, 1);
        return s;
    };
    CHECK(got() == "sang:3:chirp;second sang;");
    CHECK(any.size() == 1 && any[0] == "chirp:sang");
    // off(name, fn) removes that handler, off(name) all of them
    CHECK(run(R"(got = {} plugins.off("chirp", h))"));
    plugins::call("chirp", "chirp", R"({"n":4})", {});
    plugins::pump(); plugins::pump();
    CHECK(got() == "second sang;");
    CHECK(run(R"(got = {} plugins.off("chirp"))"));
    plugins::call("chirp", "chirp", R"({"n":5})", {});
    plugins::pump(); plugins::pump();
    const std::string rest = got();
    if (!rest.empty() || any.size() != 3) std::printf("    after off: '%s', %zu plugin events\n", rest.c_str(), any.size());
    CHECK(rest.empty() && any.size() == 3);
    CHECK(!run(R"(plugins.on("chirp", 5))"));   // a handler must be a function
    plugins::unregisterPlugin("chirp");
    svc.detach();
    *alive = false;
    lua_close(L);
}

// ---------------------------------------------------------------- game.start {players, deck} (apps/client/StartPlayers.h)
#include "apps/client/StartPlayers.h"
TEST(game_start_players_merge_per_seat_data_into_the_map) {
    const Json map0 = Json::parse(R"({"players": [{"name": "A", "team": 1}, {"name": "B", "team": 2}]})");
    Json m = map0;
    // array by slot (Lua {{...}, {...}}), deck shorthand for the local player
    CHECK(client::mergeStartPlayers(m, Json::parse(R"([{"deck": {"units": ["a", "b"]}}, {"color": 3}])"), 1, Json()).empty());
    CHECK(m["players"][size_t(0)]["deck"]["units"].size() == 2 && m["players"][size_t(0)].getStr("name") == "A");
    CHECK(m["players"][size_t(1)].getInt("color") == 3 && m["players"][size_t(1)].getInt("team") == 2);
    m = map0;
    CHECK(client::mergeStartPlayers(m, Json::parse(R"({"2": {"deck": {"tech": 4}}})"), 1, Json::parse(R"({"tech": 1})")).empty());
    CHECK(m["players"][size_t(1)]["deck"].getInt("tech") == 4 && m["players"][size_t(0)]["deck"].getInt("tech") == 1);
    // nothing given: the map stays as it is; bad slots / shapes stop the start
    m = map0;
    CHECK(client::mergeStartPlayers(m, Json(), 1, Json()).empty() && m == map0);
    CHECK(!client::mergeStartPlayers(m, Json::parse(R"({"3": {"deck": {}}})"), 1, Json()).empty());
    CHECK(!client::mergeStartPlayers(m, Json::parse(R"({"x": {"deck": {}}})"), 1, Json()).empty());
    CHECK(!client::mergeStartPlayers(m, Json::parse(R"([5])"), 1, Json()).empty());
    CHECK(!client::mergeStartPlayers(m, Json(), 4, Json::parse(R"({"tech": 1})")).empty());
    // the merged map still sets up a simulation (per-player keys the module reads, e.g. players[i].deck)
    Json valley = Json::parseFile(kSkirmish + "/maps/valley.json");
    CHECK(client::mergeStartPlayers(valley, Json(), 1, Json::parse(R"({"units": []})")).empty());
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    bool ok = true;
    try { sim.setup(Json::parseFile(kSkirmish + "/rules.json"), valley); } catch (const std::exception& e) { ok = false; std::printf("    %s\n", e.what()); }
    CHECK(ok);
}

// View scripts read game.data as the simulation scripts hold it now (not the world copy, written only before
// checksums / snapshots / saves), for any unit: a neutral prop the simulation marks every tick.
TEST(view_scripts_read_live_game_data_of_neutral_props) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("scripts", Json::parse(R"(["scripts/s.lua"])"));
    rules.set("viewScripts", Json::parse(R"(["scripts/view/v.lua"])"));
    rules.set("$scriptSources", Json::parse(R"J({
        "scripts/s.lua": "on('tick', function(t) for _, h in ipairs(game.units{owner = 0, type = 'footman'}) do local d = game.data(h); d.mark = t; d.kind = 'prop' end end)",
        "scripts/view/v.lua": "view.on_frame(function(dt) for _, h in ipairs(game.units{owner = 0, type = 'footman'}) do local d = game.data(h); view.notice(tostring(d.kind) .. ':' .. tostring(d.mark) .. ':' .. tostring(game.has_data(h, 'kind')) .. ':' .. #game.units{has = 'mark'}) end end)"})J"));
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    const int t = mod(sim).rules().findType("footman");
    mod(sim).spawn(sim, uint16_t(t), 0, {Real::fromInt(12), Real{}, Real::fromInt(12)});   // a neutral prop
    game::ViewScripts vs;
    CHECK(vs.load(sim, rules, map, 1));
    vs.attach(sim);
    for (int i = 0; i < 5; ++i) sim.step();
    const uint32_t tick = sim.tick();
    vs.update(sim, 0.016f);
    auto req = vs.takeRequests();
    std::string seen;
    for (auto& r : req) if (r.kind == game::ViewRequest::Notice) seen = r.text;
    CHECK(seen.rfind("prop:", 0) == 0 && seen.find(":true:1") != std::string::npos);
    CHECK(seen == "prop:" + std::to_string(tick - 1) + ":true:1" || seen == "prop:" + std::to_string(tick) + ":true:1");
    for (auto& e : vs.log()) if (e.error) std::printf("  view log: %s\n", e.text.c_str());
    for (auto& e : mod(sim).scripts()->log()) if (e.error) std::printf("  script log: %s\n", e.text.c_str());
    // reading from the view changes nothing in the simulation (the world copy is still written lazily)
    Simulation ref(SimConfig{}, std::make_unique<game::GameCore>());
    ref.setup(rules, map);
    mod(ref).spawn(ref, uint16_t(t), 0, {Real::fromInt(12), Real{}, Real::fromInt(12)});
    for (int i = 0; i < 5; ++i) ref.step();
    CHECK(ref.checksum() == sim.checksum());
}
#include "tests_atlas_tight.inc"   // atlas meshes, tight packing, framed sheets (atlas agent)

// ---------------------------------------------------------------- game.json "graphics" (RHI backend, docs/vulkan.md)
#include "engine/platform/GraphicsSettings.h"
TEST(graphics_setting_from_game_json_and_command_line) {
    using platform::AppConfig;
    AppConfig all;
    platform::applyGraphicsSettings(all, Json::string("vulkan"), "linux");
    CHECK(all.graphics == "vulkan");
    AppConfig per;
    platform::applyGraphicsSettings(per, Json::parse(R"({"windows": "vulkan", "android": "gl"})"), "android");
    CHECK(per.graphics == "gl");
    AppConfig other;   // a platform without an entry keeps the default
    platform::applyGraphicsSettings(other, Json::parse(R"({"windows": "vulkan"})"), "linux");
    CHECK(other.graphics.empty());
    AppConfig args;   // --gfx came first and wins
    args.graphics = "gl";
    platform::applyGraphicsSettings(args, Json::string("vulkan"), "linux");
    CHECK(args.graphics == "gl");
    AppConfig bad;
    platform::applyGraphicsSettings(bad, Json::string("directx"), "windows");
    CHECK(bad.graphics.empty());
    CHECK(platform::graphicsSettingsProblems(Json()).empty());
    CHECK(platform::graphicsSettingsProblems(Json::parse(R"({"windows": "vulkan", "linux": "metal"})")).size() == 1);
    CHECK(platform::graphicsSettingsProblems(Json::string("gl")).empty());
    // Web (docs/webgpu.md W5): "webgpu" / "webgl2" per platform; the URL ?gfx= wins; default per build.
    CHECK(platform::graphicsSettingsProblems(Json::parse(R"({"web": "webgpu", "windows": "vulkan"})")).empty());
    AppConfig web;
    platform::applyGraphicsSettings(web, Json::parse(R"({"web": "webgl2"})"), "web");
    CHECK(web.graphics == "webgl2");
    CHECK(!platform::wantWebGPU(web, ""));
    CHECK(platform::wantWebGPU(web, "webgpu"));
    web.graphics = "webgpu";
    CHECK(platform::wantWebGPU(web, ""));
    CHECK(!platform::wantWebGPU(web, "webgl2"));
    CHECK(platform::wantWebGPU(AppConfig{}, "") == platform::kWebGPUByDefault);
    // Device policy of the auto choice (docs/webgpu.md "Device policy"): Adreno 6xx and older start on WebGL2.
    CHECK(!platform::webGPUAutoPrefersWebGL2("qualcomm", "adreno-6xx", "").empty());
    CHECK(!platform::webGPUAutoPrefersWebGL2("", "", "Adreno (TM) 610").empty());
    CHECK(!platform::webGPUAutoPrefersWebGL2("Qualcomm", "", "").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("qualcomm", "adreno-7xx", "").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("", "", "Adreno (TM) 830").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("qualcomm", "", "Adreno X1-85").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("apple", "metal-3", "").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("arm", "valhall", "Mali-G57").empty());
    CHECK(platform::webGPUAutoPrefersWebGL2("google", "swiftshader", "").empty());
    CHECK(platform::webGPUAskedExplicitly(AppConfig{}, "webgpu"));
    CHECK(!platform::webGPUAskedExplicitly(AppConfig{}, ""));
    CHECK(platform::webGPUAskedExplicitly(web, ""));          // game.json "webgpu"
    CHECK(!platform::webGPUAskedExplicitly(web, "webgl2"));
    AppConfig desktop;   // web names on a desktop keep GL
    platform::applyGraphicsSettings(desktop, Json::string("webgpu"), "linux");
    CHECK(!platform::wantVulkan(desktop));
}

#ifdef AIVERSE_TESTS_EDITOR_CORE   // dropForeignCMakeCache is in the editor core
TEST(native_build_drops_cache_of_another_engine_folder) {
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    const fs::path bd = fs::temp_directory_path() / "aiverse_native_cache_test";
    fs::remove_all(bd);
    fs::create_directories(bd / "CMakeFiles");
    const std::string eng = AIVERSE_SOURCE_DIR;
    auto write = [&](const std::string& home) {
        std::ofstream(bd / "CMakeCache.txt") << "CMAKE_CACHEFILE_DIR:INTERNAL=" << bd.string() << "\nCMAKE_HOME_DIRECTORY:INTERNAL=" << home << "\n";
    };
    write(eng);
    CHECK(!dropForeignCMakeCache(bd.string(), eng));                 // same engine: kept
    CHECK(fs::exists(bd / "CMakeCache.txt"));
    write("/Users/someone/Projects/RTSEngine");
    std::string old;
    CHECK(dropForeignCMakeCache(bd.string(), eng, &old));             // renamed engine folder: dropped
    CHECK(old == "/Users/someone/Projects/RTSEngine");
    CHECK(!fs::exists(bd / "CMakeCache.txt") && !fs::exists(bd / "CMakeFiles"));
    CHECK(!dropForeignCMakeCache(bd.string(), eng));                 // nothing left to drop
    fs::remove_all(bd);
}
#endif   // AIVERSE_TESTS_EDITOR_CORE

#include "engine/view/ProjectilePresentation.h"
TEST(projectile_presentation_segment_origin_and_shared_sample) {
    using namespace aiverse;
    view::ProjectilePresentation a, b;
    const view::FlightSegment emission{1, view::FlightOrigin::Emission, {0,0,0}};
    a.begin(emission, {0,2,0}); b.begin(emission, {0,2,0});
    a.evaluate({1,0,0}, {1,0,0}, .1f);
    a.evaluate({2,0,0}, {1,0,0}, .2f);
    b.evaluate({2,0,0}, {1,0,0}, .2f);
    CHECK(render::length(a.sample().position-b.sample().position)<1e-6f);
    for(auto origin : {view::FlightOrigin::Split, view::FlightOrigin::Ricochet}) {
        a.begin({2,origin,{4,1,0}}, {0,2,0});
        a.evaluate({5,1,0}, {1,0,0}, .01f);
        CHECK(render::length(a.sample().position-render::float3{5,1,0})<1e-6f);
    }
    a.finish({6,1,0});
    a.evaluate({99,0,0}, {1,0,0}, 5.f);
    CHECK(a.sample().terminal);
    CHECK(render::length(a.sample().position-render::float3{6,1,0})<1e-6f);
    a.begin(emission,{0,2,0});
    a.evaluateStraight({10,0,0},{10,1,0});
    CHECK(render::length(a.sample().position-render::float3{10,1,0})<1e-6f);
    CHECK(!a.sample().terminal);
}

TEST(projectile_origin_versioned_archive) {
    using namespace aiverse;
    projectile::State state;
    state.origin = projectile::FlightOrigin::Ricochet;
    state.enabled = true;
    state.age = Real::fromRatio(1,2);
    for(uint32_t version : {12u,13u}) {
        std::string bytes;
        Archive out(&bytes); out.formatVersion=version; out(state);
        CHECK(out.ok());
        projectile::State restored;
        Archive in(bytes); in.formatVersion=version; in(restored);
        CHECK(in.ok() && in.remaining()==0);
        CHECK(restored.age==state.age);
        CHECK(restored.origin==(version==13 ? projectile::FlightOrigin::Ricochet : projectile::FlightOrigin::Unknown));
    }
    std::string corrupt;
    Archive out(&corrupt); out.formatVersion=13; out(state);
    corrupt.back()=char(255);
    projectile::State restored;
    Archive in(corrupt); in.formatVersion=13; in(restored);
    CHECK(!in.ok());
}

TEST(projectile_shared_branch_provenance) {
    using namespace aiverse;
    projectile::ProjectileFlight flight;
    flight.enabled=true;
    projectile::ProjectileModifier modifier;
    modifier.kind=projectile::ProjectileModKind::Split;
    modifier.count=2;
    modifier.timed=true;
    flight.modifiers.push_back(modifier);
    projectile::State parent;
    Real speed=1_fx;
    projectile::initialize(parent,speed,flight,{1_fx,Real{},Real{}});
    int children=0;
    projectile::split(parent,speed,flight,0,{Real{},1_fx,Real{}},[&](projectile::Branch child) {
        ++children;
        CHECK(child.state.origin==projectile::FlightOrigin::Split);
    });
    CHECK(children==2);
    CHECK(parent.origin==projectile::FlightOrigin::Emission);
    flight.modifiers[0].kind=projectile::ProjectileModKind::Ricochet;
    projectile::initialize(parent,speed,flight,{1_fx,Real{},Real{}});
    auto child=projectile::contact(parent,speed,flight,[](size_t){},[](Real)->std::optional<projectile::Target> {
        return projectile::Target{Entity{1,1},{Real{},Real{},1_fx}};
    });
    CHECK(child.has_value());
    if(child)CHECK(child->state.origin==projectile::FlightOrigin::Ricochet);
    CHECK(parent.origin==projectile::FlightOrigin::Emission);
}

TEST(fx_finish_consumes_last_motion_once) {
    fx::ParticleSystem ps;
    ps.setQuality(fx::FxQuality::High);
    ps.init(nullptr);
    int id=ps.define("finish-path",fxParse(R"({"emitters":[{"perMeter":10,"loop":true,"life":1,"speed":0}]})"));
    auto h=ps.play(id,{0,0,0});
    ps.finish(h,{1,0,0});
    ps.finish(h,{9,0,0}); // repeated finish and late moves cannot change the endpoint
    ps.move(h,{8,0,0});
    ps.update(.01f);
    std::vector<fx::FxParticleInfo> particles;
    ps.snapshot(particles);
    CHECK(particles.size()==10);
    CHECK(std::any_of(particles.begin(),particles.end(),[](const auto& p){return aiverse::render::length(p.pos-aiverse::render::float3{1,0,0})<1e-5f;}));
    CHECK(!ps.playing(h));
    const auto count=particles.size();
    ps.update(.01f);ps.snapshot(particles);
    CHECK(particles.size()==count);
    ps.kill(h);
    ps.finish(h,{99,0,0}); // stale handle is safe
}

TEST(fx_motion_finished_without_rendered_entity) {
    auto sim=makeSimJson(R"({"types":{"unit":{}}})",flatMap(12,12,""));
    fx::ParticleSystem ps; ps.setQuality(fx::FxQuality::High); CHECK(ps.init(nullptr));
    CHECK(ps.define("terminal-trail",fxParse(R"({"emitters":[{"perMeter":10,"loop":true,"life":1,"speed":0}]})"))>=0);
    game::GameFx bridge;
    CHECK(bridge.init(ps,mod(*sim).rules(),Json::parse(R"({"events":{"trail":"terminal-trail"}})")));
    sim->addSystem("test.motion.finished",[](Simulation& s){
        auto event=SimEvent::motionFinished(Entity{9000,1},{1_fx,Real{},Real{}});
        event.motion=std::make_shared<const MotionPathPresentation>(MotionPathPresentation{{},false});
        s.emit(event);
    });
    bridge.attach(*sim,0); sim->step();
    bridge.update(*sim,nullptr); ps.update(.01f);
    std::vector<fx::FxParticleInfo> particles; ps.snapshot(particles);
    CHECK(particles.size()==10);
    CHECK(std::any_of(particles.begin(),particles.end(),[](const auto& p){return aiverse::render::length(p.pos-aiverse::render::float3{1,0,0})<1e-5f;}));
    bridge.update(*sim,nullptr);ps.update(.01f);ps.snapshot(particles);
    CHECK(particles.size()==10);
}

#include "engine/mechanics/AttackTiming.h"
TEST(attack_phase_fractional_time_is_conserved) {
    using namespace aiverse;
    using namespace lib::mechanics;
    AttackTimingState state;
    beginAttackWindup(state,Entity{1,1},Real::fromRatio(3,100));
    const Real tick=Real::fromRatio(5,100);
    auto step=consumeAttackPhase(state,tick);
    CHECK(step.complete);
    CHECK(step.unused==tick-Real::fromRatio(3,100));
    Real cooldown=Real::fromRatio(1,100);
    commitAttackRelease(state,Real::fromRatio(15,1000));
    auto rest=consumeAttackRest(state,cooldown,step.unused);
    CHECK(rest.recoveryCompleted && state.phase==WeaponAttackPhase::Idle);
    CHECK(rest.available==step.unused-Real::fromRatio(15,1000));
    CHECK(cooldown==Real{});
    beginAttackWindup(state,Entity{1,1},Real::fromRatio(3,100));
    step=consumeAttackPhase(state,rest.available);
    CHECK(!step.complete && step.unused==Real{});
    CHECK(state.remaining==Real::fromRatio(3,100)-rest.available);
}

TEST(precise_windup_cooldown_preserves_authored_period) {
    using namespace aiverse;
    auto map=Json::parse(flatMap(12,12,""));
    map.set("entities",Json::parse(R"([{"type":"shooter","owner":1,"pos":[2,2]},{"type":"target","owner":2,"pos":[4,2]}])"));
    auto sim=makeSimJson(R"({"types":{"shooter":{"weapons":[{"range":8,"damage":1,"cooldown":0.02,"windup":0.3,"preciseCooldown":true}]},"target":{"health":{"max":100000}}}})",map.dump());
    Entity shooter,target;
    sim->world().each<game::Unit>([&](Entity e,const auto&){if(sim->world().has<game::Combat>(e))shooter=e;else target=e;});
    CHECK(shooter.valid()&&target.valid());
    if(!shooter.valid()||!target.valid())return;
    auto& combat=sim->world().get<game::Combat>(shooter);combat.target=target;combat.autoTarget=false;
    int releases=0;
    for(int tick=0;tick<200;++tick){sim->step();for(const auto& event:sim->events())if(event.a==shooter&&event.type==game::kEvAttackReleased)++releases;}
    const auto elapsed=sim->dt()*200;
    const auto period=Real::fromRatio(3,10)+Real::fromRatio(2,100);
    CHECK(releases==int(((elapsed-Real::fromRatio(3,10))/period).floorInt())+1);
    const auto saved=sim->serialize(); CHECK(!saved.empty());
    for(int i=0;i<30;++i)sim->step();
    const auto expected=sim->checksum();
    std::string error;
    CHECK(sim->deserialize(saved,&error));
    for(int i=0;i<30;++i)sim->step();
    CHECK(sim->checksum()==expected);

}

TEST(precise_windup_subtick_recovery_and_cancellation) {
    using namespace aiverse;
    using namespace lib::mechanics;
    auto map=Json::parse(flatMap(12,12,""));
    map.set("entities",Json::parse(R"([{"type":"shooter","owner":1,"pos":[2,2]},{"type":"target","owner":2,"pos":[4,2]}])"));
    auto make=[&](const char* weapon) {
        return makeSimJson(std::string(R"({"types":{"shooter":{"weapons":[)")+weapon+R"(]},"target":{"health":{"max":100000}}}})",map.dump());
    };
    auto entities=[](Simulation& sim) {
        std::pair<Entity,Entity> pair;
        sim.world().each<game::Unit>([&](Entity e,const auto&){if(sim.world().has<game::Combat>(e))pair.first=e;else pair.second=e;});
        return pair;
    };
    auto count=[](Simulation& sim,Entity shooter,uint16_t kind) {
        return std::count_if(sim.events().begin(),sim.events().end(),[&](const auto& e){return e.a==shooter&&e.type==kind;});
    };
    // Recovery and cooldown overlap; their maximum, not sum, sets the period.
    auto sim=make(R"({"range":8,"damage":1,"cooldown":0.005,"windup":0.005,"backswing":0.01,"preciseCooldown":true})");
    auto [shooter,target]=entities(*sim);
    auto& combat=sim->world().get<game::Combat>(shooter);combat.target=target;combat.autoTarget=false;
    const Real windup=Real::fromRatio(5,1000), rest=Real::fromRatio(1,100);
    int releases=0;
    for(int tick=1;tick<=20;++tick) {
        sim->step();
        const int thisTick=int(count(*sim,shooter,game::kEvAttackReleased));
        if(tick==1)CHECK(thisTick>1);
        releases+=thisTick;
        const auto elapsed=sim->dt()*tick;
        CHECK(releases==int(((elapsed-windup)/(windup+rest)).floorInt())+1);
    }
    // An out-of-range tick cancels the current windup, with no release or
    // stored time credit; reacquiring the target requires a full fresh windup.
    sim=make(R"({"range":3,"damage":1,"cooldown":0.02,"windup":0.3,"preciseCooldown":true})");
    std::tie(shooter,target)=entities(*sim);
    auto& c=sim->world().get<game::Combat>(shooter);c.target=target;c.autoTarget=false;
    sim->step();
    CHECK(c.attackTiming[0].phase==WeaponAttackPhase::Windup);
    CHECK(count(*sim,shooter,game::kEvAttackReleased)==0);
    auto& position=sim->world().get<Transform>(target).pos;
    const auto original=position;position.x=Real::fromInt(10);
    sim->step();
    CHECK(c.attackTiming[0].phase==WeaponAttackPhase::Idle);
    CHECK(count(*sim,shooter,game::kEvAttackCancelled)==1);
    CHECK(count(*sim,shooter,game::kEvAttackReleased)==0);
    for(int i=0;i<10;++i)sim->step();
    position=original;c.target=target;
    Real elapsed{};bool released=false;
    for(int i=0;i<20&&!released;++i) {
        sim->step();elapsed+=sim->dt();
        released=count(*sim,shooter,game::kEvAttackReleased)>0;
        CHECK(released==(elapsed+realFromDouble(1e-9)>=Real::fromRatio(3,10))); // float: 0.05*6 rounds below 0.3
    }
    CHECK(released);
}

#include "engine/view/MapProjection.h"
#include <limits>
TEST(map_projection_crop_roundtrip_and_frame) {
    using namespace aiverse;
    view::MapProjection projection;
    CHECK(projection.set(10,20,30,60));
    const auto point=projection.point(.25f,.75f);
    const auto uv=projection.uv(point.x,point.z);
    CHECK(std::abs(uv.x-.25f)<1e-6f&&std::abs(uv.y-.75f)<1e-6f);
    CHECK(!projection.intersects(2,30,1));
    CHECK(!projection.set(20,20,10,30));
    CHECK(!projection.set(-3.0e38f,0,3.0e38f,1));
    CHECK(!projection.set(0,0,std::numeric_limits<float>::infinity(),1));
    CHECK(projection.left==10&&projection.bottom==60);
    view::MapProjection grid; CHECK(grid.set(0,0,24,40));
    CHECK(projection.clipTo(grid));
    CHECK(projection.left==10&&projection.right==24&&projection.bottom==40);
    const render::float3 quad[4]={{10,0,20},{20,0,20},{24,0,40},{8,0,40}};
    const auto rectangle=view::MapProjection::rectangularFrame(quad);
    CHECK(rectangle[0].x==8&&rectangle[1].x==24&&rectangle[2].z==40);
}

#include "engine/view/game/PlanarMinimap.h"
// The game HUD and the Studio overlay preview share one minimap raster: authored
// bounds crop it, invalid scene types are skipped and view.minimap=false hides a type.
TEST(planar_minimap_shared_bounds_and_scene_guards) {
    using namespace aiverse;
    game::MapGrid grid; grid.init(40,20);
    for (auto& f : grid.flags) f = game::kCellGround;
    auto layout=game::minimap::resolveLayout(Json::parse(R"({"minimap":{"bounds":[10,0,30,20],"cameraFrame":"rectangle"}})"),Json::object(),40,20);
    CHECK(layout.bounds.left==10&&layout.bounds.right==30&&layout.rectangle);
    // The map value wins over game.json; bounds outside the grid are clipped.
    layout=game::minimap::resolveLayout(Json::object(),Json::parse(R"({"minimap":{"bounds":[-5,0,20,50]}})"),40,20);
    CHECK(layout.bounds.left==0&&layout.bounds.right==20&&layout.bounds.bottom==20&&!layout.rectangle);
    bool rejected=false;
    try { (void)game::minimap::resolveLayout(Json::parse(R"({"minimap":{"bounds":[50,0,60,10]}})"),Json::object(),40,20); }
    catch (const std::runtime_error&) { rejected=true; }
    CHECK(rejected);
    rejected=false;
    try { (void)game::minimap::resolveLayout(Json::object(),Json::object(),0,0); } catch (const std::runtime_error&) { rejected=true; }
    CHECK(rejected);
    const auto raster=game::minimap::build(grid,layout,{},0,0);
    CHECK(raster.width==raster.height&&raster.width>0&&raster.base.size()==size_t(raster.width)*size_t(raster.height));
    game::Rules rules=game::loadRules(Json::parse(R"({"types":{"hidden":{"view":{"minimap":false}},"shown":{}}})"));
    game::GameScene scene;
    game::SceneObject bad; bad.type=uint16_t(rules.types.size()+5); bad.pos={5,0,5}; bad.visible=true;
    game::SceneObject hidden; hidden.type=uint16_t(rules.findType("hidden")); hidden.owner=1; hidden.pos={5,0,5}; hidden.visible=true;
    scene.objects={bad,hidden};
    std::vector<uint32_t> pixels;
    game::minimap::rasterize(raster,grid,rules,scene,nullptr,nullptr,nullptr,pixels);
    CHECK(pixels==raster.base);
    game::SceneObject shown=hidden; shown.type=uint16_t(rules.findType("shown")); shown.pos={5,0,5};
    scene.objects={shown};
    game::minimap::rasterize(raster,grid,rules,scene,nullptr,nullptr,nullptr,pixels);
    CHECK(pixels!=raster.base);
}

#include "engine/view/PortraitOptions.h"
TEST(portrait_options_inheritance_and_background) {
    using namespace aiverse;
    const auto defaults=Json::parse(R"({"model":"models/portrait.glb","zoom":2,"background":[0.1,0.2,0.3]})");
    const render::float4 player{.8f,.1f,.2f,1};
    auto look=view::PortraitOptions::resolve(Json::parse(R"({"background":"player","focusHeight":0.7})"),defaults,player);
    CHECK(look.model=="models/portrait.glb" && look.zoom==2);
    CHECK(look.background.x==player.x && look.background.y==player.y);
    CHECK(std::abs(look.focusHeight-.7f)<1e-6f);
    look=view::PortraitOptions::resolve(Json::parse(R"({"model":"","zoom":99,"background":[1,"bad",0]})"),defaults,player);
    CHECK(look.model.empty() && look.zoom==8);
    CHECK(std::abs(look.background.x-.1f)<1e-6f && look.background.w==1);
    look=view::PortraitOptions::resolve(Json::parse(R"({"background":[0,0,0,0.5]})"),Json{},player);
    CHECK(look.background.w==.5f);
}

TEST(model_material_additive_policy) {
    using namespace aiverse::render;
    auto mode=AlphaMode::Opaque;
    CHECK(parseMaterialBlend("additive",mode));
    CHECK(alphaBlended(mode) && materialBlendMode(mode)==aiverse::gfx::BlendMode::Additive);
    CHECK(parseMaterialBlend("additive-unweighted",mode));
    CHECK(alphaBlended(mode) && materialBlendMode(mode)==aiverse::gfx::BlendMode::AdditiveUnweighted);
    CHECK(!parseMaterialBlend("invalid",mode));
    CHECK(mode==AlphaMode::AdditiveUnweighted);
    CHECK(!alphaBlended(AlphaMode::Mask) && !alphaBlended(AlphaMode::Opaque));
}

TEST(particle_blend_space_roundtrip_and_trail_override) {
    auto effect=fxParse(R"({"emitters":[{"burst":1,"blendSpace":"display","trail":{"blendSpace":"linear"}}]})");
    CHECK(effect.emitters[0].blendSpace==fx::FxBlendSpace::Display);
    CHECK(effect.emitters[0].trail.blendSpace==fx::FxBlendSpace::Linear);
    auto roundtrip=fxParse(fx::effectToJson(effect).dump().c_str());
    CHECK(roundtrip.emitters[0].blendSpace==effect.emitters[0].blendSpace);
    CHECK(roundtrip.emitters[0].trail==effect.emitters[0].trail);
    CHECK(!fx::effectToJson(effect)["emitters"][size_t(0)]["trail"].has("time"));
    effect=fxParse(R"({"emitters":[{"burst":1,"blendSpace":"display","trail":{"time":0.5,"blendSpace":"linear"}}]})");
    roundtrip=fxParse(fx::effectToJson(effect).dump().c_str());
    CHECK(roundtrip.emitters[0].trail==effect.emitters[0].trail);
    effect=fxParse(R"({"emitters":[{"burst":1,"blendSpace":"display","trail":{}}]})");
    CHECK(effect.emitters[0].trail.blendSpace==fx::FxBlendSpace::Display);
}

TEST(models_mdl_preserves_additive_layers) {
    using namespace mdxtest;
    using namespace aiverse::render;
    std::string text=kMdl;
    const std::string layer="Layer { FilterMode Transparent, TwoSided, static TextureID 0, }";
    const auto at=text.find(layer);CHECK(at!=std::string::npos);if(at==std::string::npos)return;
    text.replace(at,layer.size(),layer+"\n Layer { FilterMode AddAlpha, static TextureID 0, static Alpha 0.5, }");
    auto model=loadModel("units/guy/guy.mdl",modeltest::mapReader({{"units/guy/guy.mdl",text},{"units/Textures/Guy.blp",paletted2x2()}}),nullptr);
    bool found=false;
    for(const auto& mesh:model->meshes)for(size_t i=1;i<mesh.primitives.size();++i) {
        const auto& overlay=mesh.primitives[i];const auto& base=mesh.primitives[i-1];
        const auto& material=model->materials[size_t(overlay.material)];
        if(material.alpha!=AlphaMode::Additive)continue;
        found=true;
        CHECK(overlay.firstIndex==base.firstIndex && overlay.indexCount==base.indexCount);
        CHECK(overlay.firstVertex==base.firstVertex && overlay.vertexCount==base.vertexCount);
        CHECK(std::abs(material.baseColor.w-.5f)<1e-6f && !material.castShadow);
    }
    CHECK(found);
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/MaterialOps.h"
TEST(materials_additive_authoring_validation) {
    for (const char* mode : {"opaque", "mask", "blend", "alpha", "additive", "additive-unweighted"}) {
        Json material = Json::object();
        material.set("alpha", Json::string(mode));
        CHECK(editor::checkMaterial(material).empty());
    }
    CHECK(!editor::checkMaterial(Json::parse(R"({"alpha":"unsupported"})")).empty());
    CHECK(!editor::checkMaterial(Json::parse(R"({"alpha":1})")).empty());
}
#endif
