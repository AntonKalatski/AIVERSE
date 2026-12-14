// Modeling asset packs: modeling documents -> one "models" content package of the AIVERSE-PACKAGES catalog
// (docs/modeling-packages.md). The package layout and manifest fields are the catalog's own (docs/manifest.md of
// AIVERSE-PACKAGES, the same as models/terraweave-rocks); nothing here invents a second format. The catalog's
// tools/catalog.py check stays the authority: tools/pkg/publish_package.py runs it before a pull request.
//
// GPU-TWIN: exempt — package export is offline I/O run once per pack: GLB writing, JSON and the CPU thumbnail
// fallback (renderThumbnail) used only when no engine preview frame is supplied. Nothing here runs per frame or
// feeds the simulation.
#include <aiverselib/modeling/AssetPack.h>
// Static stb_image_write copy for JPEG only: the other writers stay unreferenced, keep -Werror builds quiet.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <regex>
#include <set>

namespace aiverse::modeling {
namespace {
const char *const kLangs[] = {"ru", "zh-CN", "ja", "ko", "es", "pt-BR", "de", "fr"};
const char *const kLicenses[] = {"MIT", "BSD-2-Clause", "BSD-3-Clause", "Apache-2.0", "Zlib", "CC0-1.0", "CC-BY-4.0",
                                 "OFL-1.1"};
const char *const kMinEngine = "4.1.0";   // GLB extras.aiverseLods and pack metadata: modeling packs need 4.1.0+
constexpr size_t kMaxModels = 256;
constexpr size_t kMaxPreviewBytes = 1024 * 1024;   // catalog limit for a preview image
constexpr int kSheetWidth = 1280;                  // catalog previews are 640..2400 px wide
constexpr int kThumb = 256;

bool idOk(const std::string &id) { return std::regex_match(id, std::regex("^[a-z0-9][a-z0-9-]{1,62}$")); }
bool versionOk(const std::string &v) { return std::regex_match(v, std::regex("^\\d+\\.\\d+\\.\\d+$")); }
bool nameOk(const std::string &n) {
    return !n.empty() && n.size() <= 64 &&
           n.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}
bool relativeOk(const std::string &p) {
    if (p.empty() || p.size() > 200 || p[0] == '/' || p.find('\\') != std::string::npos || p.find(':') != std::string::npos)
        return false;
    size_t i = 0;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        const auto part = p.substr(i, j - i);
        if (part.empty() || part == "." || part == "..") return false;
        i = j + 1;
    }
    return true;
}
std::vector<std::string> textKeys(const char *key) {
    std::vector<std::string> out{key};
    for (auto l : kLangs) out.push_back(std::string(key) + "-" + l);
    return out;
}
void copyTexts(const Json &from, Json &to, const char *key) {
    for (auto &k : textKeys(key))
        if (from[k].isString() && !from.getStr(k).empty()) to.set(k, from[k]);
}
size_t utf8Length(const std::string &s) {
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

struct Bounds {
    float3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float3 hi{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool any = false;
    void add(float3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        any = true;
    }
};
Json vec(float3 v) {
    auto a = Json::array();
    a.push(Json::number(double(v.x), 4));
    a.push(Json::number(double(v.y), 4));
    a.push(Json::number(double(v.z), 4));
    return a;
}

// Triangles of LOD level k (0 = full mesh) summed over visible nodes; nodes without that level count their
// coarsest available mesh, exactly what runtime selection would draw.
int64_t lodTriangles(const Model &model, size_t level) {
    int64_t total = 0;
    for (const auto &node : model.nodes) {
        if (node.mesh < 0) continue;
        const auto &mesh = model.meshes[size_t(node.mesh)];
        const MeshDef *use = &mesh;
        if (level > 0 && !mesh.lods.empty()) {
            const auto &lod = mesh.lods[std::min(level, mesh.lods.size()) - 1];
            if (lod.mesh >= 0 && size_t(lod.mesh) < model.meshes.size()) use = &model.meshes[size_t(lod.mesh)];
        }
        for (const auto &p : use->primitives) total += p.indexCount / 3;
    }
    return total;
}
size_t lodLevels(const Model &model) {
    size_t n = 0;
    for (const auto &node : model.nodes)
        if (node.mesh >= 0) n = std::max(n, model.meshes[size_t(node.mesh)].lods.size());
    return n;
}

// Bilinear resample of RGBA8 or RGB8 into an RGB8 tile, centre-cropped to the tile aspect.
void blitScaled(const uint8_t *src, int sw, int sh, int channels, std::vector<uint8_t> &dst, int dw, int dx0, int dy0,
                int tw, int th) {
    const float tileAspect = float(tw) / float(th), srcAspect = float(sw) / float(sh);
    float cw = float(sw), ch = float(sh);
    if (srcAspect > tileAspect) cw = float(sh) * tileAspect; else ch = float(sw) / tileAspect;
    const float ox = (float(sw) - cw) * .5f, oy = (float(sh) - ch) * .5f;
    for (int y = 0; y < th; ++y)
        for (int x = 0; x < tw; ++x) {
            const float fx = std::clamp(ox + (float(x) + .5f) * cw / float(tw) - .5f, 0.f, float(sw - 1));
            const float fy = std::clamp(oy + (float(y) + .5f) * ch / float(th) - .5f, 0.f, float(sh - 1));
            const int x0 = int(fx), y0 = int(fy), x1 = std::min(x0 + 1, sw - 1), y1 = std::min(y0 + 1, sh - 1);
            const float ax = fx - float(x0), ay = fy - float(y0);
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int px, int py) { return float(src[(size_t(py) * size_t(sw) + size_t(px)) * size_t(channels) + size_t(c)]); };
                const float v = (at(x0, y0) * (1 - ax) + at(x1, y0) * ax) * (1 - ay) + (at(x0, y1) * (1 - ax) + at(x1, y1) * ax) * ay;
                dst[(size_t(dy0 + y) * size_t(dw) + size_t(dx0 + x)) * 3 + size_t(c)] = uint8_t(std::clamp(v + .5f, 0.f, 255.f));
            }
        }
}

// JPEG at or under the catalog's 1 MB preview limit (quality steps down if needed).
std::string jpegUnder(const std::vector<uint8_t> &rgb, int w, int h, size_t limit) {
    for (int q : {90, 82, 74, 66, 58, 50}) {
        auto j = encodeJpeg(rgb, w, h, q);
        if (j.size() <= limit) return j;
    }
    require(false, "preview does not fit into 1 MB");
    return {};
}

std::string readme(const Json &m, const Json &catalog, bool sources, bool thumbs, const std::string &previewSource) {
    std::string r = "# " + m.getStr("title") + "\n\n" + m.getStr("summary") + "\n\n";
    if (m.has("description")) r += m.getStr("description") + "\n\n";
    r += "Install into a project:\n\n```sh\npython3 tools/pkg/aiverse_pkg.py add " + m.getStr("id") +
         " --project <project>\n```\n\nModels go to `<project>/" + m["install"].getStr("mount") +
         "`. In AIVERSE Studio the package is in Catalog → Packs, and agents install it with the MCP operation "
         "`package_add`.\n\n";
    r += "| Model | File | Triangles per LOD |\n|---|---|---|\n";
    for (const auto &model : catalog["models"].items()) {
        std::string tris;
        for (const auto &t : model["triangles"].items()) tris += (tris.empty() ? "" : " / ") + std::to_string(t.integer());
        r += "| " + model.getStr("title") + " | `" + model.getStr("file") + "` | " + tris + " |\n";
    }
    r += "\nEach model is a self-contained `.glb`. Coarser LOD meshes are stored in `extras.aiverseLods` of each mesh; "
         "the engine switches them by projected size on screen. `catalog.json` lists every model with its triangle "
         "counts, bounds and a fingerprint of the modeling document it was built from.\n\n";
    if (sources)
        r += "The editable modeling documents are in `source/` (`<name>.model.json`). Copy one into "
             "`<project>/models/source/` to change it in Studio's Modeling panel or with the `modeling_*` MCP "
             "operations, then export it again.\n\n";
    if (thumbs) r += "`thumbnails/` holds a 256 px picture of every model.\n\n";
    r += "Made with the AIVERSE modeling library (`modeling_pack_export`); preview: " +
         std::string(previewSource == "engine" ? "engine frames from Studio" : "offline thumbnails of the exported models") +
         ".\n\nLicence: " + m.getStr("license");
    std::string authors;
    for (const auto &a : m["authors"].items()) authors += (authors.empty() ? "" : ", ") + a.str();
    if (!authors.empty()) r += ", authors: " + authors;
    return r + ".\n";
}
} // namespace

