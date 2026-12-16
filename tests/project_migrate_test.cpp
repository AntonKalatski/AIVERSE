// build/project-migrate-5 and build/api-version-policy: project migration steps, dry run, apply, idempotence and
// the shared API version (tools/migrate/ProjectMigrate.h, engine/core/ApiVersion.h, docs/api-versioning.md).
#include "engine/data/ProjectKeys.h"
#include "engine/core/ApiVersion.h"
#include "engine/data/Json.h"
#include "tools/migrate/ProjectMigrate.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace aiverse;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
static void put(const fs::path& p, const std::string& t) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << t;
}

int main() {
    // ---- API version
    static_assert(kApiVersion == kApiVersionMajor * 100 + kApiVersionMinor);
    CHECK(kApiVersionMajor == 5 && std::string(kApiVersionString) == "5.0");
    CHECK(apiCompatible(5, 0) && !apiCompatible(4, 2) && !apiCompatible(6, 0) && !apiCompatible(5, kApiVersionMinor + 1));
    CHECK(migrate::currentProjectFormat() == kApiVersionMajor);

    // ---- single steps on text
    {
        std::string t = "// map\n{\n  \"name\": \"royale\",\n  // \"royale\": 1\n  \"royale\": {\"zone\": {\"royale\": 2}},\n  \"units\": []\n}\n";
        std::string err;
        CHECK(migrate::renameTopLevelKey(t, "royale", "lastStanding", &err) && err.empty());
        CHECK(t == "// map\n{\n  \"name\": \"royale\",\n  // \"royale\": 1\n  \"lastStanding\": {\"zone\": {\"royale\": 2}},\n  \"units\": []\n}\n");
        CHECK(Json::parse(t)["lastStanding"]["zone"].getInt("royale") == 2);
        CHECK(!migrate::renameTopLevelKey(t, "royale", "lastStanding", &err));   // nothing left at the top
        std::string both = R"({"royale": {}, "lastStanding": {}})";
        CHECK(!migrate::renameTopLevelKey(both, "royale", "lastStanding", &err) && err.find("both") != std::string::npos);
        std::string arr = R"([{"royale": 1}])";
        err.clear();
        CHECK(!migrate::renameTopLevelKey(arr, "royale", "lastStanding", &err) && err.empty());
    }
    {
        std::string c = "target_link_libraries(g PRIVATE aiverse_fps aiverse_fps_extra my_aiverse_fps)\n# aiverse_fps\n";
        CHECK(migrate::replaceIdentifier(c, "aiverse_fps", "aiverse_actor") == 2);
        CHECK(c == "target_link_libraries(g PRIVATE aiverse_actor aiverse_fps_extra my_aiverse_fps)\n# aiverse_actor\n");
    }

    // ---- a 4.x project: dry run, apply, idempotent
    const fs::path root = fs::temp_directory_path() / "aiverse_project_migrate_test";
    fs::remove_all(root);
    put(root / "game.json", R"({"name": "Old Game", "maps": ["maps/arena.json"]})");
    put(root / "Old Game.aiverse", "// project\n{\"format\": 1, \"name\": \"Old Game\", \"custom\": 7}\n");
    put(root / "maps/arena.json", "{\n  // last standing\n  \"royale\": {\"shrink\": 3},\n  \"size\": [64, 64]\n}\n");
    put(root / "maps/plain.json", R"({"size": [8, 8], "note": "royale"})");
    put(root / "rules.json", R"({"topDown": {"respawn": 3}})");
    put(root / "native/CMakeLists.txt", "aiverse_native_module(m SOURCES m.cpp LINK aiverse_fps)\n");
    put(root / "native/m.cpp", "uint32_t hooks() const override { return kHookSpeed | kHookDeath; }\n");
    put(root / "scripts/twin.lua", "function unit_speed (u, s) return s end\nfunction unit_speeds() end\n");
    put(root / "scripts/clean.lua", "function unit_speeds() end -- not a retired hook\n");
    put(root / "Builds/web/maps/arena.json", R"({"royale": {}})");   // build output: never touched
    const std::string nativeBefore = slurp(root / "native/m.cpp");
    const std::string luaBefore = slurp(root / "scripts/twin.lua");
    const std::string arenaBefore = slurp(root / "maps/arena.json");
    const std::string plainBefore = slurp(root / "maps/plain.json");

    CHECK(migrate::projectFormat(root) == 4);
    migrate::MigrationReport dry = migrate::migrateProject(root, true, "5.0.0");
    CHECK(dry.errors.empty() && dry.fromFormat == 4 && dry.toFormat == 5 && dry.dryRun && !dry.applied);
    CHECK(dry.changes.size() == 4);
    bool sawMap = false, sawCmake = false, sawProject = false;
    for (const auto& c : dry.changes) {
        sawMap |= c.step == "map-royale" && c.file == "maps/arena.json";
        sawCmake |= c.step == "native-target" && c.file == "native/CMakeLists.txt";
        sawProject |= c.step == "project-file" && c.file == "Old Game.aiverse";
    }
    CHECK(sawMap && sawCmake && sawProject);
    CHECK(dry.notices.size() == 2);   // 4.x saves and retired hooks
    CHECK(dry.notices[1].find("native/m.cpp, scripts/twin.lua") != std::string::npos &&
          dry.notices[1].find("clean.lua") == std::string::npos);
    CHECK(slurp(root / "maps/arena.json") == arenaBefore && migrate::projectFormat(root) == 4);   // dry run wrote nothing
    const auto reviewed = migrate::reviewProject(root, "5.0.0");
    CHECK(reviewed.report.toJson().dump() == dry.toJson().dump());
    CHECK(reviewed.edits.size() == 4);
    for (const auto& edit : reviewed.edits)
        CHECK(!edit.create && edit.before == slurp(edit.path) && edit.after != edit.before);
    std::error_code linkError;
    fs::create_symlink("arena.json", root / "maps/alias.json", linkError);
    if (!linkError) { // Windows may lack the symlink privilege.
        const auto linked = migrate::reviewProject(root, "5.0.0");
        CHECK(!linked.report.errors.empty() && linked.edits.empty());
        fs::remove(root / "maps/alias.json");
    }
    const Json dj = dry.toJson();
    CHECK(dj.getStr("apiVersion") == "5.0" && dj["changes"].size() == 4 && !dj.getBool("applied"));

    migrate::MigrationReport done = migrate::migrateProject(root / "game.json", false, "5.0.0");
    CHECK(done.errors.empty() && done.applied && done.changes.size() == 4);
    for (const auto& edit : reviewed.edits) CHECK(edit.after == slurp(edit.path));
    CHECK(slurp(root / "maps/arena.json") == "{\n  // last standing\n  \"lastStanding\": {\"shrink\": 3},\n  \"size\": [64, 64]\n}\n");
    CHECK(slurp(root / "maps/plain.json") == plainBefore);
    CHECK(slurp(root / "native/CMakeLists.txt") == "aiverse_native_module(m SOURCES m.cpp LINK aiverse_actor)\n");
    CHECK(slurp(root / "Builds/web/maps/arena.json") == R"({"royale": {}})");
    CHECK(slurp(root / "Old Game.aiverse").starts_with("// project\n"));
    const Json pf = Json::parseFile((root / "Old Game.aiverse").string());
    CHECK(pf.getInt("format") == 5 && pf.getStr("engine") == "5.0.0" && pf.getInt("custom") == 7 && pf.getStr("name") == "Old Game");
    CHECK(migrate::projectFormat(root) == 5);

    CHECK(slurp(root / "rules.json") == R"({"directControl": {"respawn": 3}})");
    CHECK(project_keys::control(Json::parse(R"({"topDown":{"heroes":["pilot"]}})")).has("heroes"));
    CHECK(project_keys::control(Json::parseFile((root / "rules.json").string())).getInt("respawn") == 3);
    CHECK(project_keys::actorMode(Json::parse(R"({"mode":"battleRoyale"})")) == "lastStanding");
    {
        bool rejected = false;
        try { (void)project_keys::control(Json::parse(R"({"topDown":null,"directControl":{}})")); }
        catch (const JsonError&) { rejected = true; }
        CHECK(rejected);
    }
    migrate::MigrationReport again = migrate::migrateProject(root, false, "5.0.0");
    CHECK(again.errors.empty() && again.fromFormat == 5 && again.changes.empty() && again.notices.size() == 1);   // hooks stay until ported

    CHECK(slurp(root / "native/m.cpp") == nativeBefore && slurp(root / "scripts/twin.lua") == luaBefore);
    CHECK(done.notices == dry.notices && !again.notices.empty() && again.notices.front() == dry.notices.back());
    put(root / "native/m.cpp", "uint32_t hooks() const override { return kNativeHookCommand | kHookScene; }\n");
    put(root / "scripts/twin.lua", "function unit_speeds() end\n");
    const auto ported = migrate::reviewProject(root, "5.0.0");
    CHECK(ported.report.errors.empty() && ported.report.notices.empty() && ported.edits.empty());

    // Per-map overrides and manifest camera settings. A mixed document
    // must block the whole plan, even when the old block is null.
    const std::string manifest = R"({"name":"Old Game","topDown":{"camera":{"pitch":45}}})";
    const auto patch = root / "maps/patch.json";
    put(root / "game.json", manifest);
    put(patch, R"({"rules":{"topDown":null,"directControl":{}}})");
    const auto blocked = migrate::migrateProject(root, false, "5.0.0");
    CHECK(!blocked.errors.empty() && !blocked.applied && slurp(root / "game.json") == manifest);
    put(patch, R"({"rules":{/* } */ "topDown":null},"custom":{"topDown":5},"text":"topDown"})");
    const auto controls = migrate::migrateProject(root, false, "5.0.0");
    CHECK(controls.errors.empty() && controls.applied && controls.changes.size()==2);
    CHECK(slurp(patch)==R"({"rules":{/* } */ "directControl":null},"custom":{"topDown":5},"text":"topDown"})");
    CHECK(slurp(root / "game.json")==R"({"name":"Old Game","directControl":{"camera":{"pitch":45}}})");
    CHECK(migrate::reviewProject(root,"5.0.0").edits.empty());

    // Custom filenames and split rules are governed by game.json. User
    // preferences with unrelated keys and map-level metadata stay intact.
    put(root / "game.json", R"({"rules":"config/base.json","maps":[{"file":"stages/one.json"}]})");
    put(root / "config/base.json", R"({"include":["extra.json"],"directControl":{}})");
    put(root / "config/extra.json", R"({"topDown":{"heroes":["pilot"]}})");
    put(root / "stages/one.json", R"({"topDown":true,"rules":{"topDown":null}})");
    put(root / "settings.json", R"({"topDown":true,"rules":{"topDown":false}})");
    CHECK(!migrate::migrateProject(root, false, "5.0.0").errors.empty());
    put(root / "config/base.json", R"({"include":["extra.json"]})");
    const auto split = migrate::migrateProject(root, false, "5.0.0");
    CHECK(split.errors.empty() && split.applied && split.changes.size() == 2);
    CHECK(slurp(root / "config/extra.json") == R"({"directControl":{"heroes":["pilot"]}})");
    CHECK(slurp(root / "stages/one.json") == R"({"topDown":true,"rules":{"directControl":null}})");
    CHECK(slurp(root / "settings.json") == R"({"topDown":true,"rules":{"topDown":false}})");

    // ---- conflicts block every write; newer projects and non-projects are refused
    put(root / "maps/both.json", R"({"royale": {}, "lastStanding": {}})");
    put(root / "maps/late.json", R"({"royale": {}})");
    CHECK(migrate::reviewProject(root, "5.0.0").edits.empty());
    migrate::MigrationReport bad = migrate::migrateProject(root, false, "5.0.0");
    CHECK(!bad.errors.empty() && !bad.applied && slurp(root / "maps/late.json") == R"({"royale": {}})");
    fs::remove(root / "maps/both.json");
    fs::remove(root / "maps/late.json");
    for (const char* bad : {"[]", R"({"format":"9"})", R"({"format":4.1})", R"({"engine":[]})"}) {
        put(root / "Old Game.aiverse", bad);
        CHECK(!migrate::migrateProject(root, false, "5.0.0").errors.empty());
        CHECK(slurp(root / "Old Game.aiverse") == bad);
    }
    put(root / "Old Game.aiverse", R"({"format": 9})");
    CHECK(!migrate::migrateProject(root, true, "5.0.0").errors.empty());
    CHECK(!migrate::migrateProject(root / "maps", true, "5.0.0").errors.empty());

    // CMake aliases, the package ID and nested rules share the same review.
    const auto aliases = root / "legacy-aliases";
    put(aliases / "game.json", R"({"name":"Harbor","rules":"rules.json"})");
    put(aliases / "Harbor.aiverse", R"({"format":1})");
    const auto rules = aliases / "rules.json";
    const auto cmake = aliases / "links.cmake";
    const std::string source = R"json({
  "actor": { // nested mode only
    "mode" : "battleRoyale", /* } */
    "royale": {"label":"royale","other":{"mode":"battleRoyale"}}
  },
  "mode": "battleRoyale"
})json";
    const std::string target = R"json({
  "actor": { // nested mode only
    "mode" : "lastStanding", /* } */
    "lastStanding": {"label":"royale","other":{"mode":"battleRoyale"}}
  },
  "mode": "battleRoyale"
})json";
    put(rules, source);
    const std::string links = R"cmake(# aiverse_fps
