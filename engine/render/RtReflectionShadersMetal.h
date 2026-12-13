// RT reflections, stage 4: Metal ray-query reflection kernel (<metal_raytracing>, MSL 2.4+ for
// intersection_query, MSL 3 / macOS 13 for buffer GPU addresses read through `ulong`). Same algorithm,
// uniforms (rtrefl::Uniforms) and outputs as the GLSL kernel in RtReflectionShaders.h.
// NOT COMPILED ON LINUX -- VERIFY ON A MAC: the device compiles it at run time
// (Device::createCompute); a failure is reported by PRISMA as
// "rayTracedReflections: kernel unavailable: <Metal error>" and the effect stays off.
//
// Bindings: texture(0) / texture(1) outputs (bindComputeStorageTexture 0/1), texture(2) depth,
// texture(3) surface G-buffer, texture(4) SSR hit, texture(5) environment atlas,
// buffer(0) RtMaterialGpu[], buffer(1) RtInstanceGpu[], buffer(8) uniforms,
// buffer(10) bindless texture table (bindComputeTextureTable), buffer(11) TLAS (bindComputeAccel slot 1).
// Vertex / index buffers addressed by the instance records are made resident with
// Device::useComputeBuffers before the dispatch.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "RtTraversalShaders.h"
#include "RtGeometryShaders.h"

#include "GiDynamicShaders.h"
#include "LightShaders.h"
#include "LumaWeaveMetalCommon.h"
#include "LumaWeavePbrMetalShader.h"
#include "ReflectionProbeShaders.h"
#include "RtHitShading.h"
#include "RtReflectionShaders.h"   // rtBetween

#include <cstdint>
#include <string>

namespace aiverse::render::rtrefl {

// LumaWeave lights at hits: AIVERSE_MSL_LUMAWEAVE_COMMON (struct LumaLight, lumaLightPoint, directUnshadowed) and
// the PBR-reflected lumaPbrReflected of the LumaWeave Metal PBR kernel (its text, without buffers / kernel).
// WebGL2 cannot execute hardware ray-query compute. Keep source APIs empty.
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline std::string rtLumaMsl() { return {}; }
inline std::string mslKernel(uint32_t) { return {}; }
#else
inline std::string rtLumaMsl() {
    return "#define RT_LUMA 1\n" AIVERSE_MSL_LUMAWEAVE_COMMON AIVERSE_MSL_LUMAWEAVE_PBR_REFLECTED;
}

inline std::string mslKernel(uint32_t textureCapacity) {
    std::string s = "#include <metal_stdlib>\n#include <metal_raytracing>\nusing namespace metal;\n"
                    "using namespace metal::raytracing;\n";
    s += "#define AIVERSE_TEXTURE_TABLE_CAPACITY " + std::to_string(textureCapacity) + "\n#define RT_HIT_ENVIRONMENT 1\n";
    s += rt::kRtHitMsl;
    // Raster lighting at hits: the model shader's light block, dynamic GI overlay and box probes (same functions).
    // The probe functions read only U1::reflectionProbe, so U1 here holds just the probe constants.
    s += "#define DYNAMIC_GI 1\n#define AIVERSE_REFLECTION_PROBES 1\n";
    // Uniforms and traversal arguments first: the raster dynLight takes them through the light shadow hook
    // (AIVERSE_LIGHT_SHADOW_PARAMS, LightShaders.h), so point / spot lights get TLAS shadow rays (shadowRays).
    s += R"(
// Traversal arguments (TLAS, records, texture table for alpha tests): what rtrTrace needs.
// rtrBounds = (rows of the instance table, records of the material table): rtrRecordOk.
#define RTR_TRACE instance_acceleration_structure tlas, const device RtMaterial* materials, \
    const device RtInstance* instances, constant AiverseTextureTable& table, sampler smp, uint2 rtrBounds
#define RTR_TRACE_ARGS tlas, materials, instances, table, smp, rtrBounds
struct RtrU {
    float4x4 invViewProj; float4 eye; float4 size; float4 params0; float4 params1;
    float4 sunDir; float4 sunColor; float4 skyColor; float4 groundColor; float4 env; float4 pad0; float4 pad1; float4 fog;
    float4 glass; float4 ao; float4 luma; float4 lumaOrigin; float4 lumaCell; float4 lumaDims;
};
static float rtrLightShadow(RTR_TRACE, constant RtrU& u, float3 p, float3 l, float d);
#define AIVERSE_LIGHT_SHADOW_PARAMS , RTR_TRACE, constant RtrU& rtrShadowU
#define AIVERSE_LIGHT_SHADOW(p, l, d) rtrLightShadow(RTR_TRACE_ARGS, rtrShadowU, p, l, d)
)";
    s += AIVERSE_MSL_LIGHTS;
    s += AIVERSE_MSL_SUBSURFACE_LOCAL;   // subsurface lamps behind the hit (shared with the model shader)
    s += AIVERSE_MSL_DYNAMIC_GI;
    s += "struct U1 { float4 reflectionProbe[25]; };\n";
    s += AIVERSE_MSL_REFLECTION_PROBES;
    s += rtLumaMsl();
    s += R"(
// Same 112-byte record as RtInstance, read with Metal 3 GPU-address pointers (MTLBuffer.gpuAddress written by
// the CPU into vertexAddress / indexAddress).
)" ;
    s += kRtGeometryMsl;
    s += R"(
)" ;
    s += kRtTraversalMsl;
    s += R"(
