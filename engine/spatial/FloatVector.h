// Float math for rendering/tools ONLY. Never use inside the simulation (see engine/core/Fixed.h).
#pragma once
#include <cmath>

namespace aiverse::render {

struct float2 { float x = 0, y = 0; };
struct float3 {
    float x = 0, y = 0, z = 0;
    float3 operator+(float3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    float3 operator-(float3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    float3 operator*(float s) const { return {x * s, y * s, z * s}; }
    float3 operator-() const { return {-x, -y, -z}; }
    float3& operator+=(float3 o) { x += o.x; y += o.y; z += o.z; return *this; }
};
struct float4 { float x = 0, y = 0, z = 0, w = 0; };

inline float dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float3 cross(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(float3 a) { return std::sqrt(dot(a, a)); }
inline float3 normalize(float3 a) { float l = length(a); return l > 1e-8f ? a * (1.0f / l) : float3{0, 1, 0}; }
inline float3 lerp(float3 a, float3 b, float t) { return a + (b - a) * t; }
inline float3 mul(float3 a, float3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float3 min3(float3 a, float3 b) { return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z}; }
inline float3 max3(float3 a, float3 b) { return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z}; }
} // namespace aiverse::render
