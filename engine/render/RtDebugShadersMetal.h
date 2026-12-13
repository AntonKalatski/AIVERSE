// Metal ray tracing debug kernel (RtScene debug view). Same uniforms, modes and output as the
// GLSL kernel in RtDebugShaders.h. Uses <metal_raytracing> (MSL 2.4+, macOS 12 / iOS 15):
// cannot be compiled on Linux -- VERIFY ON A MAC (the device compiles it at run time through
// Device::createCompute; a failure is logged as "[rt] debug kernel: ..." and the view stays off).
//
// Bindings (Metal compute conventions of the RHI): output texture(0) written with
// bindComputeStorageTexture(0), uniforms [[buffer(8)]] (setComputeUniforms), scene TLAS
// [[buffer(10)]] (bindComputeAccel(0, tlas)). Grid: dispatch(width, height) -> thread (x, y).
#pragma once
#include "engine/gfx/MetalShaderSource.h"

namespace aiverse::render::rt_debug {

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kComputeMetal = "";
#else
inline constexpr const char* kComputeMetal = R"(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;

struct U { float4x4 invViewProj; float4 eye; float4 params; float4 params2; };

static float3 hashColor(uint v) {
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    v = (v >> 22u) ^ v;
    return float3(float(v & 255u), float((v >> 8u) & 255u), float((v >> 16u) & 255u)) / 255.0 * 0.75 + 0.2;
}

struct Hit { bool hit; float t; uint custom; uint prim; };

// Nearest hit; alpha-tested (non-opaque) geometry is accepted (no intersection functions here:
// force_opacity(opaque) treats every triangle as opaque).
static Hit traceScene(instance_acceleration_structure scene, float3 o, float3 d, uint cullMask) {
    ray r(o, d, 0.0f, 1.0e30f);
    intersector<triangle_data, instancing> isect;
    isect.force_opacity(forced_opacity::opaque);
    isect.assume_geometry_type(geometry_type::triangle);
    intersection_result<triangle_data, instancing> res = isect.intersect(r, scene, cullMask);
    Hit h; h.hit = res.type != intersection_type::none; h.t = res.distance;
    h.custom = res.user_instance_id;
    h.prim = res.primitive_id + res.geometry_id * 65537u;
    return h;
}

kernel void cs_main(texture2d<float, access::write> image0 [[texture(0)]],
                    constant U& u [[buffer(8)]],
                    instance_acceleration_structure scene [[buffer(10)]],
                    uint2 p [[thread_position_in_grid]]) {
    if (p.x >= uint(u.params.x) || p.y >= uint(u.params.y)) return;
    float2 ndc = float2((float(p.x) + 0.5) / u.params.x * 2.0 - 1.0, 1.0 - (float(p.y) + 0.5) / u.params.y * 2.0);
    float4 n = u.invViewProj * float4(ndc, u.params2.x, 1.0);
    float4 f = u.invViewProj * float4(ndc, 1.0, 1.0);
    float3 o = n.xyz / n.w, d = normalize(f.xyz / f.w - o);
    int mode = int(u.params.z + 0.5);
    float3 c = mix(float3(0.02, 0.03, 0.08), float3(0.08, 0.12, 0.25), 0.5 + 0.5 * d.y);
    Hit h = traceScene(scene, o, d, 0xFFu);
    if (h.hit) {
        if (mode == 2) {
            float x = clamp(h.t / max(u.params.w, 1.0e-3), 0.0, 1.0);
            c = mix(float3(1.0, 0.95, 0.6), float3(0.1, 0.15, 0.6), x) * (0.85 + 0.15 * fract(h.t));
        } else if (mode == 3) {
            Hit ho = traceScene(scene, o, d, 1u), ht = traceScene(scene, o, d, 2u), ha = traceScene(scene, o, d, 4u);
            float eps = 1.0e-4 * max(1.0, h.t);
            c = float3(0.6);
            if (ho.hit && fabs(ho.t - h.t) <= eps) c = float3(0.85);
            else if (ha.hit && fabs(ha.t - h.t) <= eps) c = float3(0.2, 0.85, 0.25);
            else if (ht.hit && fabs(ht.t - h.t) <= eps) c = float3(0.25, 0.45, 1.0);
        } else if (mode == 4) {
            c = hashColor(h.prim * 2654435761u + h.custom);
        } else {
            c = hashColor(h.custom + 1u);
        }
    }
    image0.write(float4(c, 1.0), p);
}
)";
#endif

} // namespace aiverse::render::rt_debug
