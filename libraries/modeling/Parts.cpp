// Modeling library stage M3: reusable parametric parts and instancing (docs/modeling.md, "Parts").
// A part is a small node list with its own parameters. A node with "instance" expands, before parameters are
// resolved, into the part's nodes (ids prefixed "<instance>." and parented under it), optionally repeated by a
// linear or radial pattern. Instance parameters override the part defaults and may themselves reference document
// parameters, so one slider can drive every copy. Expansion is data rewriting only (no geometry work).
#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/Generators.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace aiverse::modeling {
namespace {
// Built-in parts. Lengths in metres; every part sits on its local origin with +Y up.
constexpr char kBuiltinParts[] = R"([
{"id":"panel","description":"flat board with rounded edges","parameters":{"width":1,"height":1,"thickness":0.04,"bevel":0.008},
 "nodes":[{"id":"board","geometry":{"kind":"bevelBox","size":[{"param":"width"},{"param":"height"},{"param":"thickness"}],"bevel":{"param":"bevel"},"steps":3}}]},
{"id":"pipe","description":"hollow tube along Y","parameters":{"length":1,"radius":0.1,"innerRadius":0.08,"segments":24},
 "nodes":[{"id":"outer","construction":true,"geometry":{"kind":"cylinder","radius":{"param":"radius"},"height":{"param":"length"},"segments":{"param":"segments"}}},
          {"id":"inner","construction":true,"geometry":{"kind":"cylinder","radius":{"param":"innerRadius"},"height":{"param":"length","offset":0.02},"segments":{"param":"segments"}}},
          {"id":"tube","geometry":{"kind":"boolean","operation":"subtract","a":"outer","b":"inner"}}]},
{"id":"bolt","description":"hex head on a round shaft; head on top of the origin, shaft below","parameters":{"headRadius":0.03,"headHeight":0.02,"shaftRadius":0.015,"length":0.1},
 "nodes":[{"id":"head","translation":[0,{"param":"headHeight","scale":0.5},0],"geometry":{"kind":"cylinder","radius":{"param":"headRadius"},"height":{"param":"headHeight"},"segments":6}},
          {"id":"shaft","translation":[0,{"param":"length","scale":-0.5},0],"geometry":{"kind":"cylinder","radius":{"param":"shaftRadius"},"height":{"param":"length"},"segments":20}}]},
{"id":"wheel","description":"tyre and hub around the X axis","parameters":{"radius":0.35,"width":0.2,"hubRadius":0.12},
 "nodes":[{"id":"tyre","rotation":[0,0,0.70710678,0.70710678],"geometry":{"kind":"cylinder","radius":{"param":"radius"},"height":{"param":"width"},"segments":40,"modifiers":[{"kind":"smooth","iterations":4}]}},
          {"id":"hub","rotation":[0,0,0.70710678,0.70710678],"geometry":{"kind":"cylinder","radius":{"param":"hubRadius"},"height":{"param":"width","scale":1.1},"segments":24}}]},
{"id":"column","description":"base, round shaft and cap; stands on the origin","parameters":{"height":3,"radius":0.2},
 "nodes":[{"id":"base","translation":[0,0.05,0],"geometry":{"kind":"bevelBox","size":[{"param":"radius","scale":3},0.1,{"param":"radius","scale":3}],"bevel":0.01,"steps":2}},
          {"id":"shaft","translation":[0,{"param":"height","scale":0.5},0],"geometry":{"kind":"cylinder","radius":{"param":"radius"},"height":{"param":"height"},"segments":32}},
          {"id":"cap","translation":[0,{"param":"height"},0],"geometry":{"kind":"bevelBox","size":[{"param":"radius","scale":2.6},0.12,{"param":"radius","scale":2.6}],"bevel":0.01,"steps":2}}]},
{"id":"stairs","description":"straight flight rising along +Y and +Z","parameters":{"steps":8,"width":1,"rise":0.18,"run":0.28},
 "nodes":[{"id":"flight","geometry":{"kind":"box","size":[{"param":"width"},{"param":"rise"},{"param":"run"}],
  "modifiers":[{"kind":"array","count":{"param":"steps"},"offset":[0,{"param":"rise"},{"param":"run"}]}]}}]}
])";

constexpr int kMaxDepth = 8;
constexpr size_t kMaxExpandedNodes = 512;

// Replaces {"param": p} for part parameters p with the instance value (number, or a document parameter reference,
// composed with the inner scale and offset). Other references are left for document parameters.
Json bind(const Json& j, const Json& values, int depth = 0) {
    require(depth < 32, "part nesting limit");
    if (j.isObject() && j.has("param")) {
        const auto name = j.getStr("param");
        if (!values.has(name)) return j;
        const float a = number(j["scale"], 1, "parameter scale"), b = number(j["offset"], 0, "parameter offset");
        const Json& v = values[name];
        if (v.isObject() && v.has("param")) {
            Json out = Json::object();
            out.set("param", v["param"]);
            out.set("scale", Json::number(double(a * number(v["scale"], 1, "parameter scale")), 8));
            out.set("offset", Json::number(double(a * number(v["offset"], 0, "parameter offset") + b), 8));
            return out;
        }
        return Json::number(double(a * number(v, 0, name) + b), 8);
    }
    if (j.isArray()) {
        auto a = Json::array();
        for (auto& v : j.items()) a.push(bind(v, values, depth + 1));
        return a;
    }
    if (j.isObject()) {
        auto a = Json::object();
        for (auto& [k, v] : j.members()) a.set(k, bind(v, values, depth + 1));
        return a;
    }
    return j;
}