std::string contentHash(const std::string &bytes) {
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : bytes) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

std::string encodeJpeg(const std::vector<uint8_t> &rgb, int width, int height, int quality) {
    require(width > 0 && height > 0 && rgb.size() == size_t(width) * size_t(height) * 3, "jpeg: pixel buffer size");
    std::string out;
    stbi_write_jpg_to_func(
        [](void *ctx, void *data, int size) { static_cast<std::string *>(ctx)->append(static_cast<const char *>(data), size_t(size)); },
        &out, width, height, 3, rgb.data(), std::clamp(quality, 1, 100));
    require(!out.empty(), "jpeg encoding failed");
    return out;
}

std::vector<uint8_t> renderThumbnail(const Model &model, int width, int height, float yaw, float pitch) {
    require(width > 0 && height > 0 && width <= 4096 && height <= 4096, "thumbnail size must be 1..4096");
    const int ss = 2, W = width * ss, H = height * ss;
    std::vector<float> depth(size_t(W) * size_t(H), std::numeric_limits<float>::max());
    std::vector<float> color(size_t(W) * size_t(H) * 3);
    for (int y = 0; y < H; ++y) {   // neutral studio backdrop, lighter at the top
        const float t = float(y) / float(H - 1 > 0 ? H - 1 : 1);
        const float v = .93f - .13f * t;
        for (int x = 0; x < W; ++x) {
            float *c = &color[(size_t(y) * size_t(W) + size_t(x)) * 3];
            c[0] = v;
            c[1] = v;
            c[2] = v + .01f;
        }
    }
    const float aspect = float(width) / float(height);
    const auto camera = previewCamera(model, yaw, pitch);
    const mat4 viewProj = camera.proj(aspect, true) * camera.view();
    const float3 eye = camera.eye();
    const float3 key = normalize(float3{-.45f, .8f, .4f}), fill = normalize(float3{.6f, .2f, -.5f});
    struct P { float x, y, z; float3 w; };
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        const auto &world = model.bindWorld[i];
        for (const auto &prim : model.meshes[size_t(node.mesh)].primitives) {
            float4 base{.8f, .8f, .8f, 1};
            if (prim.material >= 0 && size_t(prim.material) < model.materials.size()) base = model.materials[size_t(prim.material)].baseColor;
            for (uint32_t t = 0; t + 2 < prim.indexCount; t += 3) {
                P p[3];
                float3 tint{0, 0, 0};
                bool clipped = false;
                for (int k = 0; k < 3; ++k) {
                    const auto &v = model.vertices[model.indices[prim.firstIndex + t + uint32_t(k)]];
                    const float3 w = world.transformPoint(v.pos);
                    const float4 c = viewProj * float4{w.x, w.y, w.z, 1};
                    if (c.w <= 1e-6f) { clipped = true; break; }
                    p[k] = {(c.x / c.w * .5f + .5f) * float(W), (.5f - c.y / c.w * .5f) * float(H), c.z / c.w, w};
                    tint += float3{float(v.color & 255u), float((v.color >> 8) & 255u), float((v.color >> 16) & 255u)} * (1.f / 255.f / 3.f);
                }
                if (clipped) continue;
                float3 n = normalize(cross(p[1].w - p[0].w, p[2].w - p[0].w));
                const float3 centre = (p[0].w + p[1].w + p[2].w) * (1.f / 3.f);
                if (dot(n, eye - centre) < 0) n = -n;   // two-sided: authoring meshes may be open
                const float light = .30f + .55f * std::max(0.f, dot(n, key)) + .18f * std::max(0.f, dot(n, fill)) +
                                    .10f * (n.y * .5f + .5f);
                float rgb[3] = {base.x * tint.x, base.y * tint.y, base.z * tint.z};
                for (auto &c : rgb) c = std::pow(std::clamp(c * light, 0.f, 1.f), 1.f / 2.2f);   // linear -> sRGB
                const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
                if (std::fabs(area) < 1e-9f) continue;
                const int x0 = std::max(0, int(std::floor(std::min({p[0].x, p[1].x, p[2].x})))),
                          x1 = std::min(W - 1, int(std::ceil(std::max({p[0].x, p[1].x, p[2].x})))),
                          y0 = std::max(0, int(std::floor(std::min({p[0].y, p[1].y, p[2].y})))),
                          y1 = std::min(H - 1, int(std::ceil(std::max({p[0].y, p[1].y, p[2].y}))));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const float px = float(x) + .5f, py = float(y) + .5f;
                        const float w0 = ((p[1].x - px) * (p[2].y - py) - (p[2].x - px) * (p[1].y - py)) / area;
                        const float w1 = ((p[2].x - px) * (p[0].y - py) - (p[0].x - px) * (p[2].y - py)) / area;
                        const float w2 = 1 - w0 - w1;
                        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                        const float z = w0 * p[0].z + w1 * p[1].z + w2 * p[2].z;
                        const size_t at = size_t(y) * size_t(W) + size_t(x);
                        if (z < -1e-4f || z > 1.0001f || z >= depth[at]) continue;
                        depth[at] = z;
                        for (int c = 0; c < 3; ++c) color[at * 3 + size_t(c)] = rgb[c];
                    }
            }
        }
    }
    std::vector<uint8_t> out(size_t(width) * size_t(height) * 3);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c) {
                float s = 0;
                for (int j = 0; j < ss; ++j)
                    for (int i = 0; i < ss; ++i) s += color[(size_t(y * ss + j) * size_t(W) + size_t(x * ss + i)) * 3 + size_t(c)];
                out[(size_t(y) * size_t(width) + size_t(x)) * 3 + size_t(c)] = uint8_t(std::clamp(s / float(ss * ss) * 255.f + .5f, 0.f, 255.f));
            }
    return out;
}

