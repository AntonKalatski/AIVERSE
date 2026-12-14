// Modeling asset packs (docs/modeling-packages.md): spec validation, package layout in the catalog's own format
// (schema 2, category models, as models/terraweave-rocks of AIVERSE-PACKAGES), LOD triangle counts, GLB round trip,
// previews (offline thumbnails and supplied engine frames), and the MCP operations modeling_pack_save / list / get /
// export / publish (plan only: publication needs the user's confirmation token).
// Usage: aiverse_modeling_pack_tests <examples/modeling/scripts> <engine root> [dump dir]
#include <aiverselib/modeling/AssetPack.h>
#include "apps/editor/core/ModelingOps.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
namespace fs = std::filesystem;
int checks = 0;
void check(bool b, const std::string &s) {
    ++checks;
    if (!b) throw std::runtime_error(s);
}
template <class F> void rejects(F f, const std::string &s) {
    bool threw = false;
    try { f(); } catch (const std::exception &) { threw = true; }
    check(threw, "rejected: " + s);
}
std::string slurp(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
// JPEG SOF0 width/height
std::pair<int, int> jpegSize(const std::string &j) {
    for (size_t i = 2; i + 9 < j.size();) {
        if (uint8_t(j[i]) != 0xFF) return {0, 0};
        const uint8_t marker = uint8_t(j[i + 1]);
        const size_t len = (uint8_t(j[i + 2]) << 8) | uint8_t(j[i + 3]);
        if (marker == 0xC0 || marker == 0xC2)
            return {(uint8_t(j[i + 7]) << 8) | uint8_t(j[i + 8]), (uint8_t(j[i + 5]) << 8) | uint8_t(j[i + 6])};
        i += 2 + len;
    }
    return {0, 0};
}
const AssetPackFile *fileOf(const AssetPack &p, const std::string &path) {
    for (auto &f : p.files)
        if (f.path == path) return &f;
    return nullptr;
}

int main(int argc, char **argv) {
    try {
        if (argc < 3) throw std::runtime_error("usage: aiverse_modeling_pack_tests <examples dir> <engine root> [dump]");
        const fs::path examples = argv[1], engine = argv[2];
        const fs::path dump = argc > 3 ? fs::path(argv[3]) : fs::path();
        std::vector<AssetPackInput> inputs;
        for (auto name : {"crate", "barrel", "chair", "lamp"}) {
            AssetPackInput in;
            in.name = name;
            in.document = runModelingScript(slurp(examples / (std::string(name) + ".lua")));
            inputs.push_back(in);
        }
        auto spec = Json::parse(R"({"id":"tavern-props","title":"Tavern props","title-ru":"Реквизит таверны",
            "summary":"Four props made in the modeling library.","summary-ru":"Четыре предмета из библиотеки моделирования.",
            "license":"CC0-1.0","authors":["Test Author"],"tags":["props","wood"],
            "models":[{"name":"crate","title":"Crate","title-ru":"Ящик"},"barrel",{"name":"chair"},{"name":"lamp","title":"Lamp"}]})");

        // --- spec validation
        auto s = assetPackSpec(spec);
        check(s.getStr("version") == "1.0.0" && s.getStr("minEngine") == "4.1.0", "defaults: version and minEngine");
        check(s.getStr("mount") == "models/tavern-props", "default mount");
        check(s["lod"]["levels"].size() == 2 && s.getBool("includeSources") && s.getBool("thumbnails"), "default lod/sources");
        check(s["models"][1].getStr("title") == "barrel", "title defaults to the name");
        check(s["tags"].size() == 3 && s["tags"][2].str() == "modeling", "modeling tag added once");
        auto bad = [&](const char *key, Json value) {
            auto b = spec;
            b.set(key, value);
            rejects([&] { assetPackSpec(b); }, key);
        };
        bad("id", Json::string("Tavern"));
        bad("id", Json::string("-x"));
        bad("version", Json::string("1.0"));
        bad("license", Json::string("GPL-3.0"));
        bad("summary", Json::string(std::string(241, 'a')));
        bad("summary-ru", Json::string(std::string(241, 'a')));
        bad("title-xx", Json::string("?"));
        bad("mount", Json::string("../escape"));
        bad("mount", Json::string("/abs"));
        bad("authors", Json::parse(R"(["AIVERSE"])"));
        bad("homepage", Json::string("http://insecure"));
        bad("models", Json::parse(R"([])"));
        bad("models", Json::parse(R"(["a","a"])"));
        bad("models", Json::parse(R"(["../x"])"));
        bad("dependencies", Json::parse(R"({"Bad Id":"^1"})"));
        {   // Cyrillic summary of 240 characters is fine (characters, not bytes)
            auto b = spec;
            std::string cyr;
            for (int i = 0; i < 240; ++i) cyr += "я";
            b.set("summary-ru", Json::string(cyr));
            assetPackSpec(b);
            check(true, "utf-8 summary counted in characters");
        }

        {   // the shipped example pack is valid and lists the example models
            auto example = Json::parse(slurp(examples.parent_path() / "packs" / "tavern-props.pack.json"));
            auto es = assetPackSpec(example);
            check(es["models"].size() == 4 && es.getStr("license") == "CC0-1.0", "example pack spec");
            for (const auto &m : es["models"].items())
                check(fs::is_regular_file(examples / (m.getStr("name") + ".lua")), "example model script " + m.getStr("name"));
        }

        // --- build the pack
        auto pack = buildAssetPack(spec, inputs);
        const auto &m = pack.manifest;
        check(m.getInt("schema") == 2 && m.getStr("kind") == "content" && m.getStr("category") == "models", "manifest kind");
        check(m.getStr("id") == "tavern-props" && m.getStr("title-ru") == "Реквизит таверны", "manifest texts");
        check(m["install"].getStr("mount") == "models/tavern-props", "install.mount");
        check(m["provides"]["models"].size() == 4 && m["provides"]["models"][0].str() == "crate.glb", "provides.models");
        check(m["viewer"].getStr("kind") == "models" && m["viewer"]["items"].size() == 4, "viewer items");
        check(m["viewer"]["items"][0].getStr("title-ru") == "Ящик", "viewer translations");
        check(m["previews"].size() == 1 && m["previews"][0].str() == "preview.jpg", "previews");
        check(!m.has("official") && !m.has("archive"), "no official flag, no archive");
        // only keys the catalog accepts (tools/catalog.py ALLOWED)
        const std::set<std::string> allowed{"schema", "id", "version", "kind", "category", "title", "summary", "description",
            "license", "minEngine", "authors", "homepage", "tags", "provides", "dependencies", "install", "previews", "viewer"};
        for (const auto &[k, v] : m.members()) {
            const auto head = k.substr(0, k.find('-'));
            check(allowed.count(k) || ((head == "title" || head == "summary" || head == "description") && k != head), "allowed key " + k);
        }
        for (auto path : {"aiverse.package.json", "README.md", "preview.jpg", "files/catalog.json", "files/crate.glb",
                          "files/barrel.glb", "files/source/crate.model.json", "files/thumbnails/lamp.jpg"})
            check(fileOf(pack, path) != nullptr, std::string("file ") + path);
        check(Json::parse(fileOf(pack, "aiverse.package.json")->bytes) == m, "manifest file equals manifest");
        for (size_t i = 1; i < pack.files.size(); ++i) check(pack.files[i - 1].path < pack.files[i].path, "files sorted");
        // catalog.json: LOD triangle counts decrease, bounds present, source fingerprints
        const auto catalog = Json::parse(fileOf(pack, "files/catalog.json")->bytes);
        check(catalog["models"].size() == 4 && catalog.getStr("package") == "tavern-props", "catalog models");
        for (const auto &e : catalog["models"].items()) {
            const auto &t = e["triangles"];
            check(t.size() == 3, "three LOD levels for " + e.getStr("name"));
            check(t[0].integer() > 0 && t[1].integer() <= t[0].integer() && t[2].integer() <= t[1].integer(), "LODs coarser: " + e.getStr("name"));
            check(e["lodMaxPixels"].size() == 2, "LOD thresholds");
            check(e["bounds"]["min"].size() == 3 && e.getStr("documentHash").size() == 16, "bounds and hash");
        }
        check(catalog.getStr("previewSource") == "cpu", "offline previews when no engine frames");
        // the source document is the original (LOD chain added only to the export)
        check(Json::parse(fileOf(pack, "files/source/crate.model.json")->bytes) == inputs[0].document, "editable source kept as authored");
        // GLB round trip carries the LOD meshes
        const auto &glb = fileOf(pack, "files/crate.glb")->bytes;
        auto loaded = loadModel("crate.glb", [&](const std::string &, std::string &b) { b = glb; return true; });
        size_t lodMeshes = 0;
        for (const auto &mesh : loaded->meshes) lodMeshes += mesh.lods.size();
        check(lodMeshes > 0, "GLB reloads with LOD levels");
        check(glb.find("aiverseLods") != std::string::npos, "extras.aiverseLods in GLB");
        // previews: contact sheet in the catalog's limits, thumbnails 256 px
        const auto &preview = fileOf(pack, "preview.jpg")->bytes;
        const auto [pw, ph] = jpegSize(preview);
        check(pw == 1280 && ph > 0 && preview.size() <= 1024 * 1024, "preview 1280 px wide, under 1 MB");
        check(jpegSize(fileOf(pack, "files/thumbnails/crate.jpg")->bytes) == std::make_pair(256, 256), "thumbnail 256 px");
        // README names the install command and every model
        const auto &readme = fileOf(pack, "README.md")->bytes;
        check(readme.find("aiverse_pkg.py add tavern-props") != std::string::npos && readme.find("| Crate |") != std::string::npos, "README");
        check(pack.report.getInt("models") == 4 && pack.report.getInt("triangles") > 0, "report");
        // deterministic: same input, same bytes
        auto again = buildAssetPack(spec, inputs);
        check(again.files.size() == pack.files.size(), "same file count");
        for (size_t i = 0; i < pack.files.size(); ++i) check(again.files[i].bytes == pack.files[i].bytes, "deterministic " + pack.files[i].path);

        {   // describeModel warnings reach the report as "<name>: <warning>" (a box lifted off y = 0)
            AssetPackInput lifted;
            lifted.name = "floater";
            lifted.document = Json::parse(R"({"version":1,"parameters":{},"materials":[{"id":"default","color":[0.8,0.5,0.2,1]}],
                "clips":[],"skins":[],"graph":null,
                "nodes":[{"id":"floater","geometry":{"kind":"box","size":[1,1,1]},"translation":[0,2,0]}]})");
            const Json expected = describeModel(*build(lifted.document).model);
            check(expected["warnings"].size() == 1, "lifted box gets one describeModel warning");
            auto liftedSpec = spec;
            liftedSpec.set("models", Json::parse(R"(["floater"])"));
            const auto lp = buildAssetPack(liftedSpec, {lifted});
            const auto &w = lp.report["warnings"];
            check(w.size() == 1 && w[0].str() == "floater: " + expected["warnings"][0].str(), "pack reports the model warning");
        }

        // --- thumbnail draws the model (pixels differ from the backdrop) and frames it
        {
            auto built = build(inputs[0].document);
            auto rgb = renderThumbnail(*built.model, 64, 64, .65f, .4f);
            size_t drawn = 0;
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x) {
                    const uint8_t *px = &rgb[(size_t(y) * 64 + size_t(x)) * 3];
                    const int expected = int((.93f - .13f * float(y * 2) / 127.f) * 255.f);
                    if (std::abs(int(px[0]) - expected) > 12 || std::abs(int(px[2]) - int(px[0])) > 12) ++drawn;
                }
            check(drawn > 64 * 64 / 10 && drawn < 64 * 64 * 9 / 10, "thumbnail covers 10..90 % of the frame");
            // corners stay backdrop (framing leaves a margin)
            check(std::abs(int(rgb[0]) - int(rgb[2])) < 6, "corner is backdrop");
        }

        // --- supplied engine frames are used for the preview
        {
            auto withFrames = inputs;
            std::vector<uint8_t> red(32 * 32 * 3);
            for (size_t i = 0; i < red.size(); i += 3) { red[i] = 220; red[i + 1] = 30; red[i + 2] = 30; }
            for (auto &in : withFrames) in.previewImage = encodeJpeg(red, 32, 32, 90);
            auto p = buildAssetPack(spec, withFrames);
            check(Json::parse(fileOf(p, "files/catalog.json")->bytes).getStr("previewSource") == "engine", "engine frames");
            check(p.report.getStr("previewSource") == "engine", "report previewSource");
        }

        // --- no LOD and no sources
        {
            auto b = spec;
            b.set("lod", Json::fromBool(false));
            b.set("includeSources", Json::fromBool(false));
            b.set("thumbnails", Json::fromBool(false));
            auto p = buildAssetPack(b, inputs);
            check(fileOf(p, "files/source/crate.model.json") == nullptr && fileOf(p, "files/thumbnails/crate.jpg") == nullptr, "options");
            check(Json::parse(fileOf(p, "files/catalog.json")->bytes)["models"][0]["triangles"].size() == 1, "lod:false keeps one level");
        }
        rejects([&] { buildAssetPack(spec, {inputs[0]}); }, "document count");
        {
            auto swapped = inputs;
            std::swap(swapped[0], swapped[1]);
            rejects([&] { buildAssetPack(spec, swapped); }, "document order");
        }

        // --- MCP operations on a project
        auto root = fs::temp_directory_path() / "aiverse-modeling-pack-test";
        fs::remove_all(root);
        fs::create_directories(root / "models" / "source");
        for (auto &in : inputs) {
            auto state = Json::object();
            state.set("revision", Json::number(int64_t(1)));
            state.set("document", in.document);
            std::ofstream(root / "models" / "source" / (in.name + ".model.json")) << state.dump(2);
        }
        editor::Workspace ws;
        ws.project.dir = root.string();
        ws.engineDir = engine.string();
        auto call = [&](const char *op, Json p) {
            auto r = ws.call(op, p);
            if (r.has("error")) throw std::runtime_error(std::string(op) + ": " + r.getStr("error"));
            return r;
        };
        auto q = Json::object();
        q.set("pack", spec);
        auto saved = call("modeling_pack_save", q);
        check(saved.getStr("path") == "models/packs/tavern-props.pack.json", "pack saved");
        auto missing = spec;
        missing.set("models", Json::parse(R"(["crate","nope"])"));
        q.set("pack", missing);
        check(ws.call("modeling_pack_save", q).has("error"), "missing model source rejected");
        auto list = call("modeling_pack_list", Json::object());
        check(list["packs"].size() == 1 && !list["packs"][0].getBool("exported"), "pack listed, not exported");
        auto byId = Json::object();
        byId.set("id", Json::string("tavern-props"));
        check(call("modeling_pack_get", byId)["spec"].getStr("license") == "CC0-1.0", "pack get");
        check(ws.call("modeling_pack_publish", byId).has("error"), "publish needs an export first");
        auto exported = call("modeling_pack_export", byId);
        check(exported.getStr("path") == "Builds/packages/models/tavern-props", "export path");
        const auto out = root / "Builds" / "packages" / "models" / "tavern-props";
        check(fs::is_regular_file(out / "aiverse.package.json") && fs::is_regular_file(out / "files" / "crate.glb"), "export files written");
        check(!fs::exists(out.string() + ".writing"), "staging folder removed");
        check(call("modeling_pack_list", Json::object())["packs"][0].getBool("exported"), "export listed");
        // publication: a call without confirm only plans and asks for confirmation
        auto planned = call("modeling_pack_publish", byId);
        check(planned.getBool("needsConfirmation") && planned.getStr("confirm").size() == 16, "publish plan asks for confirmation");
        check(planned.getStr("target") == "models/tavern-props" && planned.getStr("branch") == "pack/tavern-props-1.0.0", "publish target");
        auto wrong = byId;
        wrong.set("confirm", Json::string("0000000000000000"));
        wrong.set("dryRun", Json::fromBool(true));
        check(ws.call("modeling_pack_publish", wrong).has("error"), "wrong confirmation token refused");
        if (!dump.empty()) {
            fs::create_directories(dump);
            fs::copy(out, dump / "tavern-props", fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        }
        fs::remove_all(root);
        std::cout << "modeling asset pack: " << checks << " checks passed\n";
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
