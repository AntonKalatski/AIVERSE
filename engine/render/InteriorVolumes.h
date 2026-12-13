// Interior volumes: where the uniform hemisphere ambient (Lighting sky / ground colours, or the model
// environment IBL band) is the open sky seen through walls and roofs, an interior volume says how much sky
// that room really sees. Rooms are boxes turned about +Y; a doorway (portal) lets the outside ambient in again near it,
// on surfaces that face it. GPU-free data, JSON and the CPU twin of the shader function; LightSystem packs
// up to kMaxInteriorVolumes into the light block (LightShaders.h interiorSky, GLSL and MSL).
//
// Visibility of the hemisphere ambient at p (normal n): the minimum over volumes of
//   mix(1, inside', w),  w = 1 inside the box (centre, half size, local X axis = (cos yaw, 0, sin yaw)), falling to 0 at `blend` metres outside it (author the box to
//   enclose the room's walls: walls seen from outside are then untouched past the blend),
//   inside' = mix(skyVisibility, 1, near^2 * facing),  near = 1 - smoothstep(0, portalRadius, |portal - p|),
//   facing = 0.5 + 0.5 dot(n, toward portal).
// Static per frame (no noise, no history). Indirect light of the dynamic GI / baked grid is not changed.
// Recipe / map key "interiorVolumes": [{"center": [x,y,z], "halfSize": [x,y,z], "yawDegrees": 0,
//   "skyVisibility": 0.03, "blend": 0.3, "portal": {"point": [x,y,z], "radius": 4}}]; "yawDegrees" turns the box's
//   local X axis from world +X toward world +Z.
// Optional "fill" (0..16): a floor under the ambient visibility inside the box (fading over `blend`), for sky
//   light the baked grid misses, such as soil under grass in a sunlit planter. Above 1 it scales the scene's
//   hemisphere ambient up there (a sky weaker than the sun shines into this box). Use skyVisibility 1 with it.
#pragma once
#include "Math3D.h"
#include "../data/Json.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::render {

struct InteriorVolume {
    float3 center{}, halfSize{1, 1, 1};
    float yawRadians = 0;          // local X axis = (cos, 0, sin)
    float skyVisibility = 0.05f;   // share of the hemisphere ambient deep inside (0 = closed room)
    float blend = 0.3f;            // metres outside the box over which the volume fades out
    float3 portal{};               // doorway centre (with portalRadius > 0)
    float portalRadius = 0;        // reach of the outside ambient through the doorway, 0 = none
    float fill = 0;                // floor under the ambient visibility in the box (sky light the baked grid misses), 0 = none
};

constexpr int kMaxInteriorVolumes = 12;

