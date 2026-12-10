// RT reflections, stage 2: material evaluation and lighting at a ray hit, one include for GLSL
// (Vulkan SPIR-V compute / fragment) and MSL. No recursion: one bounce, direct sun + ambient/probe +
// dynamic GI + emissive. Formulas that already exist are reused, not duplicated:
//   * environment atlas: AIVERSE_GLSL/MSL_ENVIRONMENT_BAND (ModelEnvironmentShaders.h), the same text
//     as the PBR model shader (define RT_HIT_ENVIRONMENT; GLSL reads `tex13`/`u_environment`, which the
//     consumer may #define to its own names before including);
//   * dynamic GI: dynamicGiAt() from AIVERSE_GLSL/MSL_DYNAMIC_GI (GiDynamicShaders.h, define DYNAMIC_GI);
//   * hemisphere ambient: the model shader's mix(ground, sky, n.y * 0.5 + 0.5).
// The baked light-probe GI of the model shader is a per-object vertex-stage SH (PROBES) and is not
// available per hit: RT hits use the environment / dynamic GI / hemisphere instead (documented).
//
// Consumer contract (stage 4 reflection pass):
//   GLSL: define RT_TEXTURE_LOD(index, uv, lod) -> vec4 before the include, e.g. with the bindless table
//         `layout(set=1,binding=0) uniform sampler2D aiverseTextureTable[N];` and
//         `#define RT_TEXTURE_LOD(i, uv, l) textureLod(aiverseTextureTable[nonuniformEXT(i)], uv, l)`.
//   MSL:  pass `constant AiverseTextureTable& table` (buffer kTextureTableMetalBufferSlot = 10) and a
//         sampler; define AIVERSE_TEXTURE_TABLE_CAPACITY before the include.
//   Optional shadow ray: define RT_HIT_SHADOW_RAY and provide `float rtShadowVisibility(vec3 p, vec3 l)`
//   (ray query against the TLAS) before the include; otherwise the sun is unshadowed (flag in docs).
// Record layouts mirror RtMaterials.h (RtMaterialGpu 176 B, RtInstanceGpu 112 B, std430).
// Subsurface: the shared core of SubsurfaceShaders.h (the model shader's formulas, not a copy); RtSurface::sss
// carries the material's block rows, aiverseSssSunAmbient adds its sun / ambient terms at a hit.
#pragma once

#include "GiDynamicShaders.h"
#include "ModelEnvironmentShaders.h"
#include "SubsurfaceShaders.h"

