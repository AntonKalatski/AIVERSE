// Player mods (engine/mods/Mods.h, docs/mods.md) for agents and Studio: the game's mod policy (game.json "mods"),
// mod scaffolding and manifests, and the load order / conflicts a game would see for the mods in a project folder.
// Files stay inside the project; reports name mod folders, never local paths.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include "Workspace.h"
#include "engine/mods/Mods.h"
#include "engine/pack/Sha256.h"

namespace aiverse::editor {

namespace {
namespace fs = std::filesystem;
using namespace aiverse::mods;

fs::path inProject(const Workspace& ws, const std::string& relative) {
    if (ws.project.dir.empty()) throw std::runtime_error("open a project first");
    const fs::path given(relative);
    if (relative.empty() || given.is_absolute() || given.has_root_name() || given.has_root_directory() || relative[0] == '/' || relative[0] == '\\')
        throw std::runtime_error("expected a project-relative path");
    const auto root = fs::weakly_canonical(ws.project.dir), target = fs::weakly_canonical(root / relative);
    const auto rel = target.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") throw std::runtime_error("path escapes the project");
    return target;
}

std::string readText(const fs::path& p) {
    std::string out;
    diskReader()(p.string(), out);
    return out;
}

Policy projectPolicy(const Workspace& ws, std::string* warning) {
    std::string trust;
    if (const std::string t = ws.project.manifest["mods"].getStr("trust"); !t.empty()) trust = readText(inProject(ws, t));
    return policyFromGame(ws.project.manifest, trust, warning);
}

Json strings(const std::vector<std::string>& list) {
    Json a = Json::array();
    for (const auto& s : list) a.push(Json::string(s));
    return a;
}

Json policyState(const Workspace& ws) {
    std::string warning;
    const Policy p = projectPolicy(ws, &warning);
    Json j = Json::object();
    j.set("enabled", Json::fromBool(p.enabled));
    j.set("allow", strings(permissionNames(p.allow)));
    j.set("sandbox", strings(permissionNames(p.sandbox)));
    j.set("allowUnsigned", Json::fromBool(p.unsigned_));
    j.set("trustedAuthors", Json::number(int64_t(p.authors.size())));
    Json names = Json::array();
    for (const auto& a : p.authors) names.push(Json::string(a.name));
    j.set("authorNames", names);
    j.set("maxMods", Json::number(int64_t(p.maxMods)));
    j.set("maxMegabytes", Json::number(int64_t(p.maxBytes >> 20)));
    j.set("block", ws.project.manifest["mods"].isObject() ? ws.project.manifest["mods"] : Json::object());
    const bool protectedBuild = ws.project.manifest["protection"].getBool("encryptAssets", false);
    j.set("protectedBuild", Json::fromBool(protectedBuild));
    if (protectedBuild && p.enabled)
        j.set("note", Json::string("Protected build: mods may add files, but the game's own encrypted files cannot be replaced or patched "
                                   "(also no data patches of its rules and no mod logic)."));
    if (!warning.empty()) j.set("warning", Json::string(warning));
    return j;
}

ModSet resolveFolder(const Workspace& ws, const Json& p) {
    std::string warning;
    Policy policy = projectPolicy(ws, &warning);
    if (p.getBool("ignoreEnabled", true)) policy.enabled = true;   // preview what players would get once mods are on
    UserOrder order;
    for (const auto& id : p["order"].items()) order.order.push_back(id.str());
    for (const auto& id : p["disabled"].items()) order.disabled.push_back(id.str());
    const fs::path folder = inProject(ws, p.getStr("folder", "mods"));
    if (!p.has("order")) order = parseUserOrder(readText(folder / "order.json"));
    return resolve(policy, {folder.string()}, order);
}

bool validModId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (i > 0 && (c == '-' || c == '_' || c == '.')))) return false;
    }
    return true;
}
} // namespace