#[=[target_link_libraries(x AIVERSE::fps)]=]
message("aiverse_fps")
SET(deps "AIVERSE::fps;AIVERSE::fps_bots")
target_link_libraries(game PRIVATE aiverse_fps aiverse_fps_bots
  $<LINK_ONLY:AIVERSE::lib_battle_royale> my_aiverse_fps aiverse_fps_extra
  Vendor::aiverse_fps ./aiverse_fps/lib.a "assets/battle-royale")
aiverse_native_use_libraries(game battle-royale)
)cmake";
    put(cmake, links);
    auto plan = migrate::reviewProject(aliases, "5.0.0");
    CHECK(plan.report.errors.empty() && plan.edits.size()==3 && plan.report.changes.size()==9);
    CHECK(slurp(rules) == source && slurp(cmake) == links);
    for (const char* conflict : {R"({"actor":{"royale":{},"lastStanding":{}}})",
                                 R"({"royale":{},"actor":{"lastStanding":{}}})",
                                 R"({"lastStanding":{},"actor":{"royale":{}}})",
                                 R"({"actor":{"royale":{},"royale":{}}})"}) {
        put(rules, conflict);
        const auto rejected = migrate::migrateProject(aliases, false, "5.0.0");
        CHECK(!rejected.errors.empty() && !rejected.applied && slurp(rules) == conflict);
        CHECK(slurp(cmake) == links && migrate::projectFormat(aliases) == 4);
    }
    put(rules, source);
    CHECK(migrate::migrateProject(aliases, false, "5.0.0").applied);
    CHECK(slurp(rules) == target);
    CHECK(slurp(cmake) == R"cmake(# aiverse_fps
#[=[target_link_libraries(x AIVERSE::fps)]=]
message("aiverse_fps")
SET(deps "AIVERSE::actor;AIVERSE::combatant_bots")
target_link_libraries(game PRIVATE aiverse_actor aiverse_combatant_bots
  $<LINK_ONLY:AIVERSE::lib_last_standing> my_aiverse_fps aiverse_fps_extra
  Vendor::aiverse_fps ./aiverse_fps/lib.a "assets/battle-royale")
aiverse_native_use_libraries(game last-standing)
)cmake");
    CHECK(migrate::reviewProject(aliases, "5.0.0").edits.empty());

    // InputFlow v1 assets and project-local profiles, with the original layout intact.
    const auto input = root / "legacy-input";
    const auto actions = input / "input/actions.json";
    const auto profile = input / "input/profiles/player.json";
    put(input / "game.json", R"({"name":"Controller"})");
    put(input / "Controller.aiverse", R"({"format":1})");
    const std::string before = R"json({"version":1,"actions":[{"name":"FPS","type":"bool"}],
 "contexts":[ // "name":"FPS" }
  {"name" : "FPS","mappings":[]},
  {"mappings":[],"name":"RTS.Gameplay"},
  {"name":"RTS.TopDown","mappings":[]},
  {"name":"RTS.TopDownAbilities","mappings":[]},
  {"name":"MyRTS.Gameplay","mappings":[]}]})json";
    const std::string after = R"json({"version":1,"actions":[{"name":"FPS","type":"bool"}],
 "contexts":[ // "name":"FPS" }
  {"name" : "Character","mappings":[]},
  {"mappings":[],"name":"Units.Gameplay"},
  {"name":"Units.DirectControl","mappings":[]},
  {"name":"Units.DirectControlAbilities","mappings":[]},
  {"name":"MyRTS.Gameplay","mappings":[]}]})json";
    const std::string binds = R"({"version":1,"rebindings":[{"context":"RTS.TopDown","id":3,"control":{"device":"keyboard","code":"A"}}],"haptics":{"strength":0.50}})";
    put(input / "unrelated.json", before);
    put(input / "input/future.json", R"({"version":9,"actions":[],"contexts":[{"name":"FPS"}]})");
    put(actions, before);
    put(profile, binds);
    const auto review = migrate::reviewProject(input, "5.0.0");
    CHECK(review.report.errors.empty() && review.edits.size() == 3 && review.report.changes.size() == 3);
    CHECK(slurp(actions) == before && slurp(profile) == binds);
    put(actions, R"({"version":1,"actions":[],"contexts":[{"name":"Character","mappings":[]},{"name":"FPS","mappings":[]}]})");
    const auto names = migrate::migrateProject(input, false, "5.0.0");
    CHECK(!names.applied && !names.errors.empty() && names.errors.front().find("duplicate context") != std::string::npos);
    CHECK(migrate::projectFormat(input) == 4 && slurp(profile) == binds);
    put(actions, before);
    put(profile, R"({"version":1,"rebindings":[{"context":"RTS.TopDown","id":3,"control":{"device":"keyboard","code":"A"}},
        {"context":"Units.DirectControl","id":3,"control":{"device":"keyboard","code":"B"}}]})");
    const auto ids = migrate::migrateProject(input, false, "5.0.0");
    CHECK(!ids.applied && !ids.errors.empty() && ids.errors.front().find("duplicate rebinding") != std::string::npos);
    CHECK(slurp(actions) == before && migrate::projectFormat(input) == 4);
    put(profile, binds);
    CHECK(migrate::migrateProject(input, false, "5.0.0").applied);
    CHECK(slurp(actions) == after && slurp(input / "unrelated.json") == before);
    CHECK(slurp(profile) == R"({"version":1,"rebindings":[{"context":"Units.DirectControl","id":3,"control":{"device":"keyboard","code":"A"}}],"haptics":{"strength":0.50}})");
    CHECK(slurp(input / "input/future.json") == R"({"version":9,"actions":[],"contexts":[{"name":"FPS"}]})");
    CHECK(migrate::reviewProject(input, "5.0.0").edits.empty());

    // ---- a project without a project file gets one
    const fs::path bare = root / "bare";
    put(bare / "game.json", R"({"name": "Bare: Game"})");
    migrate::MigrationReport b = migrate::migrateProject(bare, false, "5.0.0");
    CHECK(b.applied && b.changes.size() == 1 && b.changes[0].file == "Bare_ Game.aiverse");
    CHECK(Json::parseFile((bare / "Bare_ Game.aiverse").string()).getInt("format") == 5);

    fs::remove_all(root);
    std::printf("project migrate: %d failures\n", failures);
    return failures ? 1 : 0;
}