namespace aiverse::render::rt {

#if defined(__EMSCRIPTEN__)
inline const char* kRtHitGlsl = "";
inline const char* kRtHitMsl = "";
#else
inline const char* kRtHitGlsl =
    "\n#if defined(RT_HIT_ENVIRONMENT)\n" AIVERSE_GLSL_ENVIRONMENT_BAND "#endif\n"
    AIVERSE_GLSL_SUBSURFACE_CORE
    R"(
struct RtMaterial {
    vec4 baseColor;
    vec3 emissive; float alphaCutoff;
    float metallic; float roughness; float normalScale; float occlusionStrength;
    uint baseTex; uint normalTex; uint ormTex; uint emissiveTex;
    vec2 uvOffset; vec2 uvScale;
    float uvRotation; uint flags; uint reserved0; uint reserved1;
    vec4 subsurface[5];
};
struct RtInstance {
    vec4 normalRow[3];
    vec4 tint;
    uvec2 vertexAddress; uvec2 indexAddress;
    uint materialIndex; uint mask; uint firstIndex; uint indexCount;
    uint baseVertex; uint vertexStride; uint flags; uint reserved;
};
const uint RT_NO_TEXTURE = 0xFFFFFFFFu;
const uint RT_MAT_DOUBLE_SIDED = 1u, RT_MAT_ALPHA_TESTED = 2u, RT_MAT_UNLIT = 8u, RT_MAT_VERTEX_COLORS = 32u,
           RT_MAT_LINEAR_BASE = 64u, RT_MAT_LINEAR_EMISSIVE = 128u, RT_MAT_TWO_CHANNEL_NORMAL = 256u;

struct RtSurface { vec3 base; float alpha; vec3 normal; float metallic; float roughness; vec3 emissive; float occlusion; AiverseSss sss; };
struct RtHitLight {
    vec3 sunDir; float sunIntensity;      // towards the sun, normalized; scene-referred linear
    vec3 sunColor; float ambientScale;
    vec3 skyColor; float environmentIntensity;
    vec3 groundColor; float pad;
};

vec3 rtSrgbToLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c)); }
// KHR_texture_transform exactly as the model vertex shader (uvTransform).
vec2 rtMaterialUv(RtMaterial m, vec2 uv0) {
    float c = cos(m.uvRotation), s = sin(m.uvRotation);
    vec2 uv = uv0 * m.uvScale;
    return vec2(c * uv.x + s * uv.y, -s * uv.x + c * uv.y) + m.uvOffset;
}
vec3 rtWorldNormal(RtInstance inst, vec3 objectNormal) {
    return normalize(vec3(dot(inst.normalRow[0].xyz, objectNormal), dot(inst.normalRow[1].xyz, objectNormal),
                          dot(inst.normalRow[2].xyz, objectNormal)));
}
// Alpha-test for an any-hit / candidate loop (mask bit2 instances). True = accept the hit.
bool rtAlphaTest(RtMaterial m, RtInstance inst, vec2 uv0, float lod) {
    if ((m.flags & RT_MAT_ALPHA_TESTED) == 0u) return true;
    float a = m.baseColor.a * inst.tint.a;
    if (m.baseTex != RT_NO_TEXTURE) a *= RT_TEXTURE_LOD(m.baseTex, rtMaterialUv(m, uv0), lod).a;
    return a >= m.alphaCutoff;
}
// Interpolated object-space attributes in, world-space surface out. `frontFace` from the hit kind
// (already corrected for RtInstance.flags bit0 = mirrored transform).
RtSurface rtEvaluateMaterial(RtMaterial m, RtInstance inst, vec2 uv0, vec3 objectNormal, vec4 objectTangent,
                             vec4 vertexColor, bool frontFace, float lod) {
    RtSurface s;
    vec2 uv = rtMaterialUv(m, uv0);
    vec4 base = m.baseColor;
    if (m.baseTex != RT_NO_TEXTURE) {
        vec4 t = RT_TEXTURE_LOD(m.baseTex, uv, lod);
        base *= vec4((m.flags & RT_MAT_LINEAR_BASE) != 0u ? clamp(t.rgb, vec3(0.0), vec3(1.0)) : rtSrgbToLinear(t.rgb), t.a);
    }
    if ((m.flags & RT_MAT_VERTEX_COLORS) != 0u) base *= vec4(vertexColor.rgb, 1.0);
    base *= inst.tint;
    s.base = base.rgb; s.alpha = base.a;
    vec3 n = rtWorldNormal(inst, objectNormal);
    if (!frontFace) n = -n;
    if (m.normalTex != RT_NO_TEXTURE) {
        // Tangent through the normal matrix: exact for rotations / uniform scale (documented).
        vec3 t = rtWorldNormal(inst, objectTangent.xyz);
        t = normalize(t - n * dot(n, t));
        vec3 b = cross(n, t) * objectTangent.w;
        vec3 tn = RT_TEXTURE_LOD(m.normalTex, uv, lod).xyz * 2.0 - 1.0;
        if ((m.flags & RT_MAT_TWO_CHANNEL_NORMAL) != 0u) tn.z = sqrt(max(0.0, 1.0 - dot(tn.xy, tn.xy)));
        tn.xy *= m.normalScale;
        n = normalize(t * tn.x + b * tn.y + n * tn.z);
    }
    s.normal = n;
    s.metallic = m.metallic; s.roughness = m.roughness; s.occlusion = 1.0;
    if (m.ormTex != RT_NO_TEXTURE) {
        vec4 orm = RT_TEXTURE_LOD(m.ormTex, uv, lod);
        s.roughness *= orm.g; s.metallic *= orm.b;
        s.occlusion = mix(1.0, orm.r, m.occlusionStrength);
    }
    s.roughness = clamp(s.roughness, 0.045, 1.0); s.metallic = clamp(s.metallic, 0.0, 1.0);
    s.emissive = m.emissive;
    if (m.emissiveTex != RT_NO_TEXTURE) {
        vec3 e = RT_TEXTURE_LOD(m.emissiveTex, uv, lod).rgb;
        s.emissive *= (m.flags & RT_MAT_LINEAR_EMISSIVE) != 0u ? max(e, vec3(0.0)) : rtSrgbToLinear(e);
    }
    s.sss = AiverseSss(m.subsurface[0], m.subsurface[1], m.subsurface[2], m.subsurface[3], m.subsurface[4]);
    if ((m.flags & RT_MAT_UNLIT) != 0u) { s.emissive += s.base; s.base = vec3(0.0); s.sss.c0.w = 0.0; s.sss.c3.x = 0.0; }
    return s;
}
// Radiance leaving the hit towards the ray origin. Diffuse-dominant: the reflected ray carries no
// second bounce; metals keep an ambient specular estimate so they do not turn black.
vec3 rtShadeHit(RtSurface s, vec3 P, vec3 V, RtHitLight light) {
    vec3 n = s.normal;
    float ndl = max(dot(n, light.sunDir), 0.0);
    float vis = 1.0;
#if defined(RT_HIT_SHADOW_RAY)
    if (ndl > 0.0) vis = rtShadowVisibility(P + n * 0.01, light.sunDir);
#endif
    vec3 amb = mix(light.groundColor, light.skyColor, n.y * 0.5 + 0.5);
#if defined(RT_HIT_ENVIRONMENT)
    amb = environmentBand(n, 4.0) * light.environmentIntensity;
#endif
    amb *= light.ambientScale;
    vec3 diff = s.base * (1.0 - s.metallic);
    vec3 F0 = mix(vec3(0.04), s.base, s.metallic);
    vec3 col = diff * (light.sunColor * light.sunIntensity * ndl * vis + amb * s.occlusion);
    if (aiverseSssActive(s.sss)) {
        vec3 ambBack = mix(light.groundColor, light.skyColor, -n.y * 0.5 + 0.5) * light.ambientScale;
        col += aiverseSssSunAmbient(s.sss, diff, s.metallic, n, V, light.sunDir, light.sunColor * light.sunIntensity,
                                    vis, 1.0, amb, ambBack, s.occlusion);
    }
#if defined(DYNAMIC_GI)
    col += diff * dynamicGiAt(P, n) * s.occlusion;
#endif
    vec3 R = reflect(-V, n);
    vec3 env = mix(mix(light.groundColor, light.skyColor, clamp(R.y * 0.5 + 0.5, 0.0, 1.0)), amb, s.roughness);
    col += env * F0 * s.occlusion;
    return col + s.emissive;
}
)";

