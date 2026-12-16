// build/project-migrate-5 and build/api-version-policy: project migration steps, dry run, apply, idempotence and
// the shared API version (tools/migrate/ProjectMigrate.h, engine/core/ApiVersion.h, docs/api-versioning.md).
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
    const std::string arenaBefore = slurp(root / "maps/arena.json");
    const std::string plainBefore = slurp(root / "maps/plain.json");

    CHECK(migrate::projectFormat(root) == 4);
    migrate::MigrationReport dry = migrate::migrateProject(root, true, "5.0.0");
    CHECK(dry.errors.empty() && dry.fromFormat == 4 && dry.toFormat == 5 && dry.dryRun && !dry.applied);
    CHECK(dry.changes.size() == 3);
    bool sawMap = false, sawCmake = false, sawProject = false;
    for (const auto& c : dry.changes) {
        sawMap |= c.step == "map-royale" && c.file == "maps/arena.json";
        sawCmake |= c.step == "native-target" && c.file == "native/CMakeLists.txt";
        sawProject |= c.step == "project-file" && c.file == "Old Game.aiverse";
    }
    CHECK(sawMap && sawCmake && sawProject);
    CHECK(dry.notices.size() == 3);   // 4.x saves; rules topDown; retired hooks
    CHECK(dry.notices[2].find("native/m.cpp, scripts/twin.lua") != std::string::npos &&
          dry.notices[2].find("clean.lua") == std::string::npos);
    CHECK(slurp(root / "maps/arena.json") == arenaBefore && migrate::projectFormat(root) == 4);   // dry run wrote nothing
    const Json dj = dry.toJson();
    CHECK(dj.getStr("apiVersion") == "5.0" && dj["changes"].size() == 3 && !dj.getBool("applied"));

    migrate::MigrationReport done = migrate::migrateProject(root / "game.json", false, "5.0.0");
    CHECK(done.errors.empty() && done.applied && done.changes.size() == 3);
    CHECK(slurp(root / "maps/arena.json") == "{\n  // last standing\n  \"lastStanding\": {\"shrink\": 3},\n  \"size\": [64, 64]\n}\n");
    CHECK(slurp(root / "maps/plain.json") == plainBefore);
    CHECK(slurp(root / "native/CMakeLists.txt") == "aiverse_native_module(m SOURCES m.cpp LINK aiverse_actor)\n");
    CHECK(slurp(root / "Builds/web/maps/arena.json") == R"({"royale": {}})");
    const Json pf = Json::parseFile((root / "Old Game.aiverse").string());
    CHECK(pf.getInt("format") == 5 && pf.getStr("engine") == "5.0.0" && pf.getInt("custom") == 7 && pf.getStr("name") == "Old Game");
    CHECK(migrate::projectFormat(root) == 5);

    migrate::MigrationReport again = migrate::migrateProject(root, false, "5.0.0");
    CHECK(again.errors.empty() && again.fromFormat == 5 && again.changes.empty() && again.notices.size() == 1);   // hooks stay until ported

    // ---- conflicts block every write; newer projects and non-projects are refused
    put(root / "maps/both.json", R"({"royale": {}, "lastStanding": {}})");
    put(root / "maps/late.json", R"({"royale": {}})");
    migrate::MigrationReport bad = migrate::migrateProject(root, false, "5.0.0");
    CHECK(!bad.errors.empty() && !bad.applied && slurp(root / "maps/late.json") == R"({"royale": {}})");
    fs::remove(root / "maps/both.json");
    fs::remove(root / "maps/late.json");
    put(root / "Old Game.aiverse", R"({"format": 9})");
    CHECK(!migrate::migrateProject(root, true, "5.0.0").errors.empty());
    CHECK(!migrate::migrateProject(root / "maps", true, "5.0.0").errors.empty());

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
