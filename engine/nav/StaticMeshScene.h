#pragma once
// GPU-TWIN: exempt — level-load decoding of static indexed triangle data.
// Read an untransformed mesh asset in physics::Scene JSON format. Reject mixed
// scenes instead of silently omitting colliders. NAV generation owns walkability.
#include "NavMeshGeneration.h"
#include "engine/data/Json.h"


namespace aiverse::nav {

inline std::vector<GenTriangle> staticMeshSceneTriangles(const Json& scene) {
    const Json& bodies = scene["bodies"];
    if (!bodies.isArray() || bodies.size() != 1) throw JsonError("expected one static mesh");
    const Json& body = bodies[0];
    if (body.getStr("id").empty() || body.getStr("motion") != "static" || body.getStr("shape") != "mesh" ||
        body.has("position") || body.has("axis") || body.has("angle") || body.getBool("sensor"))
        throw JsonError("expected a static mesh with baked coordinates");
    const Json& v = body["vertices"];
    const Json& ix = body["indices"];
    if (!v.isArray() || v.size() < 3 || v.size() > 65536 || !ix.isArray() || !ix.size() ||
        ix.size() % 3 || ix.size() / 3 > 131072) throw JsonError("invalid static mesh size");

    std::vector<Vec3> vertices;
    vertices.reserve(v.size());
    for (const auto& p : v.items()) {
        if (!p.isArray() || p.size() != 3) throw JsonError("expected a three-component vertex");
        for (const auto& n : p.items())
            if (!n.isNumber() || n.fx() < Real::fromInt(-100000) || n.fx() > Real::fromInt(100000)) throw JsonError("invalid mesh coordinate");
        vertices.push_back({p[0].fx(), p[1].fx(), p[2].fx()});
    }
    auto vertex = [&](size_t i) {
        const int64_t index = ix[i].integer(-1);
        if (index < 0 || size_t(index) >= v.size() || ix[i].numberLiteral().find_first_of(".eE") != std::string::npos)
            throw JsonError("invalid static mesh index");
        return vertices[size_t(index)];
    };
    std::vector<GenTriangle> result;
    result.reserve(ix.size() / 3);
    for (size_t i = 0; i < ix.size(); i += 3)
        result.push_back({vertex(i), vertex(i + 1), vertex(i + 2)});
    return result;
}

} // namespace aiverse::nav
