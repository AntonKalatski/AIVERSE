// Modeling asset packs for the editor, MCP and Studio (docs/modeling-packages.md): modeling_pack_list / get / save
// keep pack definitions in models/packs/<id>.pack.json, modeling_pack_export builds the catalog package folder
// (libraries/modeling/AssetPack.cpp) into Builds/packages/models/<id>/, and modeling_pack_publish hands that folder
// to tools/pkg/publish_package.py. Publication opens a pull request to AIVERSE-PACKAGES and is never done without the
// user's confirmation: the first call returns a summary and a confirmation token, only a second call carrying that
// token (after the user agreed in Studio's dialog or in the conversation) publishes.
#include "ModelingPackOps.h"
#include "PackageTool.h"
#include <aiverselib/modeling/AssetPack.h>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
using modeling::require;

fs::path projectRoot(const Workspace &ws) {
    require(!ws.project.dir.empty(), "open a project first");
    return fs::weakly_canonical(ws.project.dir);
}
fs::path inside(const fs::path &root, const fs::path &relative) {
    auto p = fs::weakly_canonical(root / relative);
    auto rel = p.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "path escapes the project");
    return p;
}
bool nameOk(const std::string &n) {
    return !n.empty() && n.size() <= 64 &&
           n.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos;
}
fs::path packFile(const Workspace &ws, const std::string &id) {
    require(nameOk(id), "pack id must contain lowercase letters, digits or '-'");
    return inside(projectRoot(ws), fs::path("models") / "packs" / (id + ".pack.json"));
}
fs::path exportDir(const Workspace &ws, const std::string &id) {
    require(nameOk(id), "pack id must contain lowercase letters, digits or '-'");
    return inside(projectRoot(ws), fs::path("Builds") / "packages" / "models" / id);
}
std::string readFile(const fs::path &p, size_t limit) {
    require(fs::is_regular_file(p) && !fs::is_symlink(p), "file not found: " + p.filename().string());
    require(fs::file_size(p) <= limit, "file too large: " + p.filename().string());
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
void writeFile(const fs::path &p, const std::string &bytes) {
    fs::create_directories(p.parent_path());
    auto tmp = p;
    tmp += ".writing";
    {
        std::ofstream f(tmp, std::ios::binary);
        f.write(bytes.data(), std::streamsize(bytes.size()));
        require(bool(f), "failed to write " + p.filename().string());
    }
    fs::rename(tmp, p);
}
Json modelDocument(const Workspace &ws, const std::string &name) {
    const auto file = inside(projectRoot(ws), fs::path("models") / "source" / (name + ".model.json"));
    require(fs::is_regular_file(file), "model source '" + name + "' not found (models/source/" + name + ".model.json)");
    auto state = Json::parse(readFile(file, 40u * 1024 * 1024));
    require(state["document"].isObject(), "model source '" + name + "' has no document");
    return state["document"];
}
std::string unbase64(const std::string &in) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    std::string text = in;
    if (auto comma = text.find("base64,"); comma != std::string::npos) text = text.substr(comma + 7);   // data: URL
    std::string out;
    int bits = 0, buffer = 0;
    for (char c : text) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        const int v = value(c);
        require(v >= 0, "preview is not base64");
        buffer = (buffer << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(char((buffer >> bits) & 0xff));
        }
    }
    return out;
}
// The spec a call names: an inline "pack" object, else the saved models/packs/<id>.pack.json.
Json specOf(const Workspace &ws, const Json &p) {
    if (p["pack"].isObject()) return p["pack"];
    const auto id = p.getStr("id");
    require(!id.empty(), "pass id of a saved pack or an inline pack object");
    return Json::parse(readFile(packFile(ws, id), 1024 * 1024));
}
} // namespace

