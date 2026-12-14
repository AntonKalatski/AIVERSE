// Package catalog (AIVERSE-PACKAGES) for the editor and MCP: package_search / info / add / remove /
// status / install / skill run tools/pkg/aiverse_pkg.py --json and return its result, so agents and the
// Studio Catalog window install content into the open project without a shell.
#include "PackageOps.h"
#include "PackageTool.h"
#include "StudioPlugin.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace aiverse::editor {
namespace {
std::string requireId(const Json& p) {
    std::string id = p.getStr("id");
    if (id.empty()) throw std::runtime_error("id is required (package id, optionally id@range)");
    return id;
}

std::string projectDir(Workspace& ws, const Json& p) {
    std::string dir = p.getStr("project");
    if (dir.empty()) dir = ws.project.dir;
    if (dir.empty()) throw std::runtime_error("no project is open (or pass project)");
    return dir;
}
}

void registerPackageOps(Workspace& ws) {
    ws.registerOp({"studio_plugins_status",
        "List every Studio plugin from the package catalog with installed, running and available versions and the windows installed plugins add, without changing anything.",
        Json::parse(R"({"properties":{}})"),
        [&ws](const Json&) { return manageStudioPlugins(ws.engineDir, "status"); }});
    ws.registerOp({"studio_plugin_dev",
        "Dev mode loop for a plugin you are writing: action install puts the aiverse-studio-plugin-1 folder at path "
        "(absolute; plugin.json digests from tools/studio-plugins/sdk.py digest) into Studio, action reload re-copies a "
        "plugin installed that way by id. Works only while the user has Dev mode on in Plugin Manager; agents cannot "
        "turn it on. Studio pages pick the change up at once.",
        Json::parse(R"({"properties":{"action":{"type":"string","enum":["install","reload"]},"path":{"type":"string"},"id":{"type":"string"}},"required":["action"]})"),
        [&ws](const Json& p) {
            const auto action = p.getStr("action");
            if (action == "install") return manageStudioPlugins(ws.engineDir, "install_local", p.getStr("path"));
            if (action == "reload") return manageStudioPlugins(ws.engineDir, "reload_local", p.getStr("id"));
            throw std::runtime_error("action must be install or reload");
        }});
    ws.registerOp({"studio_plugin_runtime",
        "List the UI plugins Studio runs now (read from disk): ready (the package can load) or the reason it is off, trust, "
        "accepted permissions and the JS operations each declares. Through the Studio agent link each plugin also has page "
        "{state: running|failed|skipped|off, error}: what its activate(studio) did in Studio. JS operations are MCP tools that answer only through the Studio agent "
        "link while their plugin runs in Studio; safeMode true means plugins are off for this session.",
        Json::parse(R"({"properties":{}})"),
        [](const Json&) { return studioPluginRuntime(); }});
    const Json idSchema = Json::parse(R"({"properties":{"id":{"type":"string"},"project":{"type":"string"},"force":{"type":"boolean"}},"required":["id"]})");
    const Json projSchema = Json::parse(R"({"properties":{"project":{"type":"string"}}})");
    ws.registerOp({"package_search",
        "Search the package catalog (AIVERSE-PACKAGES): words match id, titles, summaries, tags and provides. "
        "Optional category (materials, textures, models, characters, scenes, templates, audio, vfx, ui, scripts, plugins, tools) "
        "and kind (content, template, source, script, plugin, tool). Returns [{id, kind, category, title, latest, size, cached}]; "
        "asset packs (characters, scenes) add counts {looks, characters, scenes, ...} and author {github, name, verified}.",
        Json::parse(R"({"properties":{"query":{"type":"string"},"category":{"type":"string"},"kind":{"type":"string"}}})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"search"};
            if (p.has("category")) { args.push_back("--category"); args.push_back(p.getStr("category")); }
            if (p.has("kind")) { args.push_back("--kind"); args.push_back(p.getStr("kind")); }
            const std::string q = p.getStr("query");
            size_t i = 0;
            while (i < q.size()) {
                size_t j = q.find(' ', i);
                if (j == std::string::npos) j = q.size();
                if (j > i) args.push_back(q.substr(i, j - i));
                i = j + 1;
            }
            return runPackageTool(ws.engineDir, args);
        }, false});
    // Engine feature discovery for agents that only see MCP (Studio agent, external clients): the same answers as
    // tools/skills/catalog.py intent / search (#443, #482).
    ws.registerOp({"skill_intent",
        "Find the engine feature for a request in the user's own words (Russian or English), e.g. \"тени под предметами\", "
        "\"darken corners\", \"golden hour\", \"HDR in browser\". Returns [{intent, owner, use, webgl2, fallback, docs, "
        "skills:[{id, path}]}] from tools/skills/intents.json; [] when no known wording matches (then try skill_search). "
        "Use the feature it names before writing Lua, a shader or a custom pass.",
        Json::parse(R"({"properties":{"query":{"type":"string"}},"required":["query"]})"),
        [&ws](const Json& p) { return runPythonJsonTool(ws.engineDir, "tools/skills/catalog.py", {"intent", p.getStr("query")}); }, false});
    ws.registerOp({"skill_search",
        "Search the engine skill catalog (skills/catalog.json) over all domains: [{score, id, summary, side, path, target, "
        "contentPackages}], best first, at most 12. Known feature wordings rank their owners first. Optional domain "
        "(meta, gameplay, workflow). Read a result with skill_read {id}.",
        Json::parse(R"({"properties":{"query":{"type":"string"},"domain":{"type":"string","enum":["all","meta","gameplay","workflow"]}},"required":["query"]})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"search", p.getStr("query")};
            if (p.has("domain")) { args.push_back("--domain"); args.push_back(p.getStr("domain")); }
            return runPythonJsonTool(ws.engineDir, "tools/skills/catalog.py", args);
        }, false});
    ws.registerOp({"skill_list",
        "Every engine skill as one line \"id: what it is\" (first clause of its catalog summary), ~330 lines, optional domain "
        "(meta, gameplay, workflow). The way to find a feature when the user's words match nothing in skill_intent / skill_search: "
        "read the list, choose the skills that fit the request (or none), then skill_read {id}.",
        Json::parse(R"({"properties":{"domain":{"type":"string","enum":["all","meta","gameplay","workflow"]}}})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"list", "--short"};
            if (p.has("domain")) { args.push_back("--domain"); args.push_back(p.getStr("domain")); }
            return runPythonJsonTool(ws.engineDir, "tools/skills/catalog.py", args);
        }, false});
    ws.registerOp({"skill_read",
        "Text of one engine skill (its SKILL.md) by catalog id, e.g. aiverse-prisma: {id, path, text}. Engine skills are "
        "not project files, so game_file_read cannot open them.",
        Json::parse(R"({"properties":{"id":{"type":"string"}},"required":["id"]})"),
        [&ws](const Json& p) {
            namespace fs = std::filesystem;
            const std::string id = p.getStr("id");
            const fs::path root = fs::path(ws.engineDir);
            std::ifstream catalog(root / "skills/catalog.json", std::ios::binary);
            if (!catalog) throw std::runtime_error("skills/catalog.json not found in the engine directory");
            const Json data = Json::parse(std::string(std::istreambuf_iterator<char>(catalog), {}));
            for (const auto& e : data["skills"].items()) {
                if (e.getStr("id") != id) continue;
                const std::string rel = e.getStr("path");
                // catalog paths are skills/<category>/<id>/SKILL.md (validated by catalog.py); refuse anything else
                if (rel.rfind("skills/", 0) != 0 || rel.find("..") != std::string::npos) throw std::runtime_error("bad skill path");
                std::ifstream f(root / rel, std::ios::binary);
                if (!f) throw std::runtime_error(rel + " not found in the engine directory");
                Json r = Json::object();
                r.set("id", Json::string(id));
                r.set("path", Json::string(rel));
                r.set("text", Json::string(std::string(std::istreambuf_iterator<char>(f), {})));
                return r;
            }
            throw std::runtime_error("unknown skill: " + id + " (use skill_list or skill_search)");
        }, false});
    ws.registerOp({"package_info",
        "Full catalog entry of a package: manifest (title, summary, description and their -<lang> translations, licence, "
        "minEngine, provides, dependencies, install.mount), versions with sizes and SHA-256, previews, readme, viewer URL.",
        idSchema, [&ws](const Json& p) { return runPackageTool(ws.engineDir, {"info", requireId(p)}); }, false});
    ws.registerOp({"package_add",
        "Install a content package into the open project (or project): copies it to install.mount, installs its content "
        "dependencies first, merges its material library, records it in game.json packages and aiverse.lock. "
        "id may carry a range (terrain-pbr@^1.0). force overwrites differing files and ids.",
        idSchema, [&ws](const Json& p) {
            std::vector<std::string> args{"add", requireId(p), "--project", projectDir(ws, p)};
            if (p.getBool("force")) args.push_back("--force");
            Json r = runPackageTool(ws.engineDir, args);
            ws.note({Change::Rules, 0, 0, -1, -1, -1, "Пакет: " + p.getStr("id")});   // materials and models reload
            return r;
        }, false});
    ws.registerOp({"package_remove",
        "Remove an installed package from the open project: deletes its files and merged ids, drops it from game.json "
        "and aiverse.lock. Dependencies stay installed. An asset pack whose files the project still names (a copied scene, "
        "rules types) is refused with the referencing file:line list unless force is true.",
        idSchema, [&ws](const Json& p) {
            std::vector<std::string> args{"remove", requireId(p), "--project", projectDir(ws, p)};
            if (p.getBool("force")) args.push_back("--force");
            Json r = runPackageTool(ws.engineDir, args);
            ws.note({Change::Rules, 0, 0, -1, -1, -1, "Пакет удалён: " + p.getStr("id")});
            return r;
        }, false});
    ws.registerOp({"package_status",
        "Packages of the open project: wanted range (game.json), locked version (aiverse.lock), installed files, "
        "missing and changed files. mismatch > 0 means install or verify is needed.",
        projSchema, [&ws](const Json& p) { return runPackageTool(ws.engineDir, {"verify", "--project", projectDir(ws, p)}); }, false});
    ws.registerOp({"package_install",
        "Restore every package of the open project from aiverse.lock (after cloning the project).",
        projSchema, [&ws](const Json& p) {
            Json r = runPackageTool(ws.engineDir, {"install", "--project", projectDir(ws, p)});
            ws.note({Change::Rules, 0, 0, -1, -1, -1, "Пакеты восстановлены"});
            return r;
        }, false});
    // Asset packs (catalog categories characters / scenes): read-only libraries in content/packs/<id>; editing an
    // item first makes a local copy (tools/pkg/asset_packs.py, docs/asset-packs.md).
    ws.registerOp({"pack_assets",
        "Items of the asset packs installed in the open project (VIVID characters and scenes from AIVERSE-PACKAGES): "
        "{packs:[{id, version, mount, category, texts}], items:[{pack, packVersion, type, id, title, title-<lang>, path, "
        "thumbnail?, look?, slot?, present}]}. type filters looks, characters, wardrobe, scenes, prefabs, environments, "
        "models or materials; pack filters one pack. Paths are project-relative; pack files are read-only.",
        Json::parse(R"({"properties":{"type":{"type":"string","enum":["looks","characters","wardrobe","scenes","prefabs","environments","models","materials"]},"pack":{"type":"string"},"project":{"type":"string"}}})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"assets", "--project", projectDir(ws, p)};
            if (p.has("type")) { args.push_back("--type"); args.push_back(p.getStr("type")); }
            if (p.has("pack")) { args.push_back("--pack"); args.push_back(p.getStr("pack")); }
            return runPackageTool(ws.engineDir, args);
        }, false});
    ws.registerOp({"pack_copy",
        "Make an editable local copy of an asset pack item with a free name (name optional, 1-64 of A-Z a-z 0-9 _ -): "
        "looks -> human-looks/<name>.json (+ .png), characters -> content/Characters/<name>/, wardrobe -> "
        "content/Wardrobe/<name>/, scenes -> maps/<name>.json added to game.json maps plus the pack prefabs its entities "
        "use (into rules types), prefabs -> rules types, environments -> merged into map (project-relative map file). "
        "Models and textures stay in the pack; the pack itself never changes.",
        Json::parse(R"({"properties":{"pack":{"type":"string"},"type":{"type":"string","enum":["looks","characters","wardrobe","scenes","prefabs","environments"]},"item":{"type":"string"},"name":{"type":"string"},"map":{"type":"string"},"project":{"type":"string"}},"required":["pack","type","item"]})"),
        [&ws](const Json& p) {
            const std::string ref = p.getStr("pack") + "/" + p.getStr("type") + "/" + p.getStr("item");
            std::vector<std::string> args{"copy", ref, "--project", projectDir(ws, p)};
            if (p.has("name")) { args.push_back("--name"); args.push_back(p.getStr("name")); }
            if (p.has("map")) { args.push_back("--map"); args.push_back(p.getStr("map")); }
            Json r = runPackageTool(ws.engineDir, args);
            ws.note({Change::Rules, 0, 0, -1, -1, -1, "Копия из набора: " + ref});
            return r;
        }, false});
    ws.registerOp({"scene_add_from_pack",
        "Add a ready scene of an installed scenes pack to the open project as a new map (same as pack_copy with "
        "type scenes): maps/<name>.json, a game.json maps entry and the pack prefabs it uses. Returns {name, path, title, prefabs}.",
        Json::parse(R"({"properties":{"pack":{"type":"string"},"scene":{"type":"string"},"name":{"type":"string"},"project":{"type":"string"}},"required":["pack","scene"]})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"copy", p.getStr("pack") + "/scenes/" + p.getStr("scene"), "--project", projectDir(ws, p)};
            if (p.has("name")) { args.push_back("--name"); args.push_back(p.getStr("name")); }
            Json r = runPackageTool(ws.engineDir, args);
            ws.note({Change::Rules, 0, 0, -1, -1, -1, "Сцена из набора: " + p.getStr("scene")});
            return r;
        }, false});
    ws.registerOp({"package_skill",
        "Packages an engine skill needs (frontmatter packages:). With install=true installs them into the open project.",
        Json::parse(R"({"properties":{"skill":{"type":"string"},"install":{"type":"boolean"},"project":{"type":"string"}},"required":["skill"]})"),
        [&ws](const Json& p) {
            std::vector<std::string> args{"skill", p.getStr("skill")};
            if (p.getBool("install")) { args.push_back("--project"); args.push_back(projectDir(ws, p)); }
            Json r = runPackageTool(ws.engineDir, args);
            if (p.getBool("install")) ws.note({Change::Rules, 0, 0, -1, -1, -1, "Пакеты навыка " + p.getStr("skill")});
            return r;
        }, false});
}
}