namespace interior_volume {

inline std::string validate(const InteriorVolume& v) {
    for(float c : {v.center.x, v.center.y, v.center.z, v.halfSize.x, v.halfSize.y, v.halfSize.z, v.yawRadians, v.portal.x, v.portal.y,
                   v.portal.z, v.skyVisibility, v.blend, v.portalRadius, v.fill})
        if(!std::isfinite(c)) return "interior volume: non-finite value";
    if(!(v.halfSize.x > 0 && v.halfSize.y > 0 && v.halfSize.z > 0)) return "interior volume: halfSize must be positive";
    if(v.skyVisibility < 0 || v.skyVisibility > 1) return "interior volume: skyVisibility must be 0..1";
    if(v.fill < 0 || v.fill > 16) return "interior volume: fill must be 0..16";
    if(v.blend < 0.01f || v.blend > 10) return "interior volume: blend must be 0.01..10 m";
    if(v.portalRadius < 0 || v.portalRadius > 100) return "interior volume: portal radius must be 0..100 m";
    return {};
}

inline std::vector<InteriorVolume> parse(const Json& list) {
    std::vector<InteriorVolume> out;
    if(list.isNull()) return out;
    if(!list.isArray()) throw std::runtime_error("interiorVolumes must be an array");
    if(list.size() > size_t(kMaxInteriorVolumes)) throw std::runtime_error("interiorVolumes: at most " + std::to_string(kMaxInteriorVolumes));
    auto v3 = [](const Json& j, const char* what) {
        if(!j.isArray() || j.size() != 3) throw std::runtime_error(std::string("interior volume: ") + what + " needs [x, y, z]");
        return float3{float(j[0].toDouble()), float(j[1].toDouble()), float(j[2].toDouble())};
    };
    for(const auto& j : list.items()) {
        InteriorVolume v;
        v.center = v3(j["center"], "center");
        v.halfSize = v3(j["halfSize"], "halfSize");
        v.yawRadians = float(j["yawDegrees"].toDouble(0) * 0.017453292519943295);
        v.skyVisibility = float(j["skyVisibility"].toDouble(v.skyVisibility));
        v.blend = float(j["blend"].toDouble(v.blend));
        v.fill = float(j["fill"].toDouble(v.fill));
        if(j.has("portal")) {
            v.portal = v3(j["portal"]["point"], "portal.point");
            v.portalRadius = float(j["portal"]["radius"].toDouble(4));
        }
        if(const auto error = validate(v); !error.empty()) throw std::runtime_error(error);
        out.push_back(v);
    }
    return out;
}

// CPU twin of the shader's interiorSky (tests, tools).
inline float skyVisibility(const std::vector<InteriorVolume>& volumes, float3 p, float3 n) {
    auto smooth = [](float e0, float e1, float x) { const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f); return t * t * (3 - 2 * t); };
    float vis = 1;
    for(size_t i = 0; i < volumes.size() && i < size_t(kMaxInteriorVolumes); ++i) {
        const auto& v = volumes[i];
        const float3 q = p - v.center;
        const float c = std::cos(v.yawRadians), s = std::sin(v.yawRadians);
        const float3 local{q.x * c + q.z * s, q.y, -q.x * s + q.z * c};
        const float3 o{std::max(std::abs(local.x) - v.halfSize.x, 0.0f), std::max(std::abs(local.y) - v.halfSize.y, 0.0f),
                       std::max(std::abs(local.z) - v.halfSize.z, 0.0f)};
        const float w = 1 - smooth(0, std::max(v.blend, 1e-3f), std::sqrt(dot(o, o)));
        if(w <= 0) continue;
        float inside = v.skyVisibility;
        if(v.portalRadius > 0) {
            const float3 d = v.portal - p;
            const float r = std::sqrt(dot(d, d));
            const float nearPortal = 1 - smooth(0, v.portalRadius, r);
            const float facing = 0.5f + 0.5f * (r > 1e-4f ? dot(n, d) / r : 1.0f);
            inside = inside + (1 - inside) * nearPortal * nearPortal * facing;
        }
        vis = std::min(vis, 1 + (inside - 1) * w);
    }
    return vis;
}

// Light block layout: info (x = count) + 4 vec4 per volume
// (centre.xyz, skyVisibility | halfSize.xyz, blend | portal.xyz, radius | cos yaw, sin yaw, fill, 0).
inline void pack(const std::vector<InteriorVolume>& volumes, float info[4], float (*out)[4]) {
    const int count = int(std::min(volumes.size(), size_t(kMaxInteriorVolumes)));
    info[0] = float(count); info[1] = info[2] = info[3] = 0;
    for(int i = 0; i < kMaxInteriorVolumes * 4; ++i) out[i][0] = out[i][1] = out[i][2] = out[i][3] = 0;
    for(int i = 0; i < count; ++i) {
        const auto& v = volumes[size_t(i)];
        float* a = out[i * 4]; float* b = out[i * 4 + 1]; float* c = out[i * 4 + 2]; float* d = out[i * 4 + 3];
        a[0] = v.center.x; a[1] = v.center.y; a[2] = v.center.z; a[3] = v.skyVisibility;
        b[0] = v.halfSize.x; b[1] = v.halfSize.y; b[2] = v.halfSize.z; b[3] = v.blend;
        c[0] = v.portal.x; c[1] = v.portal.y; c[2] = v.portal.z; c[3] = v.portalRadius;
        d[0] = std::cos(v.yawRadians); d[1] = std::sin(v.yawRadians); d[2] = v.fill;
    }
}

} // namespace interior_volume
} // namespace aiverse::render
