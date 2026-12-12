// aiverse_scene_check: offline check of a renderbench scene recipe (scene.json), every problem in one pass.
//   aiverse_scene_check <scene.json> [--profile baseline|hdr|full|low] [--json]
//   aiverse_scene_check --reference            (prints docs/renderbench-scene-reference.md)
// Exit code: 0 no errors (warnings allowed), 1 errors, 2 usage or unreadable file.
#include "apps/renderbench/RecipeCheck.h"
#include <cstdio>
#include <fstream>
#include <sstream>

int main(int argc, char** argv) {
    using namespace aiverse;
    std::string path, profile;
    bool json = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--reference") { std::fputs(bench::recipeReferenceMarkdown().c_str(), stdout); return 0; }
        if (a == "--json") json = true;
        else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        else if (a.rfind("--", 0) == 0 || !path.empty()) {
            std::fprintf(stderr, "usage: aiverse_scene_check <scene.json> [--profile baseline|hdr|full|low] [--json] | --reference\n");
            return 2;
        } else path = a;
    }
    if (path.empty()) { std::fprintf(stderr, "usage: aiverse_scene_check <scene.json> [--profile p] [--json] | --reference\n"); return 2; }
    std::ifstream f(path);
    if (!f) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); return 2; }
    std::stringstream text; text << f.rdbuf();
    Json recipe;
    try { recipe = Json::parse(text.str()); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s: invalid JSON: %s\n", path.c_str(), e.what()); return 1; }
    if (profile.empty()) {   // the web default: the recipe's webProfile when valid (an invalid one is reported), else hdr
        profile = recipe.getStr("webProfile", "hdr");
        if (profile != "baseline" && profile != "hdr" && profile != "full" && profile != "low") profile = "hdr";
    }
    const auto issues = bench::checkRecipe(recipe, profile);
    size_t errors = 0;
    for (const auto& i : issues) errors += i.error ? 1 : 0;
    if (json) {
        Json list = Json::array();
        for (const auto& i : issues) {
            Json o = Json::object();
            o.set("severity", Json::string(i.error ? "error" : "warning"));
            o.set("path", Json::string(i.path)); o.set("message", Json::string(i.message));
            list.push(o);
        }
        Json r = Json::object();
        r.set("profile", Json::string(profile)); r.set("errors", Json::number(int64_t(errors)));
        r.set("warnings", Json::number(int64_t(issues.size() - errors))); r.set("issues", list);
        std::printf("%s\n", r.dump().c_str());
    } else {
        for (const auto& i : issues)
            std::printf("%s: %s %s%s%s\n", path.c_str(), i.error ? "error" : "warning", i.path.c_str(), i.path.empty() ? "" : ": ", i.message.c_str());
        std::printf("%zu error(s), %zu warning(s) for profile %s\n", errors, issues.size() - errors, profile.c_str());
    }
    return errors ? 1 : 0;
}