Json findPart(const Json& doc, const std::string& id) {
    for (auto& p : doc["parts"].items())
        if (p.getStr("id") == id) return p;
    static const Json builtins = Json::parse(kBuiltinParts);
    for (auto& p : builtins.items())
        if (p.getStr("id") == id) return p;
    require(false, "unknown part '" + id + "'");
    return {};
}

Json quaternionAxis(char axis, float angle) {
    const float s = std::sin(angle * .5f), c = std::cos(angle * .5f);
    auto q = Json::array();
    for (float v : {axis == 'x' ? s : 0.f, axis == 'y' ? s : 0.f, axis == 'z' ? s : 0.f, c}) q.push(Json::number(double(v), 8));
    return q;
}

void expandInto(const Json& doc, const Json& node, Json& out, std::set<std::string>& stack, int depth);

// Adds the part's nodes under `parent`, prefixing their ids and their references to sibling nodes.
void addPartNodes(const Json& doc, const Json& part, const Json& values, const std::string& prefix, const std::string& parent,
                  const std::string& material, const Json& slots, Json& out, std::set<std::string>& stack, int depth) {
    std::set<std::string> local;
    for (auto& n : part["nodes"].items()) local.insert(n.getStr("id"));
    auto ref = [&](const std::string& id) { return local.count(id) ? prefix + id : id; };
    for (auto& raw : part["nodes"].items()) {
        require(!raw.has("skin"), "part '" + part.getStr("id") + "': skinned nodes are not supported in parts");
        Json n = bind(raw, values);
        n.set("id", Json::string(prefix + raw.getStr("id")));
        const auto p = raw.getStr("parent");
        n.set("parent", Json::string(p.empty() ? parent : ref(p)));
        // Material slots: the instance maps part material names to document materials, then fills unnamed ones.
        if (n.has("material") && slots.has(n.getStr("material"))) n.set("material", slots[n.getStr("material")]);
        if (!material.empty() && !n.has("material")) n.set("material", Json::string(material));
        if (n.has("geometry")) {
            Json g = n["geometry"];
            for (const char* key : {"a", "b", "node"})
                if (g.has(key)) g.set(key, Json::string(ref(g.getStr(key))));
            if (g["operands"].isArray()) {
                auto ops = Json::array();
                for (auto& o : g["operands"].items()) ops.push(Json::string(ref(o.str())));
                g.set("operands", ops);
            }
            n.set("geometry", g);
        }
        expandInto(doc, n, out, stack, depth + 1);
    }
}

