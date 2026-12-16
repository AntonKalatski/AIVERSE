// Generic Studio plugin loader: legacy and aiverse-studio-plugin-1 packages, dependency order, version ranges,
// enable state, digest checks, operation naming and windows. Usage: <base module> <dependent module>.
#include "apps/editor/core/StudioPlugin.h"
#include "engine/pack/Sha256.h"
#include "engine/core/ApiVersion.h"
#include "tests/TestCheck.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using aiverse::Json;
namespace ed = aiverse::editor;

static std::string bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream s; s << in.rdbuf(); return s.str();
}
static std::string hex(const std::string& data) {
    auto d = aiverse::pack::sha256(data.data(), data.size());
    return aiverse::pack::toHex(d.data(), d.size());
}
// Writes <root>/<id>/ with the files and a plugin.json whose "files" lists their digests.
static void package(const fs::path& root, const std::string& id, std::string manifest, const std::map<std::string, std::string>& files) {
    fs::create_directories(root / id);
    std::string list;
    for (const auto& [name, data] : files) {
        std::ofstream(root / id / name, std::ios::binary) << data;
        list += (list.empty() ? "" : ",") + ("\"" + name + "\":\"" + hex(data) + "\"");
    }
    manifest.insert(manifest.rfind('}'), ",\"files\":{" + list + "}");
    std::ofstream(root / id / "plugin.json") << manifest;
}
static bool hasWindow(const Json& windows, const std::string& panel, bool ready, const std::string& reason = "") {
    for (const auto& w : windows.items())
        if (w.getStr("panel") == panel)
            return w.getBool("ready") == ready && w.getStr("reason").find(reason) != std::string::npos;
    return false;
}

