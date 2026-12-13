// Modeling library M6: the authoring viewport shared by Studio, MCP and tests.
//
// previewCamera frames a model the same way for the rendered preview and for picking; pickModel casts the preview
// ray against the bind pose (node, triangle, point, face normal); gizmoEdit turns a 2D drag in that view into a node
// translation, rotation or scale written back into the document. All of it is interactive control code (one ray, one
// node per call), so it has no GPU twin.
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <cmath>
#include <limits>
namespace aiverse::modeling {
using render::float3;
using render::mat4;
using render::quat;

render::Camera previewCamera(float3 low, float3 high, float yaw, float pitch) {
    render::Camera camera;
    camera.target = (low + high) * .5f;
    const float radius = std::max(.01f, render::length(high - low) * .5f);
    camera.distance = radius * 1.08f / std::sin(camera.fovY * .5f);
    camera.zNear = camera.distance - radius * 1.05f;
    camera.zFar = camera.distance + radius * 1.05f;
    camera.minDistance = .001f;
    camera.yaw = yaw;
    camera.pitch = std::clamp(pitch, -.9f, 1.4f);
    return camera;
}

render::Camera previewCamera(const Model &model, float yaw, float pitch) {
    float3 low{}, high{};
    bool any = false;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        for (const auto &primitive : model.meshes[size_t(node.mesh)].primitives)
            for (uint32_t j = 0; j < primitive.indexCount; ++j) {
                const auto p = model.bindWorld[i].transformPoint(model.vertices[model.indices[primitive.firstIndex + j]].pos);
                if (!any) {
                    low = high = p;
                    any = true;
                }
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
    }
    return previewCamera(low, high, yaw, pitch);
}

PickHit pickModel(const Model &model, const render::Camera &camera, float x, float y, float aspect) {
    require(std::isfinite(x) && std::isfinite(y) && x >= 0 && x <= 1 && y >= 0 && y <= 1, "pick point must be 0..1");
    require(std::isfinite(aspect) && aspect > 0, "pick aspect must be positive");
    PickHit hit;
    float3 origin, dir;
    if (!camera.screenRay(x * aspect, y, aspect, 1, origin, dir)) return hit;
    float best = std::numeric_limits<float>::max();
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto &node = model.nodes[i];
        if (node.mesh < 0) continue;
        const auto &world = model.bindWorld[i];
        for (const auto &primitive : model.meshes[size_t(node.mesh)].primitives)
            for (uint32_t j = 0; j + 2 < primitive.indexCount; j += 3) {
                const uint32_t *ix = &model.indices[primitive.firstIndex + j];
                const float3 a = world.transformPoint(model.vertices[ix[0]].pos);
                const float3 b = world.transformPoint(model.vertices[ix[1]].pos);
                const float3 c = world.transformPoint(model.vertices[ix[2]].pos);
                // Möller–Trumbore, both faces (open sheets are pickable from behind).
                const float3 e1 = b - a, e2 = c - a, pv = render::cross(dir, e2);
                const float det = render::dot(e1, pv);
                if (std::fabs(det) < 1e-12f) continue;
                const float inv = 1.f / det;
                const float3 tv = origin - a;
                const float u = render::dot(tv, pv) * inv;
                if (u < 0 || u > 1) continue;
                const float3 qv = render::cross(tv, e1);
                const float v = render::dot(dir, qv) * inv;
                if (v < 0 || u + v > 1) continue;
                const float t = render::dot(e2, qv) * inv;
                if (t <= 0 || t >= best) continue;
                best = t;
                hit.hit = true;
                hit.node = int(i);
                hit.triangle = (primitive.firstIndex + j) / 3;
                hit.distance = t;
                hit.position = origin + dir * t;
                float3 n = render::normalize(render::cross(e1, e2));
                if (render::dot(n, dir) > 0) n = n * -1.f; // facing the camera
                hit.normal = n;
                hit.localNormal = render::normalize(world.inverse().transformPoint(n) - world.inverse().transformPoint({}));
            }
    }
    return hit;
}

namespace {
float3 vec3(const Json &j, float3 fallback, const char *what) {
    if (j.isNull()) return fallback;
    require(j.isArray() && j.size() == 3 && j[0].isNumber() && j[1].isNumber() && j[2].isNumber(),
            std::string("gizmo needs a plain numeric ") + what + " (bound to a parameter?)");
    return {float(j[0].toDouble()), float(j[1].toDouble()), float(j[2].toDouble())};
}
Json array3(float3 v) {
    auto a = Json::array();
    for (float c : {v.x, v.y, v.z}) a.push(Json::number(double(c), 6));
    return a;
}
// Upper 3x3 of the inverse parent world: world direction -> parent space.
float3 toParent(const mat4 &parentInverse, float3 v) {
    return parentInverse.transformPoint(v) - parentInverse.transformPoint({});
}
} // namespace

Json gizmoEdit(const Json &document, const std::string &nodeId, const std::string &mode, float dx, float dy, float yaw,
               float pitch) {
    return gizmoEdit(document, nodeId, mode, dx, dy, yaw, pitch, Json());
}

