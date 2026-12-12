// MCP operations for model from a picture and 3D text / logos (docs/modeling.md):
//   modeling_view       headless render of a model from a named view, optionally compared with a picture
//   modeling_reference  silhouette of a picture: proportions, width profile, ready outline contours and lathe profile
//   modeling_outline    size / regions / bevel / warnings of a text, svg or outline geometry, and the built-in fonts
// All three run without a graphics device (aiversemcp, CLI, Studio).
#include "ModelingImageOps.h"
#include "BrandingOps.h"
#include <aiverselib/modeling/ImageMatch.h>
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/Outline.h>
#include <filesystem>
#include <fstream>
namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
using modeling::require;

std::string decodeBase64(const std::string& text) {
    std::string out;
    int value = 0, bits = -8;
    for (char ch : text) {
        int c;
        if (ch >= 'A' && ch <= 'Z') c = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') c = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') c = ch - '0' + 52;
        else if (ch == '+' || ch == '-') c = 62;
        else if (ch == '/' || ch == '_') c = 63;
        else if (ch == '=' || ch == '\n' || ch == '\r' || ch == ' ') continue;
        else throw std::runtime_error("picture: invalid base64");
        value = (value << 6) | c;
        bits += 6;
        if (bits >= 0) {
            out.push_back(char((value >> bits) & 0xff));
            bits -= 8;
        }
    }
    return out;
}

fs::path projectFile(const Workspace& ws, const std::string& relative) {
    require(!ws.project.dir.empty(), "open a project first");
    require(!relative.empty() && relative.size() <= 256 && relative.find("..") == std::string::npos, "path must be project-relative");
    const auto root = fs::weakly_canonical(ws.project.dir);
    const auto file = fs::weakly_canonical(root / relative);
    const auto rel = file.lexically_relative(root);
    require(!rel.empty() && *rel.begin() != "..", "path escapes the project");
    require(fs::is_regular_file(file), "'" + relative + "' not found in the project");
    require(fs::file_size(file) <= (48u << 20), "'" + relative + "' is larger than 48 MiB");
    return file;
}

// Picture from "picture" (base64 PNG/JPEG, optionally a data: URL) or "picturePath" (project-relative).
bool loadPicture(const Workspace& ws, const Json& p, std::vector<uint8_t>& rgba, int& w, int& h) {
    std::string bytes;
    if (p["picture"].isString()) {
        std::string text = p.getStr("picture");
        if (text.rfind("data:", 0) == 0) text = text.substr(std::min(text.size(), text.find(',') + 1));
        require(text.size() <= (64u << 20), "picture is larger than 48 MiB");
        bytes = decodeBase64(text);
    } else if (p["picturePath"].isString()) {
        std::ifstream f(projectFile(ws, p.getStr("picturePath")), std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    } else {
        return false;
    }
    std::string error;
    require(modeling::decodeReferenceImage(bytes, rgba, w, h, error), error);
    return true;
}

Json documentOf(Workspace& ws, const Json& p, Json& revision) {
    if (p["document"].isObject()) return p["document"];
    auto state = ws.call("modeling_get", p);
    require(!state.has("error"), state.getStr("error", "model not found"));
    revision = state["revision"];
    return state["document"];
}

Json silhouetteOptions(const Json& p) {
    auto o = Json::object();
    for (const char* k : {"mode", "background", "threshold", "minArea", "keepLargest", "fillHoles"})
        if (p.has(k)) o.set(k, p[k]);
    return o;
}

Json pngJson(const std::vector<uint8_t>& rgba, int w, int h) { return Json::string(base64Encode(modeling::encodeRgbaPng(rgba, w, h))); }
} // namespace