int main(int argc, char** argv) {
    AIVERSE_TEST_CHECK(argc == 3);
    const std::string base = bytes(argv[1]), dependent = bytes(argv[2]);
    AIVERSE_TEST_CHECK(!base.empty() && !dependent.empty());
    const fs::path root = fs::temp_directory_path() / ("aiverse-plugin-loader-" + std::to_string(std::rand()) + std::to_string(::time(nullptr)));
    fs::create_directories(root);
#ifdef _WIN32
    _putenv_s("AIVERSE_STUDIO_PLUGIN_HOME", root.string().c_str());
#else
    setenv("AIVERSE_STUDIO_PLUGIN_HOME", root.c_str(), 1);
#endif
    const std::string target = std::string(
#if defined(__APPLE__)
        "darwin"
#elif defined(_WIN32)
        "windows"
#else
        "linux"
#endif
    ) + (
#if defined(__aarch64__) || defined(_M_ARM64)
#if defined(__linux__)
        "-aarch64"
#else
        "-arm64"
#endif
#elif defined(_WIN32)
        "-amd64"
#else
        "-x86_64"
#endif
    );
    const std::map<std::string, std::string> ui{{"main.js", "export function mount(){}"}, {"main.css", "/* css */"}};
    // Legacy layouts, no ids known to the engine.
    package(root, "medical-kit", R"({"id":"medical-kit","abi":"aiverse-medical-1","version":"1.5.3"})",
            {{"medical.module", base}, {"panel.js", "export function mount(){}"}, {"panel.css", "/* m */"}});
    package(root, "hospital-kit", R"({"id":"hospital-kit","abi":"aiverse-studio-1","version":"0.2.0",
        "requires":[{"id":"medical-kit","baseline":"1.5.3"}]})",
            {{"plugin.module", dependent}, {"panel.js", "export function mount(){}"}, {"panel.css", "/* h */"}});
    // aiverse-studio-plugin-1: a sandboxed UI plugin and a trusted native one that requires two plugins.
    package(root, "outline", R"({"id":"outline","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js","style":"main.css"},"contributes":{"windows":[{"id":"main","title":"Outline"}]}})", ui);
    auto native = ui; native["plugin.module"] = dependent;
    package(root, "future-native", R"({"id":"future-native","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "minApiVersion":"99.0","trust":"trusted","entry":{"ui":"main.js","native":{")" + target + R"(":"plugin.module"}},
        "contributes":{"windows":[{"id":"main","title":"Future"}]}})", native);
    package(root, "old-api", R"({"id":"old-api","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "trust":"sandboxed","minApiVersion":"4.0","entry":{"ui":"main.js"}})", ui);
    package(root, "invalid-api", R"({"id":"invalid-api","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "trust":"sandboxed","minApiVersion":5,"entry":{"ui":"main.js"}})", ui);
    package(root, "next-api", R"({"id":"next-api","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "trust":"trusted","minApiVersion":"5.999","entry":{"ui":"main.js"}})", ui);
    package(root, "uses-next", R"({"id":"uses-next","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "trust":"sandboxed","requires":["next-api"],"entry":{"ui":"main.js"}})", ui);
    package(root, "shared-api", R"({"id":"shared-api","abi":"aiverse-studio-plugin-1","version":"1.0.0",
        "trust":"sandboxed","minApiVersion":"5.0","entry":{"ui":"main.js"}})", ui);
    package(root, "outline-pro", R"({"id":"outline-pro","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"trusted",
        "requires":{"outline":">=1.0.0","medical-kit":">=1.5.3 <2.0.0"},
        "entry":{"ui":"main.js","native":{")" + target + R"(":"plugin.module"}},
        "contributes":{"windows":[{"id":"tools","title":"Outline Tools"}]}})", native);
    // Refused: requirement out of range, operation without the plugin prefix, sandboxed native code, damaged file,
    // disabled, missing requirement.
    package(root, "needs-new", R"({"id":"needs-new","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "requires":{"medical-kit":">=2.0.0"},"entry":{"ui":"main.js"},"contributes":{"windows":[{"id":"main","title":"Needs"}]}})", ui);
    package(root, "rogue", R"({"id":"rogue","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"trusted",
        "requires":["medical-kit"],"entry":{"ui":"main.js","native":{")" + target + R"(":"plugin.module"}},
        "contributes":{"windows":[{"id":"main","title":"Rogue"}]}})", native);
    package(root, "boxed", R"({"id":"boxed","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "requires":["medical-kit"],"entry":{"ui":"main.js","native":{")" + target + R"(":"plugin.module"}},
        "contributes":{"windows":[{"id":"main","title":"Boxed"}]}})", native);
    package(root, "broken", R"({"id":"broken","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js"},"contributes":{"windows":[{"id":"main","title":"Broken"}]}})", ui);
    std::ofstream(root / "broken" / "main.js") << "tampered";
    package(root, "switched-off", R"({"id":"switched-off","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js"},"contributes":{"windows":[{"id":"main","title":"Off"}]}})", ui);
    package(root, "orphan", R"({"id":"orphan","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "requires":["absent-kit"],"entry":{"ui":"main.js"},"contributes":{"windows":[{"id":"main","title":"Orphan"}]}})", ui);
    std::ofstream(root / "state.json") << R"({"schema":1,"disabled":["switched-off"],"permissions":{}})";

    // Operations: legacy base ops stay in their tool group; every other plugin op needs the open project.
    AIVERSE_TEST_CHECK(!ed::dependentStudioOp("medical_viewer_preview"));
    AIVERSE_TEST_CHECK(ed::dependentStudioOp("hospital_kit_foundation"));
    AIVERSE_TEST_CHECK(ed::dependentStudioOp("outline_pro_count"));
    AIVERSE_TEST_CHECK(!ed::dependentStudioOp("rogue_count") && !ed::dependentStudioOp("nope"));

    // Built-in panel extension comes from the package ABI, not its id.
    AIVERSE_TEST_CHECK(ed::studioPluginExtension("modeling").getStr("style") == "/* m */");
    AIVERSE_TEST_CHECK(ed::studioPluginExtension("simulation_profiler").isObject());
    AIVERSE_TEST_CHECK(ed::studioPluginExtension("scene").isNull());

    // Plugin windows: only loaded plugins with windows serve a script.
    AIVERSE_TEST_CHECK(ed::dependentStudioPanel("hospital-kit").getStr("style") == "/* h */");
    AIVERSE_TEST_CHECK(ed::dependentStudioPanel("outline").getStr("script") == "export function mount(){}");
    for (const char* refused : {"medical-kit", "rogue", "switched-off", "absent"}) {
        bool threw = false;
        try { ed::dependentStudioPanel(refused); } catch (const std::exception&) { threw = true; }
        AIVERSE_TEST_CHECK(threw);
    }

    const Json windows = ed::studioPluginWindows();
    std::cout << windows.dump() << "\n";
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:hospital-kit/main", true));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:outline/main", true));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:outline-pro/tools", true));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:needs-new/main", false, "Needs Medical Kit >=2.0.0"));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:rogue/main", false, "Invalid operation"));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:boxed/main", false, "trust: trusted"));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:broken/main", false, "Damaged"));
    AIVERSE_TEST_CHECK(hasWindow(windows, "plugin:orphan/main", false, "Install absent-kit"));
    for (const auto& w : windows.items()) AIVERSE_TEST_CHECK(w.getStr("plugin") != "switched-off");
    for (const auto& w : windows.items())
        if (w.getStr("panel") == "plugin:hospital-kit/main") AIVERSE_TEST_CHECK(w.getStr("title") == "Hospital Kit");

    // A UI plugin installed after start is ready at once (P2/P3); one with native code waits for a restart.
    package(root, "late", R"({"id":"late","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js"},"contributes":{"windows":[{"id":"main","title":"Late"}]}})", ui);
    AIVERSE_TEST_CHECK(hasWindow(ed::studioPluginWindows(), "plugin:late/main", true));
    package(root, "late-native", R"({"id":"late-native","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"trusted",
        "requires":["medical-kit"],"entry":{"ui":"main.js","native":{")" + target + R"(":"plugin.module"}},
        "contributes":{"windows":[{"id":"main","title":"Late native"}]}})", native);
    AIVERSE_TEST_CHECK(hasWindow(ed::studioPluginWindows(), "plugin:late-native/main", false, "Restart Studio"));

    // Trusted UI plugins (P2): read from disk on every call, so one installed after start is ready at once.
    package(root, "hot-ui", R"({"id":"hot-ui","abi":"aiverse-studio-plugin-1","version":"1.2.0","trust":"trusted",
        "title":"Hot UI","entry":{"ui":"main.js","style":"main.css"},"contributes":{"windows":[{"id":"panel","title":"Hot"}]}})", ui);
    // Sandboxed (P3): only permissions both declared and accepted at installation reach the runtime.
    package(root, "perm", R"({"id":"perm","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "permissions":["project.read","ops:perm_*"],"entry":{"ui":"main.js"}})", ui);
    std::ofstream(root / "state.json") << R"({"schema":1,"disabled":["switched-off"],"permissions":{"perm":["project.read","project.write"]}})";
    // JS operations (P5): declared under the plugin's prefix, listed in the runtime and found by name.
    package(root, "sim-kit", R"({"id":"sim-kit","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js"},"contributes":{"ops":[{"name":"sim_kit_run","description":"Run","schema":{"type":"object"}},
        {"name":"sim_kit_compare","description":"Compare"}]}})", ui);
    package(root, "bad-ops", R"({"id":"bad-ops","abi":"aiverse-studio-plugin-1","version":"1.0.0","trust":"sandboxed",
        "entry":{"ui":"main.js"},"contributes":{"ops":[{"name":"studio_save","description":"Not mine"}]}})", ui);
    AIVERSE_TEST_CHECK(ed::studioPluginUiOp("sim_kit_run") == "sim-kit" && ed::studioPluginUiOp("sim_kit_compare") == "sim-kit");
    AIVERSE_TEST_CHECK(ed::studioPluginUiOp("studio_save").empty() && ed::studioPluginUiOp("sim_kit_nope").empty() && ed::studioPluginUiOp("../x").empty());
    {  // keep the runtime alive while walking it (a range-for over a temporary's member dangles)
        const Json runtime = ed::studioPluginRuntime();
        for (const auto& p : runtime["plugins"].items())
            if (p.getStr("id") == "perm") AIVERSE_TEST_CHECK(p["permissions"].dump() == R"(["project.read"])");
    }
    {
        const Json rt = ed::studioPluginRuntime();
        std::cout << rt.dump() << "\n";
        AIVERSE_TEST_CHECK(!rt.getBool("safeMode"));
        std::map<std::string, Json> by;
        for (const auto& p : rt["plugins"].items()) by[p.getStr("id")] = p;
        AIVERSE_TEST_CHECK(by.count("hot-ui") && by["hot-ui"].getBool("ready") && !by["hot-ui"].getBool("native"));
        AIVERSE_TEST_CHECK(!by["hot-ui"].has("minApiVersion") && by["hot-ui"].getStr("engineApiVersion")==aiverse::kApiVersionString);
        AIVERSE_TEST_CHECK(by["shared-api"].getBool("ready") && by["shared-api"].getStr("minApiVersion")=="5.0");
        const auto revision=ed::studioPluginModule("shared-api").getStr("revision");
        AIVERSE_TEST_CHECK(!revision.empty() && revision==by["shared-api"].getStr("revision"));
        for (const char* id : {"future-native","old-api","invalid-api","next-api","uses-next"}) {
            AIVERSE_TEST_CHECK(by.count(id) && !by[id].getBool("ready") && !by[id].getStr("reason").empty());
            bool rejected=false;
            try { ed::studioPluginModule(id); } catch (const std::exception&) { rejected=true; }
            AIVERSE_TEST_CHECK(rejected);
        }
        AIVERSE_TEST_CHECK(by["invalid-api"].getStr("reason").find("minApiVersion")!=std::string::npos);
        AIVERSE_TEST_CHECK(by["future-native"].getStr("reason").find("99.0")!=std::string::npos);
        AIVERSE_TEST_CHECK(by["hot-ui"].getStr("title") == "Hot UI" && by["hot-ui"].getStr("version") == "1.2.0");
        AIVERSE_TEST_CHECK(by.count("outline-pro") && by["outline-pro"].getBool("ready") && by["outline-pro"].getBool("native"));
        AIVERSE_TEST_CHECK(by.count("rogue") && !by["rogue"].getBool("ready") && by["rogue"].getStr("reason").find("Invalid operation") != std::string::npos);
        AIVERSE_TEST_CHECK(!by.count("switched-off") && !by.count("medical-kit"));  // disabled, legacy
        AIVERSE_TEST_CHECK(by.count("outline") && by["outline"].getStr("trust") == "sandboxed" && by["outline"].getBool("ready"));
        AIVERSE_TEST_CHECK(by["hot-ui"].getStr("trust") == "trusted");
        AIVERSE_TEST_CHECK(by["sim-kit"].getBool("ready") && by["sim-kit"]["ops"].dump(-1) == R"(["sim_kit_run","sim_kit_compare"])");
        AIVERSE_TEST_CHECK(!by["bad-ops"].getBool("ready") && by["bad-ops"].getStr("reason").find("Invalid plugin operation") != std::string::npos);
        AIVERSE_TEST_CHECK(by["hot-ui"]["ops"].dump(-1) == "[]");
        // Page states (what activate did in the Studio page) join the runtime only for the same version.
        AIVERSE_TEST_CHECK(!by["hot-ui"].has("page"));
        ed::setStudioPluginPageStates(Json::parse(R"([{"id":"hot-ui","version":"1.2.0","state":"failed","error":"boom"},
            {"id":"outline","version":"0.0.1","state":"running"},{"id":"../x","version":"1","state":"running"},
            {"id":"sim-kit","version":"1.0.0","state":"bogus"}])"));
        {
            const Json withPage = ed::studioPluginRuntime();
            std::map<std::string, Json> pages;
            for (const auto& p : withPage["plugins"].items()) pages[p.getStr("id")] = p;
            AIVERSE_TEST_CHECK(pages["hot-ui"]["page"].getStr("state") == "failed" && pages["hot-ui"]["page"].getStr("error") == "boom");
            AIVERSE_TEST_CHECK(pages["hot-ui"].getBool("ready"));  // the package itself still loads
            AIVERSE_TEST_CHECK(!pages["outline"].has("page") && !pages["sim-kit"].has("page"));  // other version, bad state
        }
        ed::setStudioPluginPageStates(Json::array());
        const Json mod = ed::studioPluginModule("hot-ui");
        AIVERSE_TEST_CHECK(mod.getStr("script") == "export function mount(){}" && mod.getStr("style") == "/* css */" && mod.getStr("version") == "1.2.0");
        AIVERSE_TEST_CHECK(hasWindow(ed::studioPluginWindows(), "plugin:hot-ui/panel", true));
        const Json hotWindows = ed::studioPluginWindows();
        for (const auto& w : hotWindows.items())
            if (w.getStr("plugin") == "hot-ui") AIVERSE_TEST_CHECK(w.getStr("kind") == "plugin");
        auto refused = [](const std::string& id, const std::string& text) {
            try { ed::studioPluginModule(id); } catch (const std::exception& e) { return std::string(e.what()).find(text) != std::string::npos; }
            return false;
        };
        AIVERSE_TEST_CHECK(ed::studioPluginModule("outline").getStr("script") == "export function mount(){}");
        AIVERSE_TEST_CHECK(refused("../x", "Invalid plugin id") && refused("rogue", "Invalid operation"));
        std::ofstream(root / "hot-ui" / "main.js") << "tampered";
        AIVERSE_TEST_CHECK(refused("hot-ui", "Damaged"));
        std::ofstream(root / "state.json") << R"({"schema":1,"disabled":["switched-off","hot-ui"],"permissions":{}})";
        const Json afterDisable = ed::studioPluginRuntime();
        for (const auto& p : afterDisable["plugins"].items()) AIVERSE_TEST_CHECK(p.getStr("id") != "hot-ui");
        AIVERSE_TEST_CHECK(refused("hot-ui", "enabled plugin"));
#ifdef _WIN32
        _putenv_s("AIVERSE_STUDIO_SAFE_MODE", "1");
#else
        setenv("AIVERSE_STUDIO_SAFE_MODE", "1", 1);
#endif
        const Json safe = ed::studioPluginRuntime();
        AIVERSE_TEST_CHECK(safe.getBool("safeMode"));
        for (const auto& p : safe["plugins"].items()) AIVERSE_TEST_CHECK(!p.getBool("ready") && p.getStr("reason").find("Safe mode") != std::string::npos);
        AIVERSE_TEST_CHECK(refused("outline-pro", "Safe mode"));
#ifdef _WIN32
        _putenv_s("AIVERSE_STUDIO_SAFE_MODE", "");
#else
        unsetenv("AIVERSE_STUDIO_SAFE_MODE");
#endif
    }

    // Download progress is read from the manager's file without starting it.
    AIVERSE_TEST_CHECK(!ed::manageStudioPlugins("", "progress").getBool("active"));
    fs::create_directories(root / ".downloads");
    std::ofstream(root / ".downloads" / "progress.json") << R"({"id":"outline","phase":"download","received":1048576,"total":4194304,"time":1})";
    const Json progress = ed::manageStudioPlugins("", "progress");
    AIVERSE_TEST_CHECK(progress.getBool("active") && progress.getStr("id") == "outline" && progress.getStr("phase") == "download");
    AIVERSE_TEST_CHECK(progress.getInt("received") == 1048576 && progress.getInt("total") == 4194304);
    std::ofstream(root / ".downloads" / "progress.json") << R"({"id":"outline","phase":"connect","received":0,"total":4194304})";
    AIVERSE_TEST_CHECK(ed::manageStudioPlugins("", "progress").getStr("phase") == "connect");
    std::ofstream(root / ".downloads" / "progress.json") << R"({"id":"outline","phase":"other","received":0,"total":1})";
    AIVERSE_TEST_CHECK(ed::manageStudioPlugins("", "progress").getStr("phase") == "download");
    std::ofstream(root / ".downloads" / "progress.json") << R"({"id":"../x","phase":"download"})";
    AIVERSE_TEST_CHECK(!ed::manageStudioPlugins("", "progress").getBool("active"));

    std::error_code ec;
    fs::remove_all(root, ec);
    std::cout << "PASS studio plugin loader: legacy and studio-plugin-1 packages, dependencies, ranges, state, digests, ops, windows, progress, UI runtime, sandbox permissions, JS operations\n";
    return 0;
}