Json assetPackSpec(const Json &in) {
    require(in.isObject(), "pack must be an object");
    auto s = Json::object();
    const auto id = in.getStr("id");
    require(idOk(id), "pack id must be 2..63 lowercase letters, digits or '-' starting with a letter or digit");
    s.set("id", Json::string(id));
    const auto version = in.getStr("version", "1.0.0");
    require(versionOk(version), "version must be MAJOR.MINOR.PATCH");
    s.set("version", Json::string(version));
    require(!in.getStr("title").empty(), "title is required (English; translations as title-ru, title-de, ...)");
    require(!in.getStr("summary").empty(), "summary is required (English, up to 240 characters)");
    for (auto key : {"title", "summary", "description"})
        for (auto &k : textKeys(key))
            require(!in.has(k) || in[k].isString(), k + " must be a string");
    for (auto &k : textKeys("summary"))
        require(utf8Length(in.getStr(k)) <= 240, k + " is limited to 240 characters (longer text goes to description)");
    for (const auto &[k, v] : in.members()) {
        const auto dash = k.find('-');
        if (dash == std::string::npos) continue;
        const auto head = k.substr(0, dash);
        if (head != "title" && head != "summary" && head != "description") continue;
        bool known = false;
        for (auto l : kLangs) known = known || k.substr(dash + 1) == l;
        require(known, "unknown translation '" + k + "': languages are ru, zh-CN, ja, ko, es, pt-BR, de, fr");
    }
    copyTexts(in, s, "title");
    copyTexts(in, s, "summary");
    copyTexts(in, s, "description");
    const auto license = in.getStr("license", "MIT");
    bool licenseOk = false;
    for (auto l : kLicenses) licenseOk = licenseOk || license == l;
    require(licenseOk, "license must be one of MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, Zlib, CC0-1.0, CC-BY-4.0, OFL-1.1");
    s.set("license", Json::string(license));
    const auto minEngine = in.getStr("minEngine", kMinEngine);
    require(versionOk(minEngine), "minEngine must be MAJOR.MINOR.PATCH");
    s.set("minEngine", Json::string(minEngine));
    auto authors = Json::array();
    if (in.has("authors")) {
        require(in["authors"].isArray() && in["authors"].size() <= 16, "authors must be an array of names");
        for (const auto &a : in["authors"].items()) {
            require(a.isString() && !a.str().empty() && a.str().size() <= 80, "author names are 1..80 characters");
            require(a.str() != "AIVERSE", "\"AIVERSE\" marks official packages; only the catalog owner sets it there");
            authors.push(a);
        }
    }
    s.set("authors", authors);
    if (in.has("homepage")) {
        require(in.getStr("homepage").rfind("https://", 0) == 0, "homepage must be an https URL");
        s.set("homepage", in["homepage"]);
    }
    auto tags = Json::array();
    std::set<std::string> seenTags;
    auto addTag = [&](const std::string &t) {
        require(!t.empty() && t.size() <= 32, "tags are 1..32 characters");
        if (seenTags.insert(t).second) tags.push(Json::string(t));
    };
    if (in.has("tags")) {
        require(in["tags"].isArray() && in["tags"].size() <= 24, "tags must be an array (up to 24)");
        for (const auto &t : in["tags"].items()) addTag(t.str());
    }
    addTag("modeling");
    s.set("tags", tags);
    if (in.has("dependencies")) {
        require(in["dependencies"].isObject(), "dependencies must be {package-id: range}");
        for (const auto &[dep, range] : in["dependencies"].members())
            require(idOk(dep) && range.isString() && !range.str().empty(), "bad dependency '" + dep + "'");
        s.set("dependencies", in["dependencies"]);
    }
    const auto mount = in.getStr("mount", "models/" + id);
    require(relativeOk(mount), "mount must be a relative folder inside the project");
    s.set("mount", Json::string(mount));
    require(in["models"].isArray() && in["models"].size() >= 1 && in["models"].size() <= kMaxModels,
            "models must list 1..256 model source names");
    auto models = Json::array();
    std::set<std::string> names;
    for (const auto &m : in["models"].items()) {
        auto e = Json::object();
        const auto name = m.isString() ? m.str() : m.getStr("name");
        require(nameOk(name), "model name '" + name + "' must contain 1..64 letters, digits, _ or -");
        require(names.insert(name).second, "model '" + name + "' is listed twice");
        e.set("name", Json::string(name));
        if (m.isObject()) {
            for (auto &k : textKeys("title"))
                require(!m.has(k) || m[k].isString(), "models[].'" + k + "' must be a string");
            copyTexts(m, e, "title");
        }
        if (!e.has("title")) e.set("title", Json::string(name));
        models.push(e);
    }
    s.set("models", models);
    if (in["lod"].type() == Json::Type::Bool && !in["lod"].boolean(true)) {
        s.set("lod", Json::fromBool(false));
    } else if (in["lod"].isObject()) {
        s.set("lod", in["lod"]);
    } else {
        s.set("lod", Json::parse(R"({"levels":[{"ratio":0.5,"maxPixels":300},{"ratio":0.2,"maxPixels":100}]})"));
    }
    s.set("includeSources", Json::fromBool(in.getBool("includeSources", true)));
    s.set("thumbnails", Json::fromBool(in.getBool("thumbnails", true)));
    s.set("previewYaw", Json::number(double(number(in["previewYaw"], .65f, "previewYaw")), 4));
    s.set("previewPitch", Json::number(double(number(in["previewPitch"], .4f, "previewPitch")), 4));
    return s;
}

