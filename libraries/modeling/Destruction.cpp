// SHATTER D2: export a fractured model as a destruction asset (engine/destruction/Asset.h, "aiverse.destruction" v1).
//
// Input is fractureDocument's result ({document, pieces, bonds}). Each piece becomes a chunk with its bind-pose world
// bounds; with options.intact (default) a level-0 chunk for the whole node holds the pieces as dormant children,
// so the object stays one piece until its first break. Health scales with chunk volume, bond strength with the shared
// face area, mass with volume (load paths), chunks touching the bottom of the model are anchored. The result is parsed back with the engine's own
// parser before it is returned, so an exported asset always loads.
//
// GPU-TWIN: exempt — authoring-time export, once per asset (like Fracture.cpp).
#include <aiverselib/modeling/Modeling.h>
#include "engine/destruction/Asset.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
namespace aiverse::modeling {
namespace {
struct Box3 {
    float3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float3 hi{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool empty() const { return lo.x > hi.x; }
    void add(float3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    void add(const Box3 &b) {
        if (!b.empty()) { add(b.lo); add(b.hi); }
    }
    double volume() const { return empty() ? 0 : double(hi.x - lo.x) * double(hi.y - lo.y) * double(hi.z - lo.z); }
};
Box3 nodeBox(const Model &model, int n) {
    Box3 b;
    const auto &node = model.nodes[size_t(n)];
    if (node.mesh < 0) return b;
    const auto &w = model.bindWorld[size_t(n)];
    for (const auto &p : model.meshes[size_t(node.mesh)].primitives)
        for (uint32_t j = 0; j < p.indexCount; ++j) b.add(w.transformPoint(model.vertices[model.indices[p.firstIndex + j]].pos));
    return b;
}
Json boxJson(const Box3 &b) {
    auto a = Json::array();
    for (float v : {b.lo.x, b.lo.y, b.lo.z, b.hi.x, b.hi.y, b.hi.z}) a.push(Json::number(double(v), 5));
    return a;
}
int64_t scaled(double value, double per, int64_t cap) {
    const double v = std::round(value * per);
    return std::clamp<int64_t>(int64_t(std::min(v, 1e18)), 1, cap);
}
} // namespace

Json destructionAsset(const Json &fractured, const std::string &node, const Json &options) {
    require(fractured["document"].isObject() && fractured["pieces"].isArray(), "expects the result of fractureDocument");
    const double healthPerM3 = options["healthPerCubicMeter"].isNumber() ? options["healthPerCubicMeter"].toDouble() : 1000;
    const double strengthPerM2 = options["strengthPerSquareMeter"].isNumber() ? options["strengthPerSquareMeter"].toDouble() : 2000;
    const double massPerM3 = options["massPerCubicMeter"].isNumber() ? options["massPerCubicMeter"].toDouble() : 1000;
    require(healthPerM3 > 0 && strengthPerM2 > 0 && massPerM3 > 0,
            "healthPerCubicMeter, strengthPerSquareMeter and massPerCubicMeter must be positive");
    const bool intact = options.getBool("intact", true);
    const auto built = build(fractured["document"]);
    const Model &model = *built.model;

    std::vector<std::string> ids;
    std::vector<Box3> boxes;
    Box3 whole;
    for (const auto &p : fractured["pieces"].items()) {
        const auto id = p.getStr("id");
        const int n = model.findNode(id);
        require(n >= 0, "piece node missing from the document: " + id);
        const Box3 b = nodeBox(model, n);
        require(!b.empty(), "piece has no geometry: " + id);
        ids.push_back(id);
        boxes.push_back(b);
        whole.add(b);
    }
    require(!ids.empty(), "fracture has no pieces");
    const float size = std::max({whole.hi.x - whole.lo.x, whole.hi.y - whole.lo.y, whole.hi.z - whole.lo.z});
    const float anchorY = options["anchorBelow"].isNumber() ? float(options["anchorBelow"].toDouble())
                                                            : whole.lo.y + 1e-3f * size + 1e-5f;

    auto asset = Json::object();
    asset.set("format", Json::string("aiverse.destruction"));
    asset.set("version", Json::number(int64_t{1}));
    asset.set("id", Json::string(options.getStr("id", node)));
    if (options.has("model")) asset.set("model", Json::string(options.getStr("model")));
    asset.set("material", Json::number(options.getInt("material", 0)));
    if (options.has("interiorMaterial")) asset.set("interiorMaterial", Json::string(options.getStr("interiorMaterial")));
    auto chunks = Json::array();
    const int64_t base = intact ? 1 : 0;
    bool anyAnchor = false;
    std::vector<bool> anchored;
    for (const auto &b : boxes) {
        anchored.push_back(b.lo.y <= anchorY);
        anyAnchor = anyAnchor || anchored.back();
    }
    if (intact) {
        auto c = Json::object();
        c.set("id", Json::string(node));
        c.set("node", Json::string(node));
        c.set("parent", Json::number(int64_t{-1}));
        c.set("anchored", Json::fromBool(anyAnchor));
        c.set("health", Json::number(scaled(whole.volume(), healthPerM3, destruction::kMaxHealth)));
        c.set("armor", Json::number(int64_t{0}));
        c.set("mass", Json::number(scaled(whole.volume(), massPerM3, destruction::kMaxChunkMass)));
        c.set("box", boxJson(whole));
        chunks.push(c);
    }
    std::map<std::string, int64_t> index;
    for (size_t i = 0; i < ids.size(); ++i) {
        index[ids[i]] = base + int64_t(i);
        auto c = Json::object();
        c.set("id", Json::string(ids[i]));
        c.set("node", Json::string(ids[i]));
        c.set("parent", Json::number(intact ? int64_t{0} : int64_t{-1}));
        c.set("anchored", Json::fromBool(anchored[i]));
        c.set("health", Json::number(scaled(boxes[i].volume(), healthPerM3, destruction::kMaxHealth)));
        c.set("armor", Json::number(int64_t{0}));
        c.set("mass", Json::number(scaled(boxes[i].volume(), massPerM3, destruction::kMaxChunkMass)));
        c.set("box", boxJson(boxes[i]));
        chunks.push(c);
    }
    asset.set("chunks", chunks);
    auto bonds = Json::array();
    for (const auto &b : fractured["bonds"].items()) {
        const auto a = index.find(b.getStr("a")), z = index.find(b.getStr("b"));
        if (a == index.end() || z == index.end()) continue;
        auto o = Json::object();
        o.set("a", Json::number(a->second));
        o.set("b", Json::number(z->second));
        o.set("strength", Json::number(scaled(b["area"].toDouble(), strengthPerM2, aiverse::fracture::kMaxBondStrength)));
        bonds.push(o);
    }
    asset.set("bonds", bonds);
    destruction::Asset check;
    std::string why;
    require(destruction::parseAsset(asset, check, &why), "exported destruction asset does not load: " + why);
    return asset;
}
} // namespace aiverse::modeling