void registerModelingImageOps(Workspace& ws) {
    auto schema = Json::parse(R"J({"type":"object","properties":{
        "name":{"type":"string"},"document":{"type":"object"},"parameters":{"type":"object"},
        "view":{"type":"string","enum":["front","back","left","right","top","bottom","iso","custom"]},
        "yaw":{"type":"number"},"pitch":{"type":"number"},"projection":{"type":"string","enum":["ortho","perspective"]},
        "fov":{"type":"number"},"width":{"type":"integer"},"height":{"type":"integer"},"margin":{"type":"number"},"outline":{"type":"boolean"},
        "picture":{"type":"string","description":"base64 PNG/JPEG (or a data: URL)"},"picturePath":{"type":"string","description":"project-relative PNG/JPEG"},
        "fit":{"type":"string","enum":["height","width","stretch"]},"bands":{"type":"integer"},
        "mode":{"type":"string","enum":["auto","alpha","color"]},"background":{"type":"array"},"threshold":{"type":"integer"},
        "minArea":{"type":"number"},"keepLargest":{"type":"boolean"},"fillHoles":{"type":"boolean"},
        "tolerance":{"type":"number"},"samples":{"type":"integer"},"geometry":{"type":"object"}}})J");
    ws.registerOp({"modeling_view",
                   "Render a model (name or document) from a view (front/back/left/right/top/bottom orthographic, iso or yaw/pitch "
                   "perspective) without a GPU; with picture/picturePath also compare silhouettes: IoU, scale hints, per-band widths "
                   "in metres and a red (picture only) / blue (model only) overlay.",
                   schema, [&ws](const Json& p) {
                       Json revision;
                       Json doc = documentOf(ws, p, revision);
                       modeling::setModelingProjectRoot(ws.project.dir);
                       if (p["parameters"].isObject())
                           for (auto& [k, v] : p["parameters"].members()) doc.member("parameters").set(k, v);
                       const auto spec = modeling::viewSpec(p);
                       auto built = modeling::build(doc);
                       const auto view = modeling::renderView(*built.model, spec);
                       auto r = Json::object();
                       if (!revision.isNull()) r.set("revision", revision);
                       r.set("camera", view.camera);
                       auto size = Json::array();
                       for (float c : {view.high.x - view.low.x, view.high.y - view.low.y, view.high.z - view.low.z}) size.push(Json::number(double(c), 4));
                       r.set("size", size);
                       r.set("width", Json::number(int64_t(spec.width)));
                       r.set("height", Json::number(int64_t(spec.height)));
                       r.set("png_base64", pngJson(view.rgba, spec.width, spec.height));
                       std::vector<uint8_t> rgba;
                       int w = 0, h = 0;
                       if (loadPicture(ws, p, rgba, w, h)) {
                           const auto picture = modeling::extractSilhouette(rgba, w, h, silhouetteOptions(p));
                           auto options = Json::object();
                           options.set("fit", Json::string(p.getStr("fit", "height")));
                           if (p.has("bands")) options.set("bands", p["bands"]);
                           std::vector<uint8_t> overlay;
                           r.set("match", modeling::matchSilhouettes(view, picture, options, &overlay));
                           r.set("silhouette", modeling::silhouetteSummary(picture));
                           if (!overlay.empty()) r.set("overlay_png_base64", pngJson(overlay, spec.width, spec.height));
                       }
                       return r;
                   }});
    ws.registerOp({"modeling_reference",
                   "Read a picture's silhouette (transparent or plain background): box, aspect, width profile, notes, a mask preview, "
                   "outline contours in metres (scaled to height) for geometry kind \"outline\", and a lathe profile for kind \"lathe\".",
                   schema, [&ws](const Json& p) {
                       std::vector<uint8_t> rgba;
                       int w = 0, h = 0;
                       require(loadPicture(ws, p, rgba, w, h), "picture (base64) or picturePath is required");
                       const auto picture = modeling::extractSilhouette(rgba, w, h, silhouetteOptions(p));
                       auto r = modeling::silhouetteSummary(picture);
                       r.set("mask_png_base64", pngJson(modeling::maskImage(picture), w, h));
                       if (!picture.pixels) return r;
                       const float height = modeling::number(p["height"], 1, "height");
                       const float tolerance = modeling::number(p["tolerance"], 1.5f, "tolerance");
                       auto outline = Json::object();
                       outline.set("kind", Json::string("outline"));
                       outline.set("depth", Json::number(double(height) * .1, 4));
                       outline.set("contours", modeling::silhouetteContours(picture, height, tolerance));
                       r.set("outline", outline);
                       auto lathe = Json::object();
                       lathe.set("kind", Json::string("lathe"));
                       lathe.set("segments", Json::number(int64_t(48)));
                       lathe.set("profile", modeling::latheProfile(picture, height, int(p.getInt("samples", 32))));
                       r.set("lathe", lathe);
                       return r;
                   }});
    ws.registerOp({"modeling_outline",
                   "Check a text / svg / outline geometry before adding it (size, regions, holes, points, triangles, applied bevel, "
                   "warnings such as missing glyphs or skipped SVG elements); always lists the built-in fonts.",
                   schema, [&ws](const Json& p) {
                       modeling::setModelingProjectRoot(ws.project.dir);
                       auto r = Json::object();
                       if (p["geometry"].isObject()) r = modeling::outlineInfo(p["geometry"]);
                       r.set("fonts", modeling::builtinFonts());
                       return r;
                   }});
}
} // namespace aiverse::editor
