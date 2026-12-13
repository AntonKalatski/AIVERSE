// Modeling library M7: a text description of a built model for agents that generate models from a description.
//
// describeModel reports overall and per-node world bounds (bind pose), materials and triangle counts, and flags
// common generation mistakes: parts that touch nothing (floating), parts too small to see, and a model that does not
// rest on the ground plane y = 0. An agent compares the numbers with the real-world sizes it planned and fixes the
// script before looking at a preview. Bounds are a per-node reduction over vertices done once per request (control
// path, not bulk simulation work), so there is no GPU twin.
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
namespace aiverse::modeling {
namespace {
struct Box {
    float3 lo{}, hi{};
    bool any = false;
    void add(float3 p) {
        if (!any) {
            lo = hi = p;
            any = true;
            return;
        }
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    bool touches(const Box &o, float eps) const {
        return lo.x <= o.hi.x + eps && o.lo.x <= hi.x + eps && lo.y <= o.hi.y + eps && o.lo.y <= hi.y + eps &&
               lo.z <= o.hi.z + eps && o.lo.z <= hi.z + eps;
    }
};
Json vec(float3 v) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(Json::number(double(c), 4));
    return a;
}
std::string metres(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g m", double(v));
    return b;
}
} // namespace

Json describeModel(const Model &model) {
    struct Part {
        std::string name, material;
        Box box;
        size_t triangles = 0;
    };
    std::vector<Part> parts;
    Box all;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        Part part;
        part.name = node.name;
        for (const auto &primitive : model.meshes[size_t(node.mesh)].primitives) {
            if (part.material.empty() && primitive.material >= 0 && size_t(primitive.material) < model.materials.size())
                part.material = model.materials[size_t(primitive.material)].name;
            part.triangles += primitive.indexCount / 3;
            for (uint32_t j = 0; j < primitive.indexCount; ++j)
                part.box.add(model.bindWorld[i].transformPoint(model.vertices[model.indices[primitive.firstIndex + j]].pos));
        }
        if (!part.box.any) continue;
        all.add(part.box.lo);
        all.add(part.box.hi);
        parts.push_back(std::move(part));
    }
    auto out = Json::object();
    auto warnings = Json::array();
    if (!all.any) {
        out.set("parts", Json::array());
        warnings.push(Json::string("model has no visible geometry"));
        out.set("warnings", warnings);
        return out;
    }
    const float3 size = all.hi - all.lo;
    const float scale = std::max({size.x, size.y, size.z, 1e-6f});
    const float eps = std::max(1e-3f, scale * 0.005f);
    out.set("size", vec(size));
    out.set("min", vec(all.lo));
    out.set("max", vec(all.hi));
    auto list = Json::array();
    for (const auto &p : parts) {
        auto j = Json::object();
        j.set("node", Json::string(p.name));
        j.set("size", vec(p.box.hi - p.box.lo));
        j.set("center", vec((p.box.lo + p.box.hi) * .5f));
        j.set("min", vec(p.box.lo));
        j.set("max", vec(p.box.hi));
        j.set("material", Json::string(p.material));
        j.set("triangles", Json::number(int64_t(p.triangles)));
        list.push(j);
    }
    out.set("parts", list);
    // Connectivity: parts reachable from the parts that rest on the ground (or the lowest part) through touching
    // bounds. Anything unreachable floats.
    std::vector<int> group(parts.size(), -1);
    std::vector<size_t> queue;
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].box.lo.y <= all.lo.y + eps) {
            group[i] = 0;
            queue.push_back(i);
        }
    for (size_t q = 0; q < queue.size(); ++q)
        for (size_t k = 0; k < parts.size(); ++k)
            if (group[k] < 0 && parts[queue[q]].box.touches(parts[k].box, eps)) {
                group[k] = 0;
                queue.push_back(k);
            }
    auto floating = Json::array();
    for (size_t i = 0; i < parts.size(); ++i)
        if (group[i] < 0) {
            floating.push(Json::string(parts[i].name));
            warnings.push(Json::string("part '" + parts[i].name + "' touches nothing connected to the ground (floating)"));
        }
    out.set("floating", floating);
    for (const auto &p : parts) {
        const float3 s = p.box.hi - p.box.lo;
        if (std::max({s.x, s.y, s.z}) < scale * 0.002f)
            warnings.push(Json::string("part '" + p.name + "' is tiny (" + metres(std::max({s.x, s.y, s.z})) +
                                       ") next to the model (" + metres(scale) + ")"));
    }
    if (std::fabs(all.lo.y) > eps)
        warnings.push(Json::string("model bottom is at y = " + metres(all.lo.y) +
                                   "; objects normally rest on y = 0 (move the nodes or the root)"));
    out.set("warnings", warnings);
    return out;
}
} // namespace aiverse::modeling
