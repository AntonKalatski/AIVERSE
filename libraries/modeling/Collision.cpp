// Modeling library M8: collision shapes for the Box3D physics wrapper (engine/physics, docs/physics.md).
//
// collisionShapes fits one primitive per visible node (box in the node frame, sphere or capsule along the longest
// box axis; the smallest of them by volume) and one primitive for the whole model, and can return the welded world
// triangle mesh for static bodies. physicsBodies turns them into "bodies" entries of the physics scene JSON. Fitting
// runs once per authoring request (rare, authoring-time), so it is out of the GPU twin rule's scope.
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
namespace aiverse::modeling {
namespace {
constexpr float kPi = 3.14159265358979f;
Json vec(float3 v) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(Json::number(double(c), 5));
    return a;
}
Json quatJson(quat q) {
    auto a = Json::array();
    for (float c : {q.x, q.y, q.z, q.w}) a.push(Json::number(double(c), 6));
    return a;
}
// Rotation of an orthonormal right-handed basis (columns x, y, z).
quat fromBasis(float3 x, float3 y, float3 z) {
    const float t = x.x + y.y + z.z;
    quat q;
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1 + x.x - y.y - z.z) * 2;
        q = {s / 4, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (y.y > z.z) {
        const float s = std::sqrt(1 + y.y - x.x - z.z) * 2;
        q = {(y.x + x.y) / s, s / 4, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1 + z.z - x.x - y.y) * 2;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, s / 4, (x.y - y.x) / s};
    }
    return qnormalize(q);
}
struct Fit {
    std::string shape;
    float3 position{}, size{};
    quat rotation{};
    float radius = 0, halfHeight = 0, volume = 0;
};
Json fitJson(const Fit &f, double meshVolume) {
    auto j = Json::object();
    j.set("shape", Json::string(f.shape));
    j.set("position", vec(f.position));
    j.set("rotation", quatJson(f.rotation));
    if (f.shape == "box") j.set("size", vec(f.size));
    else j.set("radius", Json::number(double(f.radius), 5));
    if (f.shape == "capsule") j.set("halfHeight", Json::number(double(f.halfHeight), 5));
    j.set("volume", Json::number(double(f.volume), 6));
    // How much larger the shape is than the closed mesh it wraps (0 = exact); null for open meshes.
    if (meshVolume > 1e-12) j.set("excess", Json::number(double(f.volume) / meshVolume - 1, 3));
    return j;
}
// Smallest of box / sphere / capsule around `points`, the box in the frame (origin, axes) given.
Fit fitPoints(const std::vector<float3> &points, float3 axis[3]) {
    float3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto p : points) {
        const float3 l{dot(p, axis[0]), dot(p, axis[1]), dot(p, axis[2])};
        lo = {std::min(lo.x, l.x), std::min(lo.y, l.y), std::min(lo.z, l.z)};
        hi = {std::max(hi.x, l.x), std::max(hi.y, l.y), std::max(hi.z, l.z)};
    }
    const float3 mid = (lo + hi) * .5f, ext = hi - lo;
    const float3 centre = axis[0] * mid.x + axis[1] * mid.y + axis[2] * mid.z;
    const quat frame = fromBasis(axis[0], axis[1], axis[2]);
    Fit box;
    box.shape = "box";
    box.position = centre;
    box.rotation = frame;
    box.size = {std::max(ext.x, .02f), std::max(ext.y, .02f), std::max(ext.z, .02f)};
    box.volume = box.size.x * box.size.y * box.size.z;
    Fit sphere;
    sphere.shape = "sphere";
    sphere.position = centre;
    for (auto p : points) sphere.radius = std::max(sphere.radius, length(p - centre));
    sphere.radius = std::max(sphere.radius, .01f);
    sphere.volume = 4.f / 3.f * kPi * sphere.radius * sphere.radius * sphere.radius;
    // Capsule along the longest box axis (Box3D capsules run along local Y).
    const int along = ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2;
    const float3 a = axis[along];
    Fit capsule;
    capsule.shape = "capsule";
    capsule.position = centre;
    float radius = 0;
    for (auto p : points) {
        const float3 d = p - centre;
        radius = std::max(radius, length(d - a * dot(d, a)));
    }
    radius = std::max(radius, .01f);
    // Smallest half height whose end caps still contain every point.
    float half = 0;
    for (auto p : points) {
        const float3 d = p - centre;
        const float t = std::fabs(dot(d, a)), r = length(d - a * dot(d, a));
        half = std::max(half, t - std::sqrt(std::max(0.f, radius * radius - r * r)));
    }
    capsule.radius = radius;
    capsule.halfHeight = std::max(half, .01f);
    const float3 u = axis[(along + 1) % 3], w = axis[(along + 2) % 3];
    capsule.rotation = fromBasis(w, a, u); // local Y -> capsule axis
    capsule.volume = kPi * radius * radius * (2 * capsule.halfHeight) + 4.f / 3.f * kPi * radius * radius * radius;
    Fit best = box;
    if (sphere.volume < best.volume) best = sphere;
    if (capsule.volume < best.volume) best = capsule;
    return best;
}
double closedVolume(const std::vector<float3> &tri) {
    double v = 0;
    for (size_t i = 0; i + 2 < tri.size(); i += 3) v += dot(tri[i], cross(tri[i + 1], tri[i + 2])) / 6.;
    return std::fabs(v);
}
} // namespace