inline const char* kRtHitMsl =
    "\n#if defined(RT_HIT_ENVIRONMENT)\n" AIVERSE_MSL_ENVIRONMENT_BAND "#endif\n"
    AIVERSE_MSL_SUBSURFACE_CORE
    R"(
#ifndef AIVERSE_TEXTURE_TABLE_CAPACITY
#define AIVERSE_TEXTURE_TABLE_CAPACITY 4096
#endif
struct AiverseTextureTable { array<texture2d<float>, AIVERSE_TEXTURE_TABLE_CAPACITY> textures; };
struct RtMaterial {
    float4 baseColor;
    packed_float3 emissive; float alphaCutoff;
    float metallic; float roughness; float normalScale; float occlusionStrength;
    uint baseTex; uint normalTex; uint ormTex; uint emissiveTex;
    float2 uvOffset; float2 uvScale;
    float uvRotation; uint flags; uint reserved0; uint reserved1;
    float4 subsurface[5];
};
struct RtInstance {
    float4 normalRow[3];
    float4 tint;
    ulong vertexAddress; ulong indexAddress;
    uint materialIndex; uint mask; uint firstIndex; uint indexCount;
    uint baseVertex; uint vertexStride; uint flags; uint reserved;
};
constant uint RT_NO_TEXTURE = 0xFFFFFFFFu;
constant uint RT_MAT_DOUBLE_SIDED = 1u, RT_MAT_ALPHA_TESTED = 2u, RT_MAT_UNLIT = 8u, RT_MAT_VERTEX_COLORS = 32u,
              RT_MAT_LINEAR_BASE = 64u, RT_MAT_LINEAR_EMISSIVE = 128u, RT_MAT_TWO_CHANNEL_NORMAL = 256u;