AssetPack buildAssetPack(const Json &rawSpec, const std::vector<AssetPackInput> &inputs, const std::atomic<bool> *cancel) {
    const Json spec = assetPackSpec(rawSpec);
    const auto &listed = spec["models"].items();
    require(inputs.size() == listed.size(), "one document per listed model is required");
    AssetPack pack;
    const auto id = spec.getStr("id");
    const bool sources = spec.getBool("includeSources"), thumbs = spec.getBool("thumbnails");
    const float yaw = number(spec["previewYaw"], .65f, "previewYaw"), pitch = number(spec["previewPitch"], .4f, "previewPitch");

    // Contact sheet geometry: up to 6 columns, square tiles, at most 36 models shown.
    const size_t shown = std::min<size_t>(listed.size(), 36);
    const int cols = int(std::min<size_t>(shown, shown <= 4 ? shown : shown <= 9 ? 3 : shown <= 16 ? 4 : 6));
    const int rows = int((shown + size_t(cols) - 1) / size_t(cols));
    const int gap = 8, tile = (kSheetWidth - gap * (cols + 1)) / cols;
    const int sheetH = std::min(2400, rows * tile + gap * (rows + 1));
    std::vector<uint8_t> sheet(size_t(kSheetWidth) * size_t(sheetH) * 3, 0);
    for (size_t i = 0; i < sheet.size(); i += 3) { sheet[i] = 46; sheet[i + 1] = 49; sheet[i + 2] = 56; }

    auto catalog = Json::object(), models = Json::array(), provides = Json::array(), viewerItems = Json::array();
    auto warnings = Json::array();
    catalog.set("schema", Json::number(int64_t(1)));
    catalog.set("generator", Json::string("AIVERSE modeling asset pack (modeling_pack_export)"));
    catalog.set("package", Json::string(id));
    catalog.set("version", spec["version"]);
    int64_t triangles = 0;
    size_t engineFrames = 0;
    for (size_t i = 0; i < inputs.size(); ++i) {
        if (cancel && cancel->load()) require(false, "pack export cancelled");
        const auto &in = inputs[i];
        const auto &entry = listed[i];
        require(in.name == entry.getStr("name"), "documents must follow the order of models");
        require(in.document.isObject(), "model '" + in.name + "' has no document");
        Json doc = in.document;
        doc.erase("inspector");
        if (!doc["lod"].isObject() && spec["lod"].isObject()) doc.set("lod", spec["lod"]);
        auto built = build(doc, cancel);
        require(built.model && !built.model->meshes.empty(), "model '" + in.name + "' is empty");
        const auto &model = *built.model;
        const std::string file = in.name + ".glb";
        auto glb = exportGlb(model);
        pack.files.push_back({"files/" + file, glb});
        // per-model metadata
        auto m = Json::object();
        m.set("name", Json::string(in.name));
        m.set("file", Json::string(file));
        copyTexts(entry, m, "title");
        auto tris = Json::array(), pixels = Json::array();
        const size_t levels = lodLevels(model);
        for (size_t k = 0; k <= levels; ++k) tris.push(Json::number(lodTriangles(model, k)));
        triangles += lodTriangles(model, 0);
        for (const auto &node : model.nodes)
            if (node.mesh >= 0 && !model.meshes[size_t(node.mesh)].lods.empty()) {
                for (const auto &l : model.meshes[size_t(node.mesh)].lods) pixels.push(Json::number(double(l.maxPixels), 2));
                break;
            }
        m.set("triangles", tris);
        m.set("lodMaxPixels", pixels);
        Bounds b;
        for (size_t n = 0; n < model.nodes.size(); ++n) {
            if (model.nodes[n].mesh < 0) continue;
            for (const auto &p : model.meshes[size_t(model.nodes[n].mesh)].primitives)
                for (uint32_t j = 0; j < p.indexCount; ++j)
                    b.add(model.bindWorld[n].transformPoint(model.vertices[model.indices[p.firstIndex + j]].pos));
        }
        if (b.any) {
            auto bounds = Json::object();
            bounds.set("min", vec(b.lo));
            bounds.set("max", vec(b.hi));
            m.set("bounds", bounds);
        }
        m.set("materials", Json::number(int64_t(model.materials.size())));
        m.set("clips", Json::number(int64_t(model.clips.size())));
        const std::string sourceText = in.document.dump(2) + "\n";
        m.set("documentHash", Json::string(contentHash(in.document.dump(-1))));
        m.set("glbSha", Json::string(contentHash(glb)));
        m.set("bytes", Json::number(int64_t(glb.size())));
        if (sources) {
            m.set("source", Json::string("source/" + in.name + ".model.json"));
            pack.files.push_back({"files/source/" + in.name + ".model.json", sourceText});
        }
        const Json described = describeModel(model); // named: a temporary would die before the loop body
        for (const auto &w : described["warnings"].items())
            warnings.push(Json::string(in.name + ": " + w.str()));
        // preview tile: the supplied engine frame, else the offline thumbnail
        std::vector<uint8_t> thumb;
        int tw = 0, th = 0, channels = 3;
        render::Image decoded;
        if (!in.previewImage.empty() && render::decodeImage(in.previewImage, decoded) && decoded.width > 0 &&
            decoded.height > 0 && decoded.rgba.size() >= size_t(decoded.width) * size_t(decoded.height) * 4) {
            ++engineFrames;
            thumb.assign(decoded.rgba.begin(), decoded.rgba.end());
            tw = decoded.width;
            th = decoded.height;
            channels = 4;
        } else {
            tw = th = std::max(kThumb, tile);
            thumb = renderThumbnail(model, tw, th, yaw, pitch);
        }
        if (i < shown) {
            const int c = int(i) % cols, r = int(i) / cols;
            const int y0 = gap + r * (tile + gap);
            if (y0 + tile <= sheetH) blitScaled(thumb.data(), tw, th, channels, sheet, kSheetWidth, gap + c * (tile + gap), y0, tile, tile);
        }
        if (thumbs) {
            std::vector<uint8_t> small(size_t(kThumb) * kThumb * 3);
            blitScaled(thumb.data(), tw, th, channels, small, kThumb, 0, 0, kThumb, kThumb);
            pack.files.push_back({"files/thumbnails/" + in.name + ".jpg", encodeJpeg(small, kThumb, kThumb, 88)});
            m.set("thumbnail", Json::string("thumbnails/" + in.name + ".jpg"));
        }
        models.push(m);
        provides.push(Json::string(file));
        auto item = Json::object();
        item.set("model", Json::string(file));
        copyTexts(entry, item, "title");
        viewerItems.push(item);
    }
    catalog.set("models", models);
    const std::string previewSource = engineFrames == inputs.size() ? "engine" : engineFrames ? "mixed" : "cpu";
    catalog.set("previewSource", Json::string(previewSource));

    // aiverse.package.json: catalog schema 2, key order as in models/terraweave-rocks
    auto m = Json::object();
    m.set("schema", Json::number(int64_t(2)));
    m.set("id", Json::string(id));
    m.set("version", spec["version"]);
    m.set("kind", Json::string("content"));
    m.set("category", Json::string("models"));
    copyTexts(spec, m, "title");
    copyTexts(spec, m, "summary");
    copyTexts(spec, m, "description");
    m.set("license", spec["license"]);
    m.set("minEngine", spec["minEngine"]);
    if (spec["authors"].size()) m.set("authors", spec["authors"]);
    if (spec.has("homepage")) m.set("homepage", spec["homepage"]);
    m.set("tags", spec["tags"]);
    auto prov = Json::object();
    prov.set("models", provides);
    m.set("provides", prov);
    if (spec.has("dependencies")) m.set("dependencies", spec["dependencies"]);
    auto install = Json::object();
    install.set("mount", spec["mount"]);
    m.set("install", install);
    auto previews = Json::array();
    previews.push(Json::string("preview.jpg"));
    m.set("previews", previews);
    auto viewer = Json::object();
    viewer.set("kind", Json::string("models"));
    viewer.set("items", viewerItems);
    m.set("viewer", viewer);

    pack.files.push_back({"files/catalog.json", catalog.dump(2) + "\n"});
    pack.files.push_back({"preview.jpg", jpegUnder(sheet, kSheetWidth, sheetH, kMaxPreviewBytes)});
    pack.files.push_back({"README.md", readme(m, catalog, sources, thumbs, previewSource)});
    pack.files.push_back({"aiverse.package.json", m.dump(2) + "\n"});
    std::sort(pack.files.begin(), pack.files.end(), [](const auto &a, const auto &b) { return a.path < b.path; });

    int64_t bytes = 0;
    for (const auto &f : pack.files) bytes += int64_t(f.bytes.size());
    auto report = Json::object();
    report.set("id", Json::string(id));
    report.set("version", spec["version"]);
    report.set("category", Json::string("models"));
    report.set("models", Json::number(int64_t(inputs.size())));
    report.set("triangles", Json::number(triangles));
    report.set("files", Json::number(int64_t(pack.files.size())));
    report.set("bytes", Json::number(bytes));
    report.set("previewSource", Json::string(previewSource));
    report.set("warnings", warnings);
    pack.manifest = std::move(m);
    pack.catalog = std::move(catalog);
    pack.report = std::move(report);
    return pack;
}
} // namespace aiverse::modeling
