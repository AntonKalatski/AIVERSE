// MCP operations of model from a picture and 3D text / logos: modeling_view, modeling_reference, modeling_outline, and
// text geometry with a project font through modeling_edit / modeling_describe. argv[1]: engine source root (fonts).
#include "apps/editor/core/BrandingOps.h"
#include "apps/editor/core/ModelingOps.h"
#include <aiverselib/modeling/ImageMatch.h>
#include <aiverselib/modeling/Modeling.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
static int checks = 0;
static void check(bool b, const std::string &s) {
    ++checks;
    if (!b) throw std::runtime_error(s);
}
int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    require(argc > 1, "usage: aiverse_modeling_image_text_mcp_tests <engine source root>");
    const fs::path source = argv[1];
    const auto root = fs::temp_directory_path() / "aiverse-modeling-image-text-mcp";
    try {
        fs::remove_all(root);
        fs::create_directories(root / "fonts");
        fs::create_directories(root / "references");
        fs::copy_file(source / "third_party/fonts/inter/Inter-Regular.ttf", root / "fonts/Brand.ttf");
        editor::Workspace ws;
        ws.project.dir = root.string();
        auto call = [&](const char *op, Json p) {
            auto r = ws.call(op, p);
            if (r.has("error")) throw std::runtime_error(std::string(op) + ": " + r.getStr("error"));
            return r;
        };
        // text with a project font, through the authoring transaction
        auto p = Json::parse(R"({"name":"sign"})");
        auto state = call("modeling_create", p);
        p.set("expectedRevision", state["revision"]);
        p.set("commands", Json::parse(R"([{"op":"put","collection":"nodes","id":"board","value":{"geometry":{"kind":"bevelBox","size":[1.2,0.4,0.05],"bevel":0.01},"translation":[0,0.2,0]}},)"
                                      R"({"op":"put","collection":"nodes","id":"label","value":{"translation":[0,0.12,0.025],"geometry":{"kind":"text","text":"OPEN","font":"fonts/Brand.ttf","size":0.16,"depth":0.02,"bevel":0.002}}}])"));
        state = call("modeling_edit", p);
        auto described = call("modeling_describe", Json::parse(R"({"name":"sign"})"));
        check(described.dump(-1).find("label") != std::string::npos, "text node built with the project font");
        // checking a geometry before adding it
        auto info = call("modeling_outline", Json::parse(R"({"geometry":{"kind":"text","text":"OPEN","font":"fonts/Brand.ttf","size":0.16,"depth":0.02}})"));
        check(info["regions"].integer() == 4 && info["holes"].integer() == 2 && info["fonts"].size() == 2, "modeling_outline: " + info.dump(-1));
        check(ws.call("modeling_outline", Json::parse(R"({"geometry":{"kind":"text","text":"x","font":"fonts/../../x.ttf"}})")).has("error"), "font path escape rejected");
        // headless view, then compare with a picture rendered from the model itself (perfect match)
        auto view = call("modeling_view", Json::parse(R"({"name":"sign","view":"front","width":256})"));
        check(view["png_base64"].str().size() > 1000 && view["camera"].getStr("screenUp") == "+Y" && view["revision"].integer() == 2, "modeling_view");
        const auto png = view["png_base64"].str();
        auto compared = Json::parse(R"({"name":"sign","view":"front","width":256})");
        compared.set("picture", Json::string(png));
        auto match = call("modeling_view", compared);
        check(match["match"]["iou"].toDouble() > .97 && match["overlay_png_base64"].str().size() > 1000, "self picture matches: " + match["match"].dump(-1));
        // picture from a project file: a wider box than the board
        {
            std::vector<uint8_t> rgba(200 * 100 * 4, 255);
            for (int y = 20; y < 80; ++y)
                for (int x = 10; x < 190; ++x) {
                    uint8_t *px = &rgba[(size_t(y) * 200 + size_t(x)) * 4];
                    px[0] = 30, px[1] = 30, px[2] = 30;
                }
            const auto bytes = encodeRgbaPng(rgba, 200, 100);
            std::ofstream(root / "references/board.png", std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
        }
        auto fromFile = Json::parse(R"({"name":"sign","view":"front","width":256,"picturePath":"references/board.png"})");
        match = call("modeling_view", fromFile);
        check(std::abs(match["match"]["scale"]["right"].toDouble() - 1) < .05 && match["match"]["iou"].toDouble() > .9, "3:1 picture matches the 3:1 board: " + match["match"].dump(-1));
        check(ws.call("modeling_view", Json::parse(R"({"name":"sign","picturePath":"../outside.png"})")).has("error"), "picture path escape rejected");
        // reference: outline contours and lathe profile ready to paste
        auto ref = call("modeling_reference", Json::parse(R"({"picturePath":"references/board.png","height":0.5})"));
        check(std::abs(ref["aspect"].toDouble() - 3) < .01 && ref["outline"]["contours"].size() == 1 && ref["lathe"]["profile"].size() == 36, "modeling_reference: " + ref["aspect"].dump(-1));
        p = Json::parse(R"({"name":"sign","expectedRevision":2})");
        auto put = Json::parse(R"([{"op":"put","collection":"nodes","id":"plate","value":{}}])");
        put.at(0).member("value").set("geometry", ref["outline"]);
        p.set("commands", put);
        state = call("modeling_edit", p);
        check(state["revision"].integer() == 3, "picture outline added as a node");
        // a perspective iso view and the document form
        auto iso = Json::parse(R"({"view":"iso","width":160,"height":120})");
        iso.set("document", Json::parse(R"({"version":1,"parameters":{},"materials":[{"id":"default"}],"clips":[],"skins":[],"graph":null,"nodes":[{"id":"t","geometry":{"kind":"svg","svg":"<svg viewBox='0 0 10 10'><circle cx='5' cy='5' r='5'/></svg>","height":0.3,"depth":0.05,"bevel":0.01,"bevelProfile":"round"}}]})"));
        view = call("modeling_view", iso);
        check(view["camera"].getStr("projection") == "perspective" && !view.has("revision"), "document view");
    } catch (const std::exception &e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << "\n";
        fs::remove_all(root);
        return 1;
    }
    fs::remove_all(root);
    std::cout << "modeling image/text MCP: " << checks << " checks passed\n";
    return 0;
}