struct RtSurface { float3 base; float alpha; float3 normal; float metallic; float roughness; float3 emissive; float occlusion; AiverseSss sss; };
struct RtHitLight {
    float3 sunDir; float sunIntensity;
    float3 sunColor; float ambientScale;
    float3 skyColor; float environmentIntensity;
    float3 groundColor; float pad;
};
static float4 rtTexture(constant AiverseTextureTable& table, sampler smp, uint index, float2 uv, float lod) {
    return table.textures[index].sample(smp, uv, level(lod));
}
static float3 rtSrgbToLinear(float3 c) { return mix(c / 12.92f, pow((c + 0.055f) / 1.055f, float3(2.4f)), step(float3(0.04045f), c)); }
static float2 rtMaterialUv(RtMaterial m, float2 uv0) {
    float c = cos(m.uvRotation), s = sin(m.uvRotation);
    float2 uv = uv0 * m.uvScale;
    return float2(c * uv.x + s * uv.y, -s * uv.x + c * uv.y) + m.uvOffset;
}
static float3 rtWorldNormal(RtInstance inst, float3 objectNormal) {
    return normalize(float3(dot(inst.normalRow[0].xyz, objectNormal), dot(inst.normalRow[1].xyz, objectNormal),
                            dot(inst.normalRow[2].xyz, objectNormal)));
}
static bool rtAlphaTest(constant AiverseTextureTable& table, sampler smp, RtMaterial m, RtInstance inst, float2 uv0, float lod) {
    if ((m.flags & RT_MAT_ALPHA_TESTED) == 0u) return true;
    float a = m.baseColor.a * inst.tint.a;
    if (m.baseTex != RT_NO_TEXTURE) a *= rtTexture(table, smp, m.baseTex, rtMaterialUv(m, uv0), lod).a;
    return a >= m.alphaCutoff;
}
static RtSurface rtEvaluateMaterial(constant AiverseTextureTable& table, sampler smp, RtMaterial m, RtInstance inst,
                                    float2 uv0, float3 objectNormal, float4 objectTangent, float4 vertexColor,
                                    bool frontFace, float lod) {
    RtSurface s;
    float2 uv = rtMaterialUv(m, uv0);
    float4 base = m.baseColor;
    if (m.baseTex != RT_NO_TEXTURE) {
        float4 t = rtTexture(table, smp, m.baseTex, uv, lod);
        base *= float4((m.flags & RT_MAT_LINEAR_BASE) != 0u ? clamp(t.rgb, float3(0.0f), float3(1.0f)) : rtSrgbToLinear(t.rgb), t.a);
    }
    if ((m.flags & RT_MAT_VERTEX_COLORS) != 0u) base *= float4(vertexColor.rgb, 1.0f);
    base *= inst.tint;
    s.base = base.rgb; s.alpha = base.a;
    float3 n = rtWorldNormal(inst, objectNormal);
    if (!frontFace) n = -n;
    if (m.normalTex != RT_NO_TEXTURE) {
        float3 t = rtWorldNormal(inst, objectTangent.xyz);
        t = normalize(t - n * dot(n, t));
        float3 b = cross(n, t) * objectTangent.w;
        float3 tn = rtTexture(table, smp, m.normalTex, uv, lod).xyz * 2.0f - 1.0f;
        if ((m.flags & RT_MAT_TWO_CHANNEL_NORMAL) != 0u) tn.z = sqrt(max(0.0f, 1.0f - dot(tn.xy, tn.xy)));
        tn.xy *= m.normalScale;
        n = normalize(t * tn.x + b * tn.y + n * tn.z);
    }
    s.normal = n;
    s.metallic = m.metallic; s.roughness = m.roughness; s.occlusion = 1.0f;
    if (m.ormTex != RT_NO_TEXTURE) {
        float4 orm = rtTexture(table, smp, m.ormTex, uv, lod);
        s.roughness *= orm.g; s.metallic *= orm.b;
        s.occlusion = mix(1.0f, orm.r, m.occlusionStrength);
    }
    s.roughness = clamp(s.roughness, 0.045f, 1.0f); s.metallic = clamp(s.metallic, 0.0f, 1.0f);
    s.emissive = float3(m.emissive);
    if (m.emissiveTex != RT_NO_TEXTURE) {
        float3 e = rtTexture(table, smp, m.emissiveTex, uv, lod).rgb;
        s.emissive *= (m.flags & RT_MAT_LINEAR_EMISSIVE) != 0u ? max(e, float3(0.0f)) : rtSrgbToLinear(e);
    }
    s.sss = {m.subsurface[0], m.subsurface[1], m.subsurface[2], m.subsurface[3], m.subsurface[4]};
    if ((m.flags & RT_MAT_UNLIT) != 0u) { s.emissive += s.base; s.base = float3(0.0f); s.sss.c0.w = 0.0f; s.sss.c3.x = 0.0f; }
    return s;
}
// Environment / dynamic GI inputs are passed by the caller (MSL has no global resources):
// `ambient` = environmentBand(...) or the hemisphere, `dynamicGi` = dynamicGiAt(...) or 0.
static float3 rtShadeHit(RtSurface s, float3 P, float3 V, RtHitLight light, float3 ambient, float3 dynamicGi,
                         float sunVisibility) {
    float3 n = s.normal;
    float ndl = max(dot(n, light.sunDir), 0.0f);
    float3 amb = ambient * light.ambientScale;
    float3 diff = s.base * (1.0f - s.metallic);
    float3 F0 = mix(float3(0.04f), s.base, s.metallic);
    float3 col = diff * (light.sunColor * light.sunIntensity * ndl * sunVisibility + amb * s.occlusion) +
                 diff * dynamicGi * s.occlusion;
    if (aiverseSssActive(s.sss)) {
        float3 ambBack = mix(light.groundColor, light.skyColor, -n.y * 0.5f + 0.5f) * light.ambientScale;
        col += aiverseSssSunAmbient(s.sss, diff, s.metallic, n, V, light.sunDir, light.sunColor * light.sunIntensity,
                                    sunVisibility, 1.0f, amb, ambBack, s.occlusion);
    }
    float3 R = reflect(-V, n);
    float3 env = mix(mix(light.groundColor, light.skyColor, clamp(R.y * 0.5f + 0.5f, 0.0f, 1.0f)), amb, s.roughness);
    col += env * F0 * s.occlusion;
    return col + s.emissive;
}
static float3 rtHemisphere(RtHitLight light, float3 n) { return mix(light.groundColor, light.skyColor, n.y * 0.5f + 0.5f); }
)";

#endif

} // namespace aiverse::render::rt
