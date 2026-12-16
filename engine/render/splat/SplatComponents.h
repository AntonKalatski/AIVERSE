// Splat scene ECS component (stage G5, docs/splats.md). A scan placed in a scene is an Entity with
//   SplatScene  which scan (content-relative .aspl / .ply / .spz / .splat) and how it sits on the entity.
// The scan is presentation: no simulation system reads it; collision and navigation come from a proxy mesh
// (G6). Integers only in the persisted component (millimetres, millidegrees, permille). Schema
// aiverse.splat.scene v1 (registerSplatComponents).
#pragma once
#include "engine/core/Archive.h"
#include "engine/render/Math3D.h"
#include "engine/sim/PersistentEcs.h"
#include <cmath>
#include <cstdint>
#include <string>

namespace aiverse::render::splat {

struct SplatScene {
    std::string path;                       // content-relative path of the scan
    int32_t offsetMm[3] = {0, 0, 0};        // from the entity origin, in the entity's frame
    int32_t rotationMilliDeg[3] = {0, 0, 0};// yaw (Y), pitch (X), roll (Z), applied in that order
    int32_t scalePermille = 1000;           // uniform scale, 1000 = 1
    int32_t lodBiasPermille = 1000;         // SplatRenderer::setLodBias x 1000; 0 = no LOD
    bool visible = true;
    bool operator==(const SplatScene&) const = default;
};

inline constexpr char kSplatSceneSchema[] = "aiverse.splat.scene";

inline void io(Archive& a, SplatScene& s) {
    io(a, s.path);
    for (int k = 0; k < 3; ++k) io(a, s.offsetMm[k]);
    for (int k = 0; k < 3; ++k) io(a, s.rotationMilliDeg[k]);
    io(a, s.scalePermille);
    io(a, s.lodBiasPermille);
    uint8_t flags = s.visible ? 1 : 0;
    io(a, flags);
    s.visible = flags & 1;
}

inline void registerSplatComponents(PersistentEcsRegistry& registry, World& world) {
    registry.registerComponent<SplatScene>(world, kSplatSceneSchema, 1);
}

// Scan -> entity frame: translate(offset) * yaw * pitch * roll * scale.
inline mat4 splatSceneLocal(const SplatScene& s) {
    constexpr float kDeg = 3.14159265358979f / 180000.0f;
    const float sc = float(s.scalePermille) / 1000.0f;
    return mat4::translate({float(s.offsetMm[0]) / 1000.0f, float(s.offsetMm[1]) / 1000.0f, float(s.offsetMm[2]) / 1000.0f}) *
           mat4::rotateY(float(s.rotationMilliDeg[0]) * kDeg) * mat4::rotateX(float(s.rotationMilliDeg[1]) * kDeg) *
           mat4::rotateZ(float(s.rotationMilliDeg[2]) * kDeg) * mat4::scale({sc, sc, sc});
}

// Shared by the client and static asset export. Entities face +X, scan forward is -Z.
// GPU-TWIN: exempt — one transform per placement using the standard render matrices.
inline mat4 splatSceneWorld(const SplatScene& s, float3 position, float3 facing) {
    return mat4::translate(position) * mat4::rotateY(std::atan2(-facing.z, facing.x) - 1.5707963f) *
           splatSceneLocal(s);
}

} // namespace aiverse::render::splat