// Glass (same contract as the GLSL rtrTraceGlass): transparent instances are non-opaque in the TLAS; opaque
// candidates commit, glass candidates are kept as up to 4 layers sorted by distance, never committed.
constant uint RT_MASK_TRANSPARENT = 2u;
struct RtrGlass { int count; float t[4]; uint custom[4]; uint prim[4]; float2 bc[4]; bool front[4]; };
static RtrHit rtrTraceGlass(RTR_TRACE, float3 o, float3 d, float tMax, int maxLayers, thread RtrGlass& g) {
    g.count = 0;
    for (int k = 0; k < 4; ++k) { g.t[k] = 0.0f; g.custom[k] = 0u; g.prim[k] = 0u; g.bc[k] = float2(0.0f); g.front[k] = true; }
    ray r(o, d, 0.0f, tMax);
    intersection_params params;
    params.assume_geometry_type(geometry_type::triangle);
    intersection_query<triangle_data, instancing> q;
    q.reset(r, tlas, 7u, params);
    while (q.next()) {
        if (q.get_candidate_intersection_type() != intersection_type::triangle) continue;
        uint row = q.get_candidate_user_instance_id();
        uint prim = q.get_candidate_primitive_id();
        if (!rtrRecordOk(rtrBounds, instances, row, prim)) continue;
        RtInstance inst = instances[row];
        RtMaterial m = materials[inst.materialIndex];
        float2 bc = q.get_candidate_triangle_barycentric_coord();
        if (!rtAlphaTest(table, smp, m, inst, rtrUv(rtrRef(instances, row), prim, bc), 0.0f)) continue;
        if ((inst.mask & RT_MASK_TRANSPARENT) == 0u) { q.commit_triangle_intersection(); continue; }
        float t = q.get_candidate_triangle_distance();
        int n = g.count;
        if (n >= maxLayers && t >= g.t[maxLayers - 1]) continue;
        int k = min(n, maxLayers - 1);
        while (k > 0 && g.t[k - 1] > t) {
            g.t[k] = g.t[k - 1]; g.custom[k] = g.custom[k - 1]; g.prim[k] = g.prim[k - 1];
            g.bc[k] = g.bc[k - 1]; g.front[k] = g.front[k - 1];
            --k;
        }
        g.t[k] = t; g.custom[k] = row; g.prim[k] = prim; g.bc[k] = bc;
        g.front[k] = rtrFrontFace(rtrRef(instances, row), prim, d);
        g.count = min(n + 1, maxLayers);
    }
    RtrHit h;
    h.hit = q.get_committed_intersection_type() == intersection_type::triangle;
    h.t = h.hit ? q.get_committed_distance() : 0.0f;
    h.custom = h.hit ? q.get_committed_user_instance_id() : 0u;
    h.prim = h.hit ? q.get_committed_primitive_id() : 0u;
    h.bc = h.hit ? q.get_committed_triangle_barycentric_coord() : float2(0.0f);
    if (h.hit && !rtrRecordOk(rtrBounds, instances, h.custom, h.prim)) h.hit = false;
    h.front = h.hit ? rtrFrontFace(rtrRef(instances, h.custom), h.prim, d) : true;
    if (h.hit) while (g.count > 0 && g.t[g.count - 1] >= h.t) g.count -= 1;
    return h;
}
// Point / spot light shadow rays at hits (dynLight's AIVERSE_LIGHT_SHADOW hook), the GLSL rtrLightShadow.
static float rtrLightShadow(RTR_TRACE, constant RtrU& u, float3 p, float3 l, float d) {
    if (u.params1.w < 0.5f) return 1.0f;
    return rtrTrace(RTR_TRACE_ARGS, p + l * 0.02f, l, max(d - 0.05f, 0.0f), 5u, true).hit ? 0.0f : 1.0f;
}
static float rtrIgn(float2 p) { return fract(52.9829189f * fract(dot(p, float2(0.06711056f, 0.00583715f)))); }
static float2 rtrNoise(uint2 p, float frame, float sampleIndex) {
    float f = frame + sampleIndex * 7.0f;
    float2 q = float2(p) + float2(5.588238f * f, 5.588238f * f * 0.7548776662f);
    return fract(float2(rtrIgn(q), rtrIgn(q.yx + float2(17.0f, 59.0f))) + f * float2(0.7548776662f, 0.5698402910f));
}
static float3 rtrSampleVndf(float3 Ve, float alpha, float2 xi) {
    float3 Vh = normalize(float3(alpha * Ve.x, alpha * Ve.y, Ve.z));
    float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    float3 T1 = lensq > 0.0f ? float3(-Vh.y, Vh.x, 0.0f) * rsqrt(lensq) : float3(1.0f, 0.0f, 0.0f);
    float3 T2 = cross(Vh, T1);
    float r = sqrt(xi.x), phi = 2.0f * RT_PI * xi.y;
    float t1 = r * cos(phi), t2 = r * sin(phi);
    float s = 0.5f * (1.0f + Vh.z);
    t2 = (1.0f - s) * sqrt(max(1.0f - t1 * t1, 0.0f)) + s * t2;
    float3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0f, 1.0f - t1 * t1 - t2 * t2)) * Vh;
    return normalize(float3(alpha * Nh.x, alpha * Nh.y, max(Nh.z, 1e-6f)));
}
static float3 rtrReflectDir(float3 N, float3 V, float rough, float2 xi, float mirror) {
    float3 R = reflect(-V, N);
    if (rough < mirror) return R;
    float3 up = abs(N.z) < 0.999f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T = normalize(cross(up, N)), B = cross(N, T);
    float3 Ve = float3(dot(V, T), dot(V, B), dot(V, N));
    float3 H = rtrSampleVndf(Ve, rough * rough, xi);
    float3 L = reflect(-V, T * H.x + B * H.y + N * H.z);
    return dot(L, N) > 1e-4f ? normalize(L) : R;
}
static float3 rtrOct(float2 e) {
    float3 n = float3(e, 1.0f - abs(e.x) - abs(e.y));
    float t = max(-n.z, 0.0f);
    n.x += n.x >= 0.0f ? -t : t;
    n.y += n.y >= 0.0f ? -t : t;
    return normalize(n);
}
// Same terms as the GLSL rtrLocalLights (model shader: dynLight dd/ds, dynamic GI, ambient visibility).
// Per-pixel point / spot lights take TLAS shadow rays with shadowRays (AIVERSE_LIGHT_SHADOW hook); the static
// grid keeps its baked cube shadows.
// RT ambient occlusion at a hit (hitAo), as the GLSL rtrHitAo.
static float rtrHitAo(RTR_TRACE, constant RtrU& u, float3 P, float3 n, uint2 p, float sampleIndex) {
    int rays = clamp(int(u.ao.x + 0.5f), 0, 2);
    if (rays == 0 || u.ao.y <= 0.0f) return 1.0f;
    float3 up = abs(n.z) < 0.999f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T = normalize(cross(up, n)), B = cross(n, T);
    float occ = 0.0f;
    for (int k = 0; k < 2; ++k) {
        if (k >= rays) break;
        float2 xi = rtrNoise(p, u.params0.z, 17.0f + sampleIndex * 2.0f + float(k));
        float r = sqrt(xi.x), phi = 2.0f * RT_PI * xi.y;
        float3 dir = normalize(T * (r * cos(phi)) + B * (r * sin(phi)) + n * sqrt(max(1.0f - xi.x, 0.0f)));
        RtrHit h = rtrTrace(RTR_TRACE_ARGS, P + n * 0.01f, dir, u.ao.y, 5u, false);
        if (h.hit) occ += 1.0f - h.t / u.ao.y;
    }
    return clamp(1.0f - u.ao.z * occ / float(rays), 0.0f, 1.0f);
}
#ifdef RT_LUMA
// LumaWeave lights at a hit, as the GLSL rtrLumaLights (same data words, buffer(5)).
static LumaLight rtrLumaLight(const device uint4* lumaData, uint i) {
    uint b = i * 5u;
    LumaLight l;
    l.positionRadius = as_type<float4>(lumaData[b]);
    l.colorIntensity = as_type<float4>(lumaData[b + 1u]);
    l.directionCone = as_type<float4>(lumaData[b + 2u]);
    l.settings = as_type<float4>(lumaData[b + 3u]);
    l.identity = lumaData[b + 4u];
    return l;
}
static float3 rtrLumaLights(RTR_SCENE, constant RtrU& u, RtSurface s, float3 P, float3 V) {
    uint lightCount = uint(u.luma.y + 0.5f);
    if (u.luma.x < 0.5f || lightCount == 0u) return float3(0.0f);
    uint cellBase = lightCount * 5u, cellCount = uint(u.lumaDims.w + 0.5f);
    int3 dims = int3(u.lumaDims.xyz + 0.5f);
    int3 cell = int3(floor((P - u.lumaOrigin.xyz) / u.lumaCell.xyz));
    bool outside = any(cell < int3(0)) || any(cell >= dims);
    uint first = 0u, count = lightCount;
    bool scanAll = true;
    if (outside) {
        if (u.lumaCell.w > 0.5f) return float3(0.0f);
    } else {
        uint ci = uint(cell.x) + uint(dims.x) * (uint(cell.y) + uint(dims.y) * uint(cell.z));
        if (ci >= cellCount) return float3(0.0f);   // grid and packet disagree: no lights
        uint4 e = lumaData[cellBase + ci];
        scanAll = (e.w & 1u) != 0u;
        // A cell never lists more candidates than there are lights: bounds the loop even on a bad packet (an
        // unbounded count from words past the buffer hung / faulted the M3, rt/fixes-m3).
        first = e.x; count = scanAll ? lightCount : min(e.y, lightCount);
    }
    float3 sum = float3(0.0f);
    for (uint j = 0u; j < count; ++j) {
        uint k = first + j;
        uint id = scanAll ? j : lumaData[cellBase + cellCount + k / 4u][k % 4u];
        if (id >= lightCount) continue;
        LumaLight l = rtrLumaLight(lumaData, id);
        float3 c = lumaPbrReflected(l, P, s.normal, V, s.base, s.metallic, s.roughness);
        if (!(max(c.r, max(c.g, c.b)) > 0.0f)) continue;
        if (l.settings.z > 0.5f) {
            float3 toLight = lumaLightPoint(l, P) - P;
            float d = length(toLight);
            if (d > 0.05f) c *= rtrLightShadow(RTR_TRACE_ARGS, u, P + s.normal * 0.02f, toLight / d, d);
        }
        sum += c;
    }
    return sum;
}
#endif
static float3 rtrLocalLights(RTR_SCENE, constant RtrU& u, RtSurface s, float3 P, float3 V, thread float& ambientVisibility) {
    ambientVisibility = 1.0f;
    float3 col = float3(0.0f);
    float3 diff = s.base * (1.0f - s.metallic);
    if (u.pad1.x > 0.5f) {
        float3 dd, ds;
        dynLight(lights, lightTex, smp, P, s.normal, V, s.roughness, dd, ds, ambientVisibility, s.occlusion, RTR_TRACE_ARGS, u);
        float3 F0 = mix(float3(0.04f), s.base, s.metallic);
        col += diff * dd + (F0 + 0.15f * (1.0f - s.roughness) * (1.0f - s.metallic)) * ds;
        if (aiverseSssActive(s.sss) && fmod(s.sss.c4.w, 2.0f) >= 1.0f)
            col += diff * aiverseSssLocal(s.sss, lights, lightTex, P, s.normal, V, aiverseSssThin(s.sss, s.metallic), s.sss.c2.w * 0.5f, s.sss.c0.rgb);
    }
    if (u.pad1.y > 0.5f) col += diff * dynamicGiAt(giTex, gi, P, s.normal) * s.occlusion;
#ifdef RT_LUMA
    if (u.luma.x > 0.5f) col += rtrLumaLights(RTR_SCENE_ARGS, u, s, P, V);
#endif
    return col;
}
static float3 rtrFog(constant RtrU& u, float3 col, float t) {
    return u.fog.w > 0.0f ? mix(col, u.fog.rgb, 1.0f - exp(-t * u.fog.w)) : col;
}
)" R"(// Subsurface block at a hit, as the GLSL rtrSubsurface (SubsurfaceShaders.h core).
static float3 rtrSubsurface(RTR_SCENE, texture2d<float> environment, constant RtrU& u, RtSurface s, float3 P, float3 V,
                            float3 L, float3 sun, float vis, bool shadowRay, bool envOn, float3 amb, float3 skyC,
                            float3 groundC, float ambVis) {
    float3 n = s.normal;
    float visBack = 1.0f;
    if (shadowRay && dot(n, L) < 0.0f) visBack = rtrTrace(RTR_TRACE_ARGS, P - n * 0.02f, L, 1.0e4f, 5u, true).hit ? 0.0f : 1.0f;
    float4 envParams = float4(u.groundColor.w, u.skyColor.w, 0.0f, 0.0f);
    float3 ambBack = envOn ? environmentBand(environment, smp, envParams, -n, 4.0f) * u.sunColor.w * ambVis
                           : mix(groundC, skyC, -n.y * 0.5f + 0.5f) * u.sunColor.w;
    return aiverseSssSunAmbient(s.sss, s.base * (1.0f - s.metallic), s.metallic, n, V, L, sun, vis, visBack, amb, ambBack, s.occlusion);
}
static float3 rtrShadeHit(RTR_SCENE, texture2d<float> environment, constant RtrU& u, RtSurface s, float3 P, float3 V,
                          bool shadowRay) {
    float3 n = s.normal;
    float ambVis;
    float3 local = rtrLocalLights(RTR_SCENE_ARGS, u, s, P, V, ambVis);
    float3 skyC = u.skyColor.rgb * ambVis, groundC = u.groundColor.rgb * ambVis;
    float3 L = normalize(u.sunDir.xyz);
    float ndl = max(dot(n, L), 0.0f), ndv = max(dot(n, V), 1e-4f);
    float vis = 1.0f;
    if (shadowRay && ndl > 0.0f) vis = rtrTrace(RTR_TRACE_ARGS, P + n * 0.02f, L, 1.0e4f, 5u, true).hit ? 0.0f : 1.0f;
    float3 sun = u.sunColor.rgb * u.sunDir.w;
    bool envOn = u.env.x > 0.5f;
    float4 envParams = float4(u.groundColor.w, u.skyColor.w, 0.0f, 0.0f);
    float3 amb = envOn ? environmentBand(environment, smp, envParams, n, 4.0f)
                       : mix(groundC, skyC, n.y * 0.5f + 0.5f);
    amb *= u.sunColor.w;
    if (envOn) amb *= ambVis;
    float3 diff = s.base * (1.0f - s.metallic);
    float3 F0 = mix(float3(0.04f), s.base, s.metallic);
    float rough = s.roughness;
    float3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0f);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0f) + 1.0f;
    float D = a2 / (RT_PI * dd * dd);
    float k = (rough + 1.0f) * (rough + 1.0f) * 0.125f;
    float gv = 0.25f / ((ndl * (1.0f - k) + k) * (ndv * (1.0f - k) + k));
    float3 F = F0 + (1.0f - F0) * pow(1.0f - max(dot(L, H), 0.0f), 5.0f);
    float3 spec = D * gv * F * ndl * RT_PI;
    float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f), c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
    float4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28f * ndv)) * r.x + r.y;
    float2 AB = float2(-1.04f, 1.04f) * a004 + r.zw;
    float3 R = reflect(-V, n);
    float3 env = mix(mix(groundC, skyC, clamp(R.y * 0.5f + 0.5f, 0.0f, 1.0f)), amb, rough);
    if (envOn) {
        float band = clamp(rough, 0.0f, 1.0f) * 3.0f, lo = floor(band);
        env = mix(environmentBand(environment, smp, envParams, R, lo),
                  environmentBand(environment, smp, envParams, R, min(lo + 1.0f, 3.0f)), fract(band)) * u.sunColor.w * ambVis;
        AB = environmentBrdf(environment, smp, ndv, rough, AB);
    }
    if (u.pad1.z > 0.5f) {
        float probeTotal;
        float3 probeSpec = reflectionProbeSpecular(probes, probeAtlas, P, R, rough, probeTotal);
        if (probeTotal > 0.0f) env = mix(env, probeSpec, probeTotal);
    }
    float3 col = diff * (amb * s.occlusion + sun * ndl * vis) + sun * spec * vis + env * (F0 * AB.x + AB.y) * s.occlusion;
    col += amb * s.occlusion * s.base * pow(1.0f - ndv, 3.0f) * 0.25f;
    if (aiverseSssActive(s.sss)) col += rtrSubsurface(RTR_SCENE_ARGS, environment, u, s, P, V, L, sun, vis, shadowRay, envOn, amb, skyC, groundC, ambVis);
    return col + local + s.emissive;
}
)" R"(// Multi-bounce (bounces > 1), same split and path as the GLSL kernel (rtrShadeHitParts / rtrPath).
static float3 rtrShadeHitParts(RTR_SCENE, texture2d<float> environment, constant RtrU& u, RtSurface s, float3 P, float3 V,
                               bool shadowRay, thread float3& envSpec, thread float3& Ws) {
    float3 n = s.normal;
    float ambVis;
    float3 local = rtrLocalLights(RTR_SCENE_ARGS, u, s, P, V, ambVis);
    float3 skyC = u.skyColor.rgb * ambVis, groundC = u.groundColor.rgb * ambVis;
    float3 L = normalize(u.sunDir.xyz);
    float ndl = max(dot(n, L), 0.0f), ndv = max(dot(n, V), 1e-4f);
    float vis = 1.0f;
    if (shadowRay && ndl > 0.0f) vis = rtrTrace(RTR_TRACE_ARGS, P + n * 0.02f, L, 1.0e4f, 5u, true).hit ? 0.0f : 1.0f;
    float3 sun = u.sunColor.rgb * u.sunDir.w;
    bool envOn = u.env.x > 0.5f;
    float4 envParams = float4(u.groundColor.w, u.skyColor.w, 0.0f, 0.0f);
    float3 amb = envOn ? environmentBand(environment, smp, envParams, n, 4.0f)
                       : mix(groundC, skyC, n.y * 0.5f + 0.5f);
    amb *= u.sunColor.w;
    if (envOn) amb *= ambVis;
    float3 diff = s.base * (1.0f - s.metallic);
    float3 F0 = mix(float3(0.04f), s.base, s.metallic);
    float rough = s.roughness;
    float3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0f);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0f) + 1.0f;
    float D = a2 / (RT_PI * dd * dd);
    float k = (rough + 1.0f) * (rough + 1.0f) * 0.125f;
    float gv = 0.25f / ((ndl * (1.0f - k) + k) * (ndv * (1.0f - k) + k));
    float3 F = F0 + (1.0f - F0) * pow(1.0f - max(dot(L, H), 0.0f), 5.0f);
    float3 spec = D * gv * F * ndl * RT_PI;
    float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f), c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
    float4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28f * ndv)) * r.x + r.y;
    float2 AB = float2(-1.04f, 1.04f) * a004 + r.zw;
    float3 R = reflect(-V, n);
    float3 env = mix(mix(groundC, skyC, clamp(R.y * 0.5f + 0.5f, 0.0f, 1.0f)), amb, rough);
    if (envOn) {
        float band = clamp(rough, 0.0f, 1.0f) * 3.0f, lo = floor(band);
        env = mix(environmentBand(environment, smp, envParams, R, lo),
                  environmentBand(environment, smp, envParams, R, min(lo + 1.0f, 3.0f)), fract(band)) * u.sunColor.w * ambVis;
        AB = environmentBrdf(environment, smp, ndv, rough, AB);
    }
    if (u.pad1.z > 0.5f) {
        float probeTotal;
        float3 probeSpec = reflectionProbeSpecular(probes, probeAtlas, P, R, rough, probeTotal);
        if (probeTotal > 0.0f) env = mix(env, probeSpec, probeTotal);
    }
    Ws = (F0 * AB.x + AB.y) * s.occlusion;
    envSpec = env * Ws;
    float3 col = diff * (amb * s.occlusion + sun * ndl * vis) + sun * spec * vis;
    col += amb * s.occlusion * s.base * pow(1.0f - ndv, 3.0f) * 0.25f;
    if (aiverseSssActive(s.sss)) col += rtrSubsurface(RTR_SCENE_ARGS, environment, u, s, P, V, L, sun, vis, shadowRay, envOn, amb, skyC, groundC, ambVis);
    return col + local + s.emissive;
}
static float3 rtrPath(RTR_SCENE, texture2d<float> environment, constant RtrU& u, uint2 p, float sampleIndex,
                      RtSurface sf, uint flags, float3 HP, float3 rd, float dist, thread float& segments) {
    int bounces = clamp(int(u.pad0.y + 0.5f), 1, 4);
    float bmr = u.pad0.z;
    bool shadow = u.params1.w > 0.5f;
    float3 radiance = float3(0.0f), thr = float3(1.0f);
    segments = 1.0f;
    for (int b = 1; b < 4; ++b) {
        float3 envSpec, Ws;
        radiance += thr * rtrShadeHitParts(RTR_SCENE_ARGS, environment, u, sf, HP, -rd, shadow, envSpec, Ws);
        float wc = 0.0f;
        if (b < bounces && (flags & RT_MAT_UNLIT) == 0u && sf.roughness <= bmr)
            wc = 1.0f - smoothstep(bmr * 0.75f, bmr, sf.roughness);
        float3 thrNext = thr * Ws * wc;
        if (wc <= 0.0f || max(thrNext.r, max(thrNext.g, thrNext.b)) < u.pad0.w) return radiance + thr * envSpec;
        float3 Nh = dot(sf.normal, rd) > 0.0f ? -sf.normal : sf.normal;
        float2 xi = rtrNoise(p, u.params0.z, sampleIndex + 4.0f * float(b));
        float3 R2 = rtrReflectDir(Nh, -rd, sf.roughness, xi, u.params0.w);
        float3 o2 = HP + Nh * (u.env.z + u.env.w * dist);
        RtrHit h2 = rtrTrace(RTR_TRACE_ARGS, o2, R2, u.params0.y, 5u, false);
        segments += 1.0f;
        if (!h2.hit) return radiance + thr * envSpec;
        RtInstance inst2 = instances[h2.custom];
        if (inst2.materialIndex == 0xFFFFFFFFu) return radiance + thr * envSpec;
        radiance += thr * envSpec * (1.0f - wc);
        RtMaterial m2 = materials[inst2.materialIndex];
        RtVertexData vd = rtrFetch(rtrRef(instances, h2.custom), h2.prim, h2.bc);
        HP = o2 + R2 * h2.t;
        dist += h2.t;
        rd = R2;
        sf = rtEvaluateMaterial(table, smp, m2, inst2, vd.uv, vd.n, vd.t, vd.c, h2.front, 0.0f);
        flags = m2.flags;
        thr = thrNext;
    }
    float3 envSpec, Ws;
    radiance += thr * rtrShadeHitParts(RTR_SCENE_ARGS, environment, u, sf, HP, -rd, shadow, envSpec, Ws);
    return radiance + thr * envSpec;
}

