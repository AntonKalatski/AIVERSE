// Modeling library: sculpt brushes on model documents (docs/modeling.md, "Sculpting").
// The brush math is Sculpt.h (CPU reference) with its GPU twin GpuSculpt.h (catalog modeling.sculpt, Tolerance). This
// file is document plumbing: stroke JSON, the "sculpt" modifier replay, appending strokes and turning a stroke drawn
// on the preview into node-local surface points (control code, one ray per input sample).
#include <aiverselib/modeling/SculptDocument.h>
#include <algorithm>
#include <cmath>

namespace aiverse::modeling {
namespace {
struct BrushName {
    const char *name;
    SculptBrush brush;
    float sign;
};
constexpr BrushName kBrushes[] = {{"pull", SculptBrush::Draw, 1},       {"push", SculptBrush::Draw, -1},
                                  {"smooth", SculptBrush::Smooth, 1},   {"flatten", SculptBrush::Flatten, 1},
                                  {"mask", SculptBrush::Mask, 1},       {"unmask", SculptBrush::Mask, -1},
                                  {"maskInvert", SculptBrush::MaskInvert, 1}, {"maskClear", SculptBrush::MaskClear, 1}};

float numberIn(const Json &v, float fallback, float lo, float hi, const std::string &what) {
    const float x = number(v, fallback, what);
    require(std::isfinite(x) && x >= lo && x <= hi, what + " must be in [" + std::to_string(lo) + "," + std::to_string(hi) + "]");
    return x;
}
uint32_t symmetryBits(const Json &v) {
    if (v.isNull()) return 0;
    require(v.isString() && v.str().size() <= 3, "sculpt symmetry is a string of axes such as \"x\" or \"xz\"");
    uint32_t bits = 0;
    for (char c : v.str()) {
        require(c == 'x' || c == 'y' || c == 'z', "sculpt symmetry axes are x, y and z");
        bits |= 1u << (c - 'x');
    }
    return bits;
}
Json num(float v) { return Json::number(double(v), 6); }
} // namespace

SculptStroke sculptStroke(const Json &j) {
    require(j.isObject(), "sculpt stroke must be an object");
    SculptStroke s;
    const auto brush = j.getStr("brush", "pull");
    const BrushName *found = nullptr;
    for (const auto &b : kBrushes)
        if (brush == b.name) found = &b;
    require(found != nullptr, "sculpt brush is push, pull, smooth, flatten, mask, unmask, maskInvert or maskClear");
    s.brush = found->brush;
    s.sign = found->sign;
    if (s.brush == SculptBrush::MaskInvert || s.brush == SculptBrush::MaskClear) return s;
    s.radius = numberIn(j["radius"], .1f, 1e-5f, 1000, "sculpt radius");
    s.strength = numberIn(j["strength"], .5f, 0, 1, "sculpt strength");
    s.spacing = numberIn(j["spacing"], .25f, .05f, 4, "sculpt spacing");
    s.symmetry = symmetryBits(j["symmetry"]);
    const auto &pts = j["points"];
    require(pts.isArray() && pts.size() >= 1 && pts.size() <= 4096, "sculpt stroke needs 1..4096 points");
    s.points.reserve(pts.size());
    for (const auto &p : pts.items()) {
        require(p.isArray() && (p.size() == 3 || p.size() == 6 || p.size() == 7),
                "sculpt point is [x,y,z], [x,y,z,nx,ny,nz] or [x,y,z,nx,ny,nz,pressure]");
        float c[7] = {0, 0, 0, 0, 1, 0, 1};
        for (size_t k = 0; k < p.size(); ++k) {
            require(p[k].isNumber(), "sculpt point values must be numbers");
            c[k] = float(p[k].toDouble());
            require(std::isfinite(c[k]) && std::fabs(c[k]) <= 1e6f, "sculpt point values must be finite");
        }
        SculptPoint q;
        q.position = {c[0], c[1], c[2]};
        q.normal = {c[3], c[4], c[5]};
        require(render::length(q.normal) > 1e-6f, "sculpt point normal must not be zero");
        q.normal = render::normalize(q.normal);
        require(c[6] >= 0 && c[6] <= 1, "sculpt pressure must be in [0,1]");
        q.pressure = c[6];
        s.points.push_back(q);
    }
    return s;
}

Json sculptStrokeJson(const SculptStroke &s) {
    auto j = Json::object();
    for (const auto &b : kBrushes)
        if (b.brush == s.brush && b.sign == s.sign) j.set("brush", Json::string(b.name));
    if (s.brush == SculptBrush::MaskInvert || s.brush == SculptBrush::MaskClear) return j;
    j.set("radius", num(s.radius));
    j.set("strength", num(s.strength));
    j.set("spacing", num(s.spacing));
    std::string sym;
    for (int k = 0; k < 3; ++k)
        if (s.symmetry & (1u << k)) sym += char('x' + k);
    if (!sym.empty()) j.set("symmetry", Json::string(sym));
    auto pts = Json::array();
    for (const auto &p : s.points) {
        auto a = Json::array();
        for (float v : {p.position.x, p.position.y, p.position.z, p.normal.x, p.normal.y, p.normal.z, p.pressure}) a.push(num(v));
        pts.push(a);
    }
    j.set("points", pts);
    return j;
}

bool sculptOperation(Mesh &m, const Json &op) {
    if (op.getStr("kind") != "sculpt") return false;
    const auto &strokes = op["strokes"];
    require(strokes.isNull() || (strokes.isArray() && strokes.size() <= 4096), "sculpt strokes must be an array of at most 4096 strokes");
    if (m.indices.empty()) return true;
    const auto topology = meshTopology(m);
    std::vector<SculptDab> dabs;
    if (strokes.isArray())
        for (const auto &j : strokes.items()) {
            const auto d = sculptDabs(sculptStroke(j));
            dabs.insert(dabs.end(), d.begin(), d.end());
            require(dabs.size() <= kSculptMaxDabs, "sculpt modifier exceeds 65536 dabs; add a new sculpt modifier after remeshing");
        }
    require(double(dabs.size()) * double(topology.positions.size()) <= kSculptMaxWork,
            "sculpt work budget exceeded (welded vertices x dabs > 5e8)");
    const auto state = sculptApply(topology, sculptState(topology.positions), dabs);
    std::vector<render::float3> moved(state.size());
    for (size_t i = 0; i < state.size(); ++i) moved[i] = {state[i].x, state[i].y, state[i].z};
    scatterPositions(m, topology, moved);
    if (op.getBool("showMask", false))
        for (size_t i = 0; i < m.vertices.size(); ++i) {
            // Masked areas tinted towards dark red (RGBA8 linear), for authoring views only.
            const float k = .7f * state[topology.remap[i]].w;
            auto &c = m.vertices[i].color;
            const float tint[3] = {.75f, .12f, .12f};
            uint32_t out = c & 0xff000000u;
            for (int ch = 0; ch < 3; ++ch) {
                const float v = float((c >> (8 * ch)) & 0xffu) / 255.f;
                out |= uint32_t(std::lround(std::clamp(v + (tint[ch] - v) * k, 0.f, 1.f) * 255.f)) << (8 * ch);
            }
            c = out;
        }
    modifier(m, Json::parse(R"({"kind":"normals"})"));
    return true;
}

Json sculptDocument(const Json &document, const std::string &nodeId, const Json &stroke) {
    const auto parsed = sculptStroke(stroke);   // validates before the document changes
    Json doc = document;
    Json *target = nullptr;
    for (auto &n : doc.member("nodes").itemsMut())
        if (n.getStr("id") == nodeId) target = &n;
    require(target != nullptr, "unknown node '" + nodeId + "'");
    require(!target->has("instance"), "sculpt an instance's part nodes, not the instance node '" + nodeId + "'");
    require((*target)["geometry"].isObject(), "node '" + nodeId + "' has no geometry to sculpt");
    auto &geometry = target->member("geometry");
    if (!geometry["modifiers"].isArray()) geometry.set("modifiers", Json::array());
    auto &mods = geometry.member("modifiers");
    if (!mods.size() || mods[mods.size() - 1].getStr("kind") != "sculpt") {
        require(mods.size() < 64, "node has too many modifiers");
        auto m = Json::object();
        m.set("kind", Json::string("sculpt"));
        m.set("strokes", Json::array());
        mods.push(m);
    }
    auto &last = mods.at(mods.size() - 1);
    if (!last["strokes"].isArray()) last.set("strokes", Json::array());
    require(last["strokes"].size() < 4096, "sculpt modifier holds 4096 strokes; remesh and start a new one");
    last.member("strokes").push(sculptStrokeJson(parsed));
    return doc;
}

Json sculptScreenStroke(const Json &document, const Json &request) {
    const auto built = build(document);
    const auto &model = *built.model;
    const float yaw = number(request["yaw"], .65f, "yaw"), pitch = number(request["pitch"], .4f, "pitch");
    const float aspect = number(request["aspect"], 1, "aspect");
    const auto camera = previewCamera(model, yaw, pitch);
    const auto &pts = request["points"];
    require(pts.isArray() && pts.size() >= 1 && pts.size() <= 4096, "sculpt needs 1..4096 view points [x, y, pressure?]");
    std::string node = request.getStr("node");
    int index = node.empty() ? -1 : model.findNode(node);
    require(node.empty() || index >= 0, "unknown node '" + node + "'");
    auto out = Json::array();
    size_t dropped = 0;
    render::mat4 toLocal{};
    for (const auto &p : pts.items()) {
        require(p.isArray() && (p.size() == 2 || p.size() == 3) && p[0].isNumber() && p[1].isNumber() && (p.size() == 2 || p[2].isNumber()),
                "sculpt view point is [x, y] or [x, y, pressure]");
        const float x = std::clamp(float(p[0].toDouble()), 0.f, 1.f), y = std::clamp(float(p[1].toDouble()), 0.f, 1.f);
        const float pressure = p.size() == 3 ? std::clamp(float(p[2].toDouble()), 0.f, 1.f) : 1.f;
        const auto hit = pickModel(model, camera, x, y, aspect);
        if (!hit.hit || (index >= 0 && hit.node != index)) { ++dropped; continue; }
        if (index < 0) {
            index = hit.node;
            node = model.nodes[size_t(index)].name;
        }
        toLocal = model.bindWorld[size_t(index)].inverse();
        const auto local = toLocal.transformPoint(hit.position);
        auto a = Json::array();
        for (float v : {local.x, local.y, local.z, hit.localNormal.x, hit.localNormal.y, hit.localNormal.z, pressure}) a.push(num(v));
        out.push(a);
    }
    auto r = Json::object();
    r.set("used", Json::number(int64_t(out.size())));
    r.set("dropped", Json::number(int64_t(dropped)));
    if (out.size() == 0) {
        r.set("node", Json::string(""));
        return r;
    }
    auto stroke = Json::object();
    stroke.set("brush", Json::string(request.getStr("brush", "pull")));
    float radius = 0;
    if (request.has("radiusView")) {
        const float view = numberIn(request["radiusView"], .05f, 1e-4f, 1, "sculpt radiusView");
        const float world = view * 2 * camera.distance * std::tan(camera.fovY * .5f);
        const auto &w = model.bindWorld[size_t(index)];
        const float scale = (render::length(w.transformDir({1, 0, 0})) + render::length(w.transformDir({0, 1, 0})) +
                             render::length(w.transformDir({0, 0, 1}))) / 3.f;
        radius = world / std::max(scale, 1e-6f);
    } else
        radius = numberIn(request["radius"], .1f, 1e-5f, 1000, "sculpt radius");
    stroke.set("radius", num(radius));
    for (const char *k : {"strength", "spacing", "symmetry"})
        if (request.has(k)) stroke.set(k, request[k]);
    stroke.set("points", out);
    r.set("node", Json::string(node));
    r.set("stroke", stroke);
    return r;
}
} // namespace aiverse::modeling