Json collisionShapes(const Model &model, const Json &options) {
    const auto mode = options.getStr("mode", "primitives");
    require(mode == "primitives" || mode == "mesh", "collision mode is primitives or mesh");
    auto shapes = Json::array();
    std::vector<float3> all, allTriangles;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        std::vector<float3> points, triangles;
        const auto &w = model.bindWorld[i];
        for (const auto &p : model.meshes[size_t(node.mesh)].primitives)
            for (uint32_t j = 0; j < p.indexCount; ++j)
                triangles.push_back(w.transformPoint(model.vertices[model.indices[p.firstIndex + j]].pos));
        if (triangles.empty()) continue;
        points = triangles;
        // Node frame axes (rotation of the node, scale removed) give tight boxes for rotated parts.
        float3 axis[3];
        for (int k = 0; k < 3; ++k) {
            const float3 col = w.transformPoint(float3{k == 0 ? 1.f : 0.f, k == 1 ? 1.f : 0.f, k == 2 ? 1.f : 0.f}) -
                               w.transformPoint({});
            axis[k] = length(col) > 1e-8f ? normalize(col) : float3{k == 0 ? 1.f : 0.f, k == 1 ? 1.f : 0.f, k == 2 ? 1.f : 0.f};
        }
        if (dot(cross(axis[0], axis[1]), axis[2]) < 0) axis[2] = axis[2] * -1.f; // mirrored node: keep a rotation
        auto j = fitJson(fitPoints(points, axis), closedVolume(triangles));
        j.set("node", Json::string(node.name));
        shapes.push(j);
        all.insert(all.end(), points.begin(), points.end());
        allTriangles.insert(allTriangles.end(), triangles.begin(), triangles.end());
    }
    require(!all.empty(), "model has no geometry to collide with");
    auto out = Json::object();
    out.set("shapes", shapes);
    float3 world[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    out.set("whole", fitJson(fitPoints(all, world), closedVolume(allTriangles)));
    if (mode == "mesh") {
        // Welded world triangles (exact positions) for a static mesh body; Box3D meshes allow 65536 vertices.
        std::map<std::tuple<float, float, float>, int64_t> index;
        auto vertices = Json::array(), indices = Json::array();
        for (auto p : allTriangles) {
            auto [it, added] = index.emplace(std::make_tuple(p.x, p.y, p.z), int64_t(index.size()));
            if (added) vertices.push(vec(p));
            indices.push(Json::number(it->second));
        }
        require(vertices.size() <= 65536 && indices.size() / 3 <= 131072,
                "collision mesh exceeds 65536 vertices / 131072 triangles; decimate or use primitives");
        auto mesh = Json::object();
        mesh.set("vertices", vertices);
        mesh.set("indices", indices);
        out.set("mesh", mesh);
    }
    return out;
}

Json physicsBodies(const Json &collision, const std::string &prefix, const std::string &motion, float3 origin) {
    require(motion == "static" || motion == "dynamic" || motion == "kinematic", "motion is static, dynamic or kinematic");
    auto bodies = Json::array();
    auto body = [&](const Json &s, const std::string &id) {
        auto b = Json::object();
        b.set("id", Json::string(id));
        b.set("motion", Json::string(motion));
        b.set("shape", s["shape"]);
        const float3 p{float(s["position"][0].toDouble()), float(s["position"][1].toDouble()), float(s["position"][2].toDouble())};
        b.set("position", vec(p + origin));
        // The physics scene format takes an axis and an angle.
        quat q{float(s["rotation"][0].toDouble()), float(s["rotation"][1].toDouble()), float(s["rotation"][2].toDouble()),
               float(s["rotation"][3].toDouble())};
        if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
        const float sn = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
        if (sn > 1e-6f) {
            b.set("axis", vec(float3{q.x, q.y, q.z} * (1 / sn)));
            b.set("angle", Json::number(double(2 * std::atan2(sn, q.w)), 6));
        }
        if (s.has("size")) b.set("size", s["size"]);
        if (s.has("radius")) b.set("radius", s["radius"]);
        if (s.has("halfHeight")) b.set("halfHeight", s["halfHeight"]);
        bodies.push(b);
    };
    if (motion == "static" && collision["mesh"].isObject()) {
        auto b = Json::object();
        b.set("id", Json::string(prefix));
        b.set("motion", Json::string("static"));
        b.set("shape", Json::string("mesh"));
        b.set("position", vec(origin));
        b.set("vertices", collision["mesh"]["vertices"]);
        b.set("indices", collision["mesh"]["indices"]);
        bodies.push(b);
    } else if (motion == "static") {
        // Static scenery: one body per part keeps the real outline (chair legs, table top).
        for (auto &s : collision["shapes"].items()) body(s, prefix + "." + s.getStr("node"));
    } else {
        // A moving object is one body: the physics wrapper has one shape per body.
        body(collision["whole"], prefix);
    }
    return bodies;
}
} // namespace aiverse::modeling
