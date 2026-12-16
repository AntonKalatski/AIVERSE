// glTF 2.0 primitives shared by the independent mesh and scan loaders.
#pragma once
#include "Math3D.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace aiverse::render::gltf {

// Decompose a column-major TRS matrix (glTF guarantees no shear / projection).
inline void decompose(const mat4& m, float3& t, quat& r, float3& s) {
    t = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    float3 c0{m.at(0, 0), m.at(1, 0), m.at(2, 0)}, c1{m.at(0, 1), m.at(1, 1), m.at(2, 1)}, c2{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
    s = {length(c0), length(c1), length(c2)};
    if (dot(cross(c0, c1), c2) < 0) s.x = -s.x;
    if (s.x != 0) c0 = c0 * (1 / s.x);
    if (s.y != 0) c1 = c1 * (1 / s.y);
    if (s.z != 0) c2 = c2 * (1 / s.z);
    const float tr = c0.x + c1.y + c2.z;
    if (tr > 0) {
        float k = std::sqrt(tr + 1) * 2;
        r = {(c1.z - c2.y) / k, (c2.x - c0.z) / k, (c0.y - c1.x) / k, k / 4};
    } else if (c0.x > c1.y && c0.x > c2.z) {
        float k = std::sqrt(1 + c0.x - c1.y - c2.z) * 2;
        r = {k / 4, (c1.x + c0.y) / k, (c2.x + c0.z) / k, (c1.z - c2.y) / k};
    } else if (c1.y > c2.z) {
        float k = std::sqrt(1 + c1.y - c0.x - c2.z) * 2;
        r = {(c1.x + c0.y) / k, k / 4, (c2.y + c1.z) / k, (c2.x - c0.z) / k};
    } else {
        float k = std::sqrt(1 + c2.z - c0.x - c1.y) * 2;
        r = {(c2.x + c0.z) / k, (c2.y + c1.z) / k, k / 4, (c0.y - c1.x) / k};
    }
    r = qnormalize(r);
}

inline int compSize(int ct) { return ct == 5120 || ct == 5121 ? 1 : ct == 5122 || ct == 5123 ? 2 : 4; }
inline double readComp(const uint8_t* p, int ct, bool norm) {
    switch (ct) {
        case 5120: { int8_t v; std::memcpy(&v, p, 1); return norm ? std::max(v / 127.0, -1.0) : v; }
        case 5121: return norm ? *p / 255.0 : *p;
        case 5122: { int16_t v; std::memcpy(&v, p, 2); return norm ? std::max(v / 32767.0, -1.0) : v; }
        case 5123: { uint16_t v; std::memcpy(&v, p, 2); return norm ? v / 65535.0 : v; }
        case 5125: { uint32_t v; std::memcpy(&v, p, 4); return v; }
        case 5126: { float v; std::memcpy(&v, p, 4); return v; }
    }
    return 0;
}

} // namespace aiverse::render::gltf