void expandInto(const Json& doc, const Json& node, Json& out, std::set<std::string>& stack, int depth) {
    require(depth <= kMaxDepth, "part instances nest deeper than 8 levels");
    if (!node.has("instance")) {
        out.push(node);
        require(out.size() <= kMaxExpandedNodes, "expanded document exceeds 512 nodes");
        return;
    }
    const Json& inst = node["instance"];
    require(inst.isObject(), "instance must be an object");
    require(!node.has("geometry"), "instance node '" + node.getStr("id") + "' cannot also have geometry");
    const auto partId = inst.getStr("part");
    require(!stack.count(partId), "part '" + partId + "' instances itself");
    const Json part = findPart(doc, partId);
    Json values = Json::object();
    for (auto& [k, v] : part["parameters"].members()) values.set(k, v);
    for (auto& [k, v] : inst["parameters"].members()) {
        require(part["parameters"].has(k), "part '" + partId + "' has no parameter '" + k + "'");
        values.set(k, v);
    }
    Json group = node;
    group.erase("instance");
    out.push(group);
    const auto id = node.getStr("id");
    const auto material = inst.getStr("material");
    const Json slots = inst["materials"].isObject() ? inst["materials"] : Json::object();
    for (auto& [k, v] : slots.members()) require(v.isString(), "instance materials map part slots to material ids");
    stack.insert(partId);
    const Json& pattern = inst["pattern"];
    if (pattern.isNull()) {
        addPartNodes(doc, part, values, id + ".", id, material, slots, out, stack, depth);
    } else {
        const auto kind = pattern.getStr("kind", "linear");
        require(kind == "linear" || kind == "radial" || kind == "curve", "pattern kind must be linear, radial or curve");
        const int count = int(number(pattern["count"], 2, "pattern count"));
        require(count >= 1 && count <= 256 && float(count) == number(pattern["count"], 2, "pattern count"), "pattern count must be an integer in [1,256]");
        const float3 offset = vector3(pattern["offset"], {1, 0, 0}, "pattern offset");
        const auto axis = pattern.getStr("axis", "y");
        require(axis == "x" || axis == "y" || axis == "z", "pattern axis must be x, y or z");
        const float radius = number(pattern["radius"], 0, "pattern radius");
        const float sweep = number(pattern["angle"], 6.2831853f, "pattern angle");
        // curve (stage M10): copies at equal arclength along a 3D curve (sampleCurve spec); with align (default) the
        // copy's +Z follows the tangent and +Y stays toward `up`.
        CurveSamples path;
        if (kind == "curve") {
            path = sampleCurve(pattern["curve"], 3);
            require(path.length.back() > 0, "pattern curve has zero length");
        }
        const bool align = pattern["align"].isNull() || pattern["align"].boolean();
        const float3 upHint = vector3(pattern["up"], {0, 1, 0}, "pattern up");
        auto along = [&](float s, float3 &pos, float3 &tangent) {
            const size_t n = path.points.size();
            size_t i = 0;
            while (i + 2 < path.length.size() && path.length[i + 1] < s) ++i;
            const float3 a = path.points[i % n], b = path.points[(i + 1) % n];
            const float seg = path.length[i + 1] - path.length[i];
            const float t = seg > 0 ? std::clamp((s - path.length[i]) / seg, 0.f, 1.f) : 0.f;
            pos = a + (b - a) * t;
            tangent = render::normalize(b - a);
        };
        for (int k = 0; k < count; ++k) {
            Json copy = Json::object();
            const std::string cid = id + "." + std::to_string(k);
            copy.set("id", Json::string(cid));
            copy.set("parent", Json::string(id));
            auto t = Json::array();
            if (kind == "linear") {
                for (float v : {offset.x * k, offset.y * k, offset.z * k}) t.push(Json::number(double(v), 8));
            } else if (kind == "curve") {
                const float total = path.length.back();
                const float sAt = count == 1 ? 0.f : total * float(k) / float(path.closed ? count : count - 1);
                float3 pos{}, tangent{};
                along(sAt, pos, tangent);
                for (float v : {pos.x, pos.y, pos.z}) t.push(Json::number(double(v), 8));
                if (align) {
                    // +Z along the tangent, +Y toward up: basisRotation takes (up, forward).
                    float3 up = upHint - tangent * render::dot(upHint, tangent);
                    if (render::length(up) < 1e-5f) up = std::fabs(tangent.y) < .9f ? float3{0, 1, 0} : float3{1, 0, 0};
                    const quat q = basisRotation(render::normalize(up), tangent);
                    auto r = Json::array();
                    for (float v : {q.x, q.y, q.z, q.w}) r.push(Json::number(double(v), 8));
                    copy.set("rotation", r);
                }
            } else {
                // Full turns spread evenly; partial sweeps include both ends.
                const bool full = std::abs(sweep - 6.2831853f) < 1e-4f;
                const float a = count == 1 ? 0.f : sweep * float(k) / float(full ? count : count - 1);
                const float c = std::cos(a) * radius, s = std::sin(a) * radius;
                const float3 p = axis == "y" ? float3{c, 0, -s} : axis == "x" ? float3{0, c, s} : float3{c, s, 0};
                for (float v : {p.x, p.y, p.z}) t.push(Json::number(double(v), 8));
                copy.set("rotation", quaternionAxis(axis[0], a));
            }
            copy.set("translation", t);
            out.push(copy);
            addPartNodes(doc, part, values, cid + ".", cid, material, slots, out, stack, depth);
        }
    }
    stack.erase(partId);
    require(out.size() <= kMaxExpandedNodes, "expanded document exceeds 512 nodes");
}
} // namespace

Json builtinParts() { return Json::parse(kBuiltinParts); }

Json expandParts(const Json& input) {
    const Json doc = expandGenerators(input);   // generator nodes first (Generators.cpp)
    // The result has no "parts": their parameter references are part-local and already bound.
    bool any = false;
    for (auto& n : doc["nodes"].items()) any = any || n.has("instance");
    if (!any) {
        if (!doc.has("parts")) return doc;
        Json next = doc;
        next.erase("parts");
        return next;
    }
    Json next = doc;
    Json nodes = Json::array();
    std::set<std::string> stack;
    for (auto& n : doc["nodes"].items()) expandInto(doc, n, nodes, stack, 0);
    next.set("nodes", nodes);
    // Parts may declare materials; add the ones the document does not have.
    std::set<std::string> have;
    for (auto& m : doc["materials"].items()) have.insert(m.getStr("id"));
    if (!next["materials"].isArray()) next.set("materials", Json::array());
    for (auto& p : doc["parts"].items())
        for (auto& m : p["materials"].items())
            if (have.insert(m.getStr("id")).second) next.member("materials").push(m);
    next.erase("parts");
    return next;
}

} // namespace aiverse::modeling