void registerModelingPackOps(Workspace &ws) {
    const auto schema = Json::parse(
        R"({"type":"object","properties":{"id":{"type":"string"},"pack":{"type":"object"},"previews":{"type":"object"},"repo":{"type":"string"},"confirm":{"type":"string"},"dryRun":{"type":"boolean"}}})");
    ws.registerOp({"modeling_pack_list",
        "List the asset pack definitions of the open project (models/packs/<id>.pack.json): id, version, title, models and "
        "whether an export exists in Builds/packages/models/<id>/.",
        schema, [&ws](const Json &) {
            auto r = Json::object(), packs = Json::array();
            const auto dir = projectRoot(ws) / "models" / "packs";
            std::vector<fs::path> files;
            if (fs::is_directory(dir))
                for (auto &e : fs::directory_iterator(dir))
                    if (e.is_regular_file() && e.path().string().size() > 10 &&
                        e.path().filename().string().ends_with(".pack.json"))
                        files.push_back(e.path());
            std::sort(files.begin(), files.end());
            for (auto &f : files) {
                auto entry = Json::object();
                try {
                    auto spec = Json::parse(readFile(f, 1024 * 1024));
                    entry.set("id", spec["id"]);
                    entry.set("version", Json::string(spec.getStr("version", "1.0.0")));
                    entry.set("title", spec["title"]);
                    entry.set("models", Json::number(int64_t(spec["models"].size())));
                    entry.set("exported", Json::fromBool(fs::is_regular_file(exportDir(ws, spec.getStr("id")) / "aiverse.package.json")));
                } catch (const std::exception &e) {
                    entry.set("file", Json::string(f.filename().string()));
                    entry.set("error", Json::string(e.what()));
                }
                packs.push(entry);
            }
            r.set("packs", packs);
            return r;
        }});
    ws.registerOp({"modeling_pack_get",
        "Read a saved asset pack definition (models/packs/<id>.pack.json) with its defaults filled in (spec).",
        schema, [&ws](const Json &p) {
            auto raw = specOf(ws, p);
            auto r = Json::object();
            r.set("pack", raw);
            r.set("spec", modeling::assetPackSpec(raw));
            return r;
        }});
    ws.registerOp({"modeling_pack_save",
        "Validate and save an asset pack definition to models/packs/<id>.pack.json. pack: {id, version, title, summary, "
        "description (+ -ru, -de, ... translations), license (MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, Zlib, CC0-1.0, "
        "CC-BY-4.0, OFL-1.1), authors, homepage, tags, dependencies, mount, models [{name, title, title-ru}], lod "
        "({levels:[{ratio,maxPixels}]} for documents without their own chain, or false), includeSources, thumbnails}. "
        "Every model must exist in models/source/.",
        schema, [&ws](const Json &p) {
            require(p["pack"].isObject(), "pack object is required");
            const auto spec = modeling::assetPackSpec(p["pack"]);
            for (const auto &m : spec["models"].items()) modelDocument(ws, m.getStr("name"));
            const auto file = packFile(ws, spec.getStr("id"));
            writeFile(file, p["pack"].dump(2) + "\n");
            auto r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("path", Json::string(ws.relative(file.string())));
            r.set("spec", spec);
            return r;
        }});
    ws.registerOp({"modeling_pack_export",
        "Build a catalog asset pack (AIVERSE-PACKAGES category models, schema 2) from a saved pack (id) or an inline pack: "
        "every model is built and exported as GLB with its LOD chain, plus catalog.json (triangles per LOD, bounds, "
        "document hashes), editable sources, thumbnails, preview.jpg contact sheet, README.md and aiverse.package.json, "
        "written to Builds/packages/models/<id>/ (replaced). previews: optional {modelName: base64 PNG/JPEG} of real "
        "engine frames (Studio passes modeling_preview frames); models without one get an offline thumbnail. Writes "
        "nothing outside that folder and publishes nothing.",
        schema, [&ws](const Json &p) {
            const auto raw = specOf(ws, p);
            const auto spec = modeling::assetPackSpec(raw);
            std::vector<modeling::AssetPackInput> inputs;
            for (const auto &m : spec["models"].items()) {
                modeling::AssetPackInput in;
                in.name = m.getStr("name");
                in.document = modelDocument(ws, in.name);
                if (p["previews"].isObject() && p["previews"][in.name].isString())
                    in.previewImage = unbase64(p["previews"].getStr(in.name));
                inputs.push_back(std::move(in));
            }
            auto pack = modeling::buildAssetPack(raw, inputs);
            const auto dir = exportDir(ws, spec.getStr("id"));
            const auto staging = fs::path(dir.string() + ".writing");
            std::error_code ec;
            fs::remove_all(staging, ec);
            for (const auto &f : pack.files) writeFile(staging / fs::path(f.path), f.bytes);
            fs::remove_all(dir, ec);
            fs::create_directories(dir.parent_path());
            fs::rename(staging, dir);
            auto r = pack.report;
            r.set("path", Json::string(ws.relative(dir.string())));
            r.set("manifest", pack.manifest);
            auto files = Json::array();
            for (const auto &f : pack.files) files.push(Json::string(f.path));
            r.set("fileList", files);
            return r;
        }});
    ws.registerOp({"modeling_pack_publish",
        "Publish an exported asset pack (Builds/packages/models/<id>/) to the package catalog as a pull request to "
        "AIVERSE-PACKAGES (repo, default chromealex/AIVERSE-PACKAGES; a fork is used when you are not its owner). "
        "Needs the user's confirmation: a call without confirm only checks the folder and returns the summary "
        "(files, sizes, target folder, branch) and a confirm token; show that summary to the user and call again with "
        "confirm set to the token ONLY after the user explicitly agreed. dryRun:true clones the catalog, runs its "
        "check and commits locally without pushing. Needs git and the gh CLI signed in.",
        schema, [&ws](const Json &p) {
            const auto id = p.getStr("id");
            const auto dir = exportDir(ws, id);
            require(fs::is_regular_file(dir / "aiverse.package.json"), "export the pack first (modeling_pack_export)");
            std::vector<std::string> args{"--package", dir.string()};
            if (p.has("repo")) { args.push_back("--repo"); args.push_back(p.getStr("repo")); }
            if (p.getBool("dryRun")) args.push_back("--dry-run");
            if (p.has("confirm")) { args.push_back("--confirm"); args.push_back(p.getStr("confirm")); }
            else args.push_back("--plan");
            return runPythonJsonTool(ws.engineDir, "tools/pkg/publish_package.py", args);
        }});
}
} // namespace aiverse::editor