void registerModsOps(Workspace& ws) {
    ws.registerOp({"mods_policy_get",
        "The game's player-mod policy (game.json mods): whether the shipped game accepts mods, what trusted (signed by an author "
        "the game lists) and sandboxed (all other) mods may change - assets, data, ui, logic - whether unsigned mods run, the "
        "trusted authors, limits, and whether the game is a protected build (then mods cannot replace the game's own files).",
        Json::parse(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) { return policyState(ws); }});

    ws.registerOp({"mods_policy_set",
        "Change the game's player-mod policy (game.json mods, through set_manifest, undoable). Fields left out keep their value. "
        "allow / sandbox: permission lists (assets, data, ui, logic); sandbox is always limited to allow. authors: "
        "[{name, keys:[base64 Ed25519 public keys]}] (tools/mods/aiverse_mod.py keygen prints one). trust: content path of a "
        "verified-authors.json style file. Invalid values are refused and nothing changes.",
        Json::parse(R"({"type":"object","properties":{"enabled":{"type":"boolean"},
            "allow":{"type":"array","items":{"type":"string","enum":["assets","data","ui","logic"]}},
            "sandbox":{"type":"array","items":{"type":"string","enum":["assets","data","ui","logic"]}},
            "allowUnsigned":{"type":"boolean"},"authors":{"type":"array"},"trust":{"type":"string"},
            "maxMods":{"type":"integer"},"maxMegabytes":{"type":"integer"}}})"),
        [&ws](const Json& p) {
            Json block = ws.project.manifest["mods"].isObject() ? ws.project.manifest["mods"] : Json::object();
            for (const char* key : {"enabled", "allow", "sandbox", "allowUnsigned", "authors", "trust", "maxMods", "maxMegabytes"})
                if (p.has(key)) block.set(key, p[key]);
            std::string why;
            if (!validPolicyBlock(block, &why)) {
                Json r = Json::object();
                r.set("ok", Json::fromBool(false));
                r.set("error", Json::string(why));
                return r;
            }
            Json q = Json::object();
            q.set("path", Json::string("mods"));
            q.set("value", block);
            const Json r = ws.call("set_manifest", q);
            if (r.has("error") || !r.getBool("ok", true)) return r;
            return policyState(ws);
        }});

    ws.registerOp({"mods_resolve",
        "Resolve the mods in a project folder (default 'mods', one sub-folder per mod) exactly as the shipped game would: "
        "manifest and digest checks, signatures and trust (trusted / sandboxed), granted permissions, requirements, declared "
        "conflicts, load order (the folder's order.json, or 'order' / 'disabled' given here), file / JSON key / logic "
        "conflicts and the set identity (setHash, compared by multiplayer peers). ignoreEnabled (default true) previews the "
        "result as if game.json mods.enabled were on. Nothing is written.",
        Json::parse(R"({"type":"object","properties":{"folder":{"type":"string"},"order":{"type":"array","items":{"type":"string"}},
            "disabled":{"type":"array","items":{"type":"string"}},"ignoreEnabled":{"type":"boolean"}}})"),
        [&ws](const Json& p) {
            Json r = resolveFolder(ws, p).report();
            r.set("policy", policyState(ws));
            return r;
        }});

    ws.registerOp({"mods_preview_file",
        "A content file as the game reads it with the folder's active mods (replacements, JSON merge patches, mod logic in "
        "nativeModules): path is the content path (rules.json, maps/x.json, models/a.glb). fromMods tells whether any mod "
        "changed it. Text files only, at most 256 KiB returned.",
        Json::parse(R"({"type":"object","properties":{"path":{"type":"string"},"folder":{"type":"string"},
            "order":{"type":"array","items":{"type":"string"}},"disabled":{"type":"array","items":{"type":"string"}}},"required":["path"]})"),
        [&ws](const Json& p) {
            const ModSet set = resolveFolder(ws, p);
            const std::string rel = p.getStr("path");
            inProject(ws, rel);   // confinement check of the content path
            FileReader base = [&ws](const std::string& r, std::string& out) { return diskReader()(inProject(ws, r).string(), out); };
            std::string out;
            const bool fromMods = set.read(rel, base, out);
            if (!fromMods && !base(rel, out)) throw std::runtime_error("no such content file: " + rel);
            Json r = Json::object();
            r.set("path", Json::string(rel));
            r.set("fromMods", Json::fromBool(fromMods));
            r.set("bytes", Json::number(int64_t(out.size())));
            const bool text = out.find('\0') == std::string::npos;
            r.set("text", Json::string(text ? out.substr(0, 256 * 1024) : std::string()));
            if (!text) r.set("binary", Json::fromBool(true));
            return r;
        }});

    ws.registerOp({"mods_new",
        "Create a mod skeleton in the project for testing: <folder>/<id>/mod.json (aiverse-game-mod-1, for this game's id and "
        "major version) with empty files/, patches/ and logic/ folders. Put replacement files under files/<content path>, JSON "
        "merge patches under patches/<content path>.json, a native module's Lua twin under logic/<module>.twin.lua, then call "
        "mods_manifest_update. The project's mods/ folder is never packed into the game.",
        Json::parse(R"({"type":"object","properties":{"id":{"type":"string"},"title":{"type":"string"},"author":{"type":"string"},
            "folder":{"type":"string"}},"required":["id"]})"),
        [&ws](const Json& p) {
            const std::string id = p.getStr("id");
            if (!validModId(id)) throw std::runtime_error("id: 1-64 characters a-z 0-9 - _ . starting with a letter or digit");
            const std::string folder = p.getStr("folder", "mods");
            const fs::path dir = inProject(ws, folder + "/" + id);
            if (fs::exists(dir / "mod.json")) throw std::runtime_error("the mod " + id + " already exists");
            for (const char* sub : {"files", "patches", "logic"}) fs::create_directories(dir / sub);
            const std::string version = ws.project.manifest.getStr("version", "1.0.0");
            const std::string major = version.substr(0, version.find('.'));
            Json m = Json::object();
            m.set("abi", Json::string(kModAbi));
            m.set("id", Json::string(id));
            m.set("version", Json::string("1.0.0"));
            m.set("title", Json::string(p.getStr("title", id)));
            if (p.has("author")) m.set("author", Json::string(p.getStr("author")));
            Json game = Json::object();
            game.set("id", Json::string(ws.project.manifest.getStr("id")));
            if (!major.empty() && major.find_first_not_of("0123456789") == std::string::npos)
                game.set("version", Json::string(">=" + major + ".0.0 <" + std::to_string(std::stoll(major) + 1) + ".0.0"));
            m.set("game", game);
            m.set("permissions", Json::array());
            m.set("files", Json::object());
            std::ofstream(dir / "mod.json", std::ios::binary) << m.dump(2) << "\n";
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("mod", Json::string(folder + "/" + id));
            return r;
        }});

    ws.registerOp({"mods_manifest_update",
        "Rewrite a mod's mod.json file list from the folder: every file under files/, patches/, logic/ and top-level extras "
        "(README, preview image) with its SHA-256, and the permissions those files need. Other fields are kept. Refuses files "
        "no mod may ship (game.json, native/, packs, gameplay Lua outside ui/). A mod.sig made for the old manifest no longer "
        "matches: re-sign with tools/mods/aiverse_mod.py sign.",
        Json::parse(R"({"type":"object","properties":{"mod":{"type":"string"}},"required":["mod"]})"),
        [&ws](const Json& p) {
            const fs::path dir = inProject(ws, p.getStr("mod"));
            const std::string before = readText(dir / "mod.json");
            Json m;
            try { m = Json::parse(before); } catch (const std::exception& e) { throw std::runtime_error(std::string("mod.json: ") + e.what()); }
            Json files = Json::object();
            uint32_t need = 0;
            std::vector<std::string> paths;
            for (auto it = fs::recursive_directory_iterator(dir); it != fs::recursive_directory_iterator(); ++it) {
                if (!it->is_regular_file()) continue;
                const std::string rel = it->path().lexically_relative(dir).generic_string();
                if (rel == "mod.json" || rel == "mod.sig" || rel == "order.json") continue;
                paths.push_back(rel);
            }
            std::sort(paths.begin(), paths.end());
            for (const auto& rel : paths) {
                const bool mounted = rel.rfind("files/", 0) == 0 || rel.rfind("patches/", 0) == 0 || rel.rfind("logic/", 0) == 0;
                if (mounted) {
                    const uint32_t bit = permissionForFile(rel);
                    if (!bit) throw std::runtime_error("a mod may not ship " + rel);
                    need |= bit;
                } else if (rel.find('/') != std::string::npos) {
                    throw std::runtime_error(rel + " is outside files/, patches/ and logic/");
                }
                const std::string data = readText(dir / rel);
                const auto d = pack::sha256(data.data(), data.size());
                files.set(rel, Json::string(pack::toHex(d.data(), d.size())));
            }
            m.set("files", files);
            m.set("permissions", strings(permissionNames(need)));
            const std::string after = m.dump(2) + "\n";
            Manifest check;
            std::string why;
            if (!parseManifest(after, check, &why)) throw std::runtime_error(why);
            if (after != before) std::ofstream(dir / "mod.json", std::ios::binary | std::ios::trunc) << after;
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("files", Json::number(int64_t(paths.size())));
            r.set("permissions", strings(permissionNames(need)));
            r.set("changed", Json::fromBool(after != before));
            if (after != before && fs::exists(dir / "mod.sig")) r.set("signatureStale", Json::fromBool(true));
            return r;
        }});
}

} // namespace aiverse::editor