static float3 rtrMissRadiance(RTR_SCENE, texture2d<float> environment, constant RtrU& u, float3 o, float3 d) {
    float3 env = mix(u.groundColor.rgb, u.skyColor.rgb, clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f));
    if (u.env.x > 0.5f) {
        float4 envParams = float4(u.groundColor.w, u.skyColor.w, 0.0f, 0.0f);
        env = environmentBand(environment, smp, envParams, d, 0.0f) * u.sunColor.w;
    }
    if (u.pad1.z > 0.5f) {
        float probeTotal;
        float3 probeSpec = reflectionProbeSpecular(probes, probeAtlas, o, d, 0.0f, probeTotal);
        if (probeTotal > 0.0f) env = mix(env, probeSpec, probeTotal);
    }
    return env;
}
static float3 rtrGlassComposite(RTR_SCENE, texture2d<float> environment, constant RtrU& u, thread const RtrGlass& g,
                                float3 o, float3 d, float3 behind, bool shadow) {
    float3 sum = float3(0.0f), T = float3(1.0f);
    for (int i = 0; i < 4; ++i) {
        if (i >= g.count) break;
        RtInstance inst = instances[g.custom[i]];
        RtMaterial m = materials[inst.materialIndex];
        RtVertexData vd = rtrFetch(rtrRef(instances, g.custom[i]), g.prim[i], g.bc[i]);
        float3 P = o + d * g.t[i];
        RtSurface s = rtEvaluateMaterial(table, smp, m, inst, vd.uv, vd.n, vd.t, vd.c, g.front[i], 0.0f);
        if (dot(s.normal, d) > 0.0f) s.normal = -s.normal;
        float a = clamp(s.alpha, 0.0f, 1.0f);
        float3 envSpec, Ws;
        float3 body = rtrShadeHitParts(RTR_SCENE_ARGS, environment, u, s, P, -d, shadow, envSpec, Ws);
        Ws = clamp(Ws, float3(0.0f), float3(1.0f));
        sum += T * (a * body + envSpec);
        T *= (1.0f - a) * (float3(1.0f) - Ws) * mix(float3(1.0f), s.base, a * clamp(u.glass.z, 0.0f, 1.0f));
        if (max(T.r, max(T.g, T.b)) < 1e-3f) return sum;
    }
    return sum + T * behind;
}