// Snapping (stage M10): move rounds the resulting translation to a grid of snap.move metres, angle rounds each drag
// turn to snap.angle degrees, scale rounds the resulting scale to steps of snap.scale.
Json gizmoEdit(const Json &document, const std::string &nodeId, const std::string &mode, float dx, float dy, float yaw,
               float pitch, const Json &snap) {
    const float moveStep = number(snap["move"], 0, "snap move"), angleStep = number(snap["angle"], 0, "snap angle"),
                scaleStep = number(snap["scale"], 0, "snap scale");
    require(moveStep >= 0 && angleStep >= 0 && scaleStep >= 0, "snap steps must not be negative");
    auto roundTo = [](float v, float step) { return step > 0 ? std::round(v / step) * step : v; };
    require(std::isfinite(dx) && std::isfinite(dy) && std::fabs(dx) <= 4 && std::fabs(dy) <= 4,
            "gizmo drag must be finite fractions of the view (|d| <= 4)");
    require(mode == "translate" || mode == "rotate" || mode == "scale", "gizmo mode is translate, rotate or scale");
    Json doc = document;
    Json *target = nullptr;
    for (auto &n : doc.member("nodes").itemsMut())
        if (n.getStr("id") == nodeId) target = &n;
    require(target != nullptr, "unknown node '" + nodeId + "' (instance children are edited on the instance node)");
    const auto built = build(document);
    const auto &model = *built.model;
    const int index = model.findNode(nodeId);
    require(index >= 0, "node is not part of the built model");
    const int parent = model.nodes[size_t(index)].parent;
    const mat4 parentInverse = parent >= 0 ? model.bindWorld[size_t(parent)].inverse() : mat4{};
    const auto camera = previewCamera(model, yaw, pitch);
    const float3 eye = camera.eye(), forward = render::normalize(camera.target - eye);
    const float3 right = render::normalize(render::cross(forward, {0, 1, 0}));
    const float3 up = render::cross(right, forward);
    if (mode == "translate") {
        // A full view width/height of drag moves by the visible extent at the target distance.
        const float extent = 2 * camera.distance * std::tan(camera.fovY * .5f);
        const float3 world = (right * dx - up * dy) * extent;
        float3 moved = vec3((*target)["translation"], {}, "translation") + toParent(parentInverse, world);
        moved = {roundTo(moved.x, moveStep), roundTo(moved.y, moveStep), roundTo(moved.z, moveStep)};
        target->set("translation", array3(moved));
    } else if (mode == "rotate") {
        // Horizontal drag turns around the view's up axis, vertical drag around its right axis; half a turn per view.
        const float pi = 3.14159265358979f;
        const Json &r = (*target)["rotation"];
        quat q{};
        if (!r.isNull()) {
            require(r.isArray() && r.size() == 4 && r[0].isNumber() && r[1].isNumber() && r[2].isNumber() && r[3].isNumber(),
                    "gizmo needs a plain numeric rotation (bound to a parameter?)");
            q = {float(r[0].toDouble()), float(r[1].toDouble()), float(r[2].toDouble()), float(r[3].toDouble())};
        }
        const float step = angleStep * pi / 180.f;
        const quat turn = quat::axisAngle(render::normalize(toParent(parentInverse, up)), roundTo(dx * pi, step)) *
                          quat::axisAngle(render::normalize(toParent(parentInverse, right)), roundTo(dy * pi, step));
        q = render::qnormalize(turn * q);
        auto a = Json::array();
        for (float c : {q.x, q.y, q.z, q.w}) a.push(Json::number(double(c), 6));
        target->set("rotation", a);
    } else {
        const float factor = std::exp(-dy * 2.f); // drag up grows
        float3 scaled = vec3((*target)["scale"], {1, 1, 1}, "scale") * factor;
        if (scaleStep > 0)
            scaled = {std::max(scaleStep, roundTo(scaled.x, scaleStep)), std::max(scaleStep, roundTo(scaled.y, scaleStep)),
                      std::max(scaleStep, roundTo(scaled.z, scaleStep))};
        target->set("scale", array3(scaled));
    }
    return doc;
}

Json pickJson(const Model &model, const PickHit &hit) {
    auto r = Json::object();
    r.set("hit", Json::fromBool(hit.hit));
    if (!hit.hit) return r;
    r.set("node", Json::string(model.nodes[size_t(hit.node)].name));
    r.set("triangle", Json::number(int64_t(hit.triangle)));
    r.set("position", array3(hit.position));
    r.set("normal", array3(hit.normal));
    r.set("distance", Json::number(double(hit.distance), 6));
    // Ready-made selection for the extrude modifier: the picked face and its coplanar neighbours.
    auto select = Json::object();
    select.set("normal", array3(hit.localNormal)); // node-local, like the geometry the modifier sees
    select.set("angle", Json::number(int64_t(10)));
    r.set("select", select);
    return r;
}
} // namespace aiverse::modeling