kernel void cs_main(texture2d<float, access::write> outReflection [[texture(0)]],
                    texture2d<float, access::write> outAux [[texture(1)]],
                    depth2d<float> sceneDepth [[texture(2)]],
                    texture2d<float> surfaceGbuffer [[texture(3)]],
                    texture2d<float> ssrHit [[texture(4)]],
                    texture2d<float> environment [[texture(5)]],
                    const device RtMaterial* materials [[buffer(0)]],
                    const device RtInstance* instances [[buffer(1)]],
                    constant LightU& lights [[buffer(2)]],
                    constant GiDynamicU& gi [[buffer(3)]],
                    texture2d<float> lightTex [[texture(6)]],
                    texture2d<float> giTex [[texture(7)]],
                    constant U1& probes [[buffer(4)]],
                    const device uint4* lumaData [[buffer(5)]],
                    texture2d<float> probeAtlas [[texture(8)]],
                    constant RtrU& u [[buffer(8)]],
                    constant AiverseTextureTable& table [[buffer(10)]],
                    instance_acceleration_structure tlas [[buffer(11)]],
                    uint2 p [[thread_position_in_grid]]) {
    if (p.x >= uint(u.size.x) || p.y >= uint(u.size.y)) return;
    constexpr sampler smp(coord::normalized, address::repeat, filter::linear, mip_filter::linear);
    const uint2 rtrBounds = uint2(uint(u.glass.w), uint(u.ao.w));   // table bounds for rtrRecordOk
    int2 full = int2(u.size.zw);
    int2 fp = clamp(int2((float2(p) + 0.5f) * u.size.zw / u.size.xy), int2(0), full - 1);
    float4 outR = float4(0.0f), outA = float4(0.0f);
    uint dbgRow = 0xFFFFFFFFu;   // diagnostics: first TLAS row hit (debugInstances)
    float d = sceneDepth.read(uint2(fp));
    float4 g = surfaceGbuffer.read(uint2(fp));
    float rough = g.z;
    if (d < 0.99999f && rough > 0.02f && rough <= u.params0.x) {
        float2 sp = (float2(fp) + 0.5f) / float2(full);
        if (u.eye.w > 0.5f) sp.y = 1.0f - sp.y;
        float z = u.params1.x > 0.5f ? d : d * 2.0f - 1.0f;
        float4 h4 = u.invViewProj * float4(sp * 2.0f - 1.0f, z, 1.0f);
        float3 P = h4.xyz / h4.w;
        float3 N = rtrOct(g.xy);
        float3 toEye = u.eye.xyz - P;
        float viewDist = length(toEye);
        float3 V = toEye / max(viewDist, 1e-4f);
        if (dot(N, V) < 0.0f) N = -N;
        outA.yz = float2(rough, viewDist);
        float4 ssr = float4(0.0f);
        bool hybrid = u.params1.y < 0.5f;
        bool ssrOn = hybrid || u.pad0.x > 0.5f;   // full mode: SSR only where every ray missed
        if (ssrOn) ssr = ssrHit.read(uint2(fp));
        // Hybrid: SSR weight from its confidence (hit certainty x screen-edge x distance fade, kSsrHit). At or above
        // ssrAccept no ray is traced; in the band of 0.4 below it the traced radiance is blended into the SSR one in
        // linear HDR colour (both scene-referred, before exposure), so the SSR / RT border has no step.
        float wSsr = hybrid ? (ssr.a >= u.env.y ? 1.0f : smoothstep(max(u.env.y - 0.4f, 0.0f), u.env.y, ssr.a)) : 0.0f;
        if (wSsr >= 1.0f) {
            outR = float4(ssr.rgb, 1.0f);
            outA.x = -1.0f;
        } else {
            float3 origin = P + N * (u.env.z + u.env.w * viewDist);
            int spp = clamp(int(u.params1.z + 0.5f), 1, 4);
            float3 sum = float3(0.0f);
            float hits = 0.0f, tSum = 0.0f, segTotal = 0.0f;
            bool multi = u.pad0.y > 1.5f;
            for (int i = 0; i < 4; ++i) {
                if (i >= spp) break;
                float2 xi = rtrNoise(p, u.params0.z, float(i));
                float3 R = rtrReflectDir(N, V, rough, xi, u.params0.w);
                if (u.glass.x > 0.5f) {
                    RtrGlass gl;
                    RtrHit h = rtrTraceGlass(RTR_TRACE_ARGS, origin, R, u.params0.y, clamp(int(u.glass.y + 0.5f), 1, 4), gl);
                    segTotal += 1.0f;
                    bool opaque = h.hit && instances[h.custom].materialIndex != 0xFFFFFFFFu;
                    if (!opaque && gl.count == 0) continue;
                    float3 behind;
                    if (dbgRow == 0xFFFFFFFFu) dbgRow = gl.count > 0 ? gl.custom[0] : (opaque ? h.custom : 0xFFFFFFFFu);
                    if (opaque) {
                        RtInstance inst = instances[h.custom];
                        RtMaterial m = materials[inst.materialIndex];
                        RtVertexData vd = rtrFetch(rtrRef(instances, h.custom), h.prim, h.bc);
                        float3 HP = origin + R * h.t;
                        RtSurface sf = rtEvaluateMaterial(table, smp, m, inst, vd.uv, vd.n, vd.t, vd.c, h.front, 0.0f);
                        if (multi) {
                            float segs = 1.0f;
                            behind = rtrPath(RTR_SCENE_ARGS, environment, u, p, float(i), sf, m.flags, HP, R, viewDist + h.t, segs);
                            segTotal += segs - 1.0f;
                        } else {
                            behind = rtrShadeHit(RTR_SCENE_ARGS, environment, u, sf, HP, -R, u.params1.w > 0.5f);
                        }
                        if (u.ao.x > 0.5f) behind *= rtrHitAo(RTR_TRACE_ARGS, u, HP, dot(sf.normal, R) > 0.0f ? -sf.normal : sf.normal, p, float(i));
                    } else {
                        behind = rtrMissRadiance(RTR_SCENE_ARGS, environment, u, origin, R);
                    }
                    float tFront = gl.count > 0 ? gl.t[0] : h.t;
                    if (gl.count > 0) {
                        if (opaque) behind = rtrFog(u, behind, h.t - tFront);
                        sum += rtrFog(u, rtrGlassComposite(RTR_SCENE_ARGS, environment, u, gl, origin, R, behind, u.params1.w > 0.5f), tFront);
                    } else {
                        sum += rtrFog(u, behind, h.t);
                    }
                    hits += 1.0f;
                    tSum += tFront;
                    continue;
                }
                RtrHit h = rtrTrace(RTR_TRACE_ARGS, origin, R, u.params0.y, 5u, false);
                segTotal += 1.0f;
                if (!h.hit) continue;
                RtInstance inst = instances[h.custom];
                if (inst.materialIndex == 0xFFFFFFFFu) continue;
                if (dbgRow == 0xFFFFFFFFu) dbgRow = h.custom;
                RtMaterial m = materials[inst.materialIndex];
                RtVertexData vd = rtrFetch(rtrRef(instances, h.custom), h.prim, h.bc);
                float3 HP = origin + R * h.t;
                RtSurface sf = rtEvaluateMaterial(table, smp, m, inst, vd.uv, vd.n, vd.t, vd.c, h.front, 0.0f);
                float ao = u.ao.x > 0.5f ? rtrHitAo(RTR_TRACE_ARGS, u, HP, dot(sf.normal, R) > 0.0f ? -sf.normal : sf.normal, p, float(i)) : 1.0f;
                if (multi) {
                    float segs = 1.0f;
                    float3 c = rtrPath(RTR_SCENE_ARGS, environment, u, p, float(i), sf, m.flags, HP, R, viewDist + h.t, segs);
                    sum += rtrFog(u, u.ao.x > 0.5f ? c * ao : c, h.t);
                    segTotal += segs - 1.0f;
                } else {
                    float3 c = rtrShadeHit(RTR_SCENE_ARGS, environment, u, sf, HP, -R, u.params1.w > 0.5f);
                    sum += rtrFog(u, u.ao.x > 0.5f ? c * ao : c, h.t);
                }
                hits += 1.0f;
                tSum += h.t;
            }
            if (hits > 0.0f) {
                outR = float4(sum / hits, hits / float(spp));
                outA.x = tSum / hits;
                if (wSsr > 0.0f) outR = float4(mix(outR.rgb, ssr.rgb, wSsr), mix(outR.a, 1.0f, wSsr));
            } else if (ssrOn && ssr.a > 0.0f) {
                outR = float4(ssr.rgb, ssr.a);
                outA.x = -1.0f;
            }
            outA.w = multi ? segTotal / float(spp) : 1.0f;
        }
    }
    if (u.pad1.w > 0.5f) {   // debug instance colours: rtDebugInstanceColor(row) = hashColor(row + 1)
        uint hv = dbgRow + 1u;
        hv = hv * 747796405u + 2891336453u;
        hv = ((hv >> ((hv >> 28u) + 4u)) ^ hv) * 277803737u;
        hv = (hv >> 22u) ^ hv;
        float3 dc = float3(float(hv & 255u), float((hv >> 8u) & 255u), float((hv >> 16u) & 255u)) / 255.0f * 0.75f + 0.2f;
        outR = dbgRow != 0xFFFFFFFFu ? float4(dc, 1.0f) : float4(0.0f);
    }
    outReflection.write(outR, p);
    outAux.write(outA, p);
}
)";
    return s;
}

#endif

} // namespace aiverse::render::rtrefl
