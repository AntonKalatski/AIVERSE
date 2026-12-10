// RT reflections, stage 4: the ray-query reflection kernel (GLSL, Vulkan GL_EXT_ray_query compute).
// The Metal kernel with the same bindings, uniforms and outputs is in RtReflectionShadersMetal.h.
//
// Per reflection texel (resolutionScale of the scene size; one full-resolution source texel each):
//   depth + surface G-buffer (SurfaceGBuffer.h) -> world position, normal, roughness;
//   roughness > maxRoughness or no model surface -> nothing (a = 0, the composite keeps raster);
//   hybrid: SSR hit (rgb, a = confidence) from PRISMA's kSsrHit pass; a >= ssrAccept: no ray;
//   ray: mirror below roughness 0.05, else GGX VNDF (Heitz 2018) with an interleaved-gradient
//   noise sequence rotated per frame (R2 offsets); origin offset along the normal (view-distance
//   scaled); rayQuery against the scene TLAS with mask opaque | alpha-tested (alpha-tested
//   candidates are tested against the material, RtHitShading.h); hit -> RtInstance (custom index =
//   RtScene row), vertices / indices through buffer device addresses, RtMaterial + bindless table,
//   rtrShadeHit (sun + GGX sun lobe + environment/hemisphere ambient + split-sum environment
//   specular + emissive, optional shadow ray); miss -> a = 0 (the raster environment specular is
//   already the miss radiance, so nothing changes).
// Outputs (RGBA16F storage images, same texel grid as the scene target):
//   image0: rgb = reflected radiance (scene-linear), a = confidence [0, 1]
//   image1: x = hit distance (world units, 0 = miss / no ray, -1 = SSR only), y = roughness,
//           z = view distance of the source texel (bilateral upsample), w = ray segments per sample when
//           rays were traced (1 with bounces = 1; 1..4 with more bounces), 0 = no ray.
// Interface for a denoiser (stage 5): image1.x / y and the history in Prisma (rtViews_).
//
// Bindings (VulkanComputeLayout::TextureResourcesRayQuery + texture table):
//   storage 0/1 (bindings 0/1) outputs; sampled slots 2..5 (bindings 6..9): depth, surface G-buffer,
//   SSR hit, environment atlas; storage buffers 0/1 (bindings 12/13): RtMaterialGpu[], RtInstanceGpu[];
//   uniform block binding 16 (RtReflectionUniforms); TLAS binding 17; set 1: bindless texture table.
#pragma once
#include "RtTraversalShaders.h"
#include "RtGeometryShaders.h"

#include "GiDynamicShaders.h"
#include "LightShaders.h"
#include "LumaWeaveVulkanShaders.h"
#include "ReflectionProbeShaders.h"
#include "RtHitShading.h"

#include <string>

namespace aiverse::render::rtrefl {

// std140, mirrored by the GLSL / MSL block `RtrU` (mat4 + 15 vec4 = 304 bytes).
struct Uniforms {
    float invViewProj[16];
    float eye[4];        // xyz camera, w = flip (1: texel row 0 = screen top, Metal)
    float size[4];       // reflection w, h, scene w, h
    float params0[4];    // maxRoughness, rayDistance, frame index, mirror roughness
    float params1[4];    // zeroToOne (1 Metal/Vulkan clip [0,1]; 0 GL), mode (0 hybrid, 1 full), spp, shadow rays
    float sunDir[4];     // towards the sun, w = intensity
    float sunColor[4];   // linear rgb, w = ambient scale
    float skyColor[4];   // linear rgb, w = environment intensity
    float groundColor[4];// linear rgb, w = environment rotation
    float env[4];        // x = environment atlas bound, y = SSR accept threshold, z = normal bias, w = view bias
    float ssr[4];        // x = SSR hit image bound as the miss fallback (full mode with an authored SSR effect),
                         // y = bounces (1..4), z = bounce max roughness, w = minimum path throughput
    float lights[4];     // x = raster light block bound (LightShaders.h dynLight), y = dynamic GI overlay bound,
                         // z = box reflection probes bound (ReflectionProbeShaders.h), w = debug instance colours
    float fog[4];        // linear fog colour, w = density (the model shader's exponential fog, applied along the ray)
    // rt/shading-complete (all zero = the earlier kernel path, byte-identical frames):
    float glass[4];      // x = glass on (transparent instances, mask bit1, traced as layers), y = layers (1..4),
                         // z = transmission tint by the glass colour (0..1), w = rows of the instance table (bounds)
    float ao[4];         // x = AO rays per hit (0 off, 1..2), y = radius (world units), z = strength,
                         // w = records of the material table (bounds)
    float luma[4];       // x = LumaWeave cluster lights at hits (light + cluster buffers bound), y = light count,
                         // z = 1 bounded grid; w = clusters only (no full scan) when > 0.5
    float lumaOrigin[4]; // LumaWeave cluster grid origin xyz
    float lumaCell[4];   // cell size xyz, w = 1 bounded
    float lumaDims[4];   // nx, ny, nz, cell count (as floats; exact below 2^24)
};
static_assert(sizeof(Uniforms) == 352, "RT reflection uniforms are std140 352 bytes");

// Sampled / storage / buffer slots shared by both backends (Metal texture(n) / buffer(n)).
constexpr int kOutReflection = 0, kOutAux = 1;
constexpr int kTexDepth = 2, kTexGbuffer = 3, kTexSsrHit = 4, kTexEnvironment = 5;
constexpr int kBufMaterials = 0, kBufInstances = 1;
// Hit lighting (raster data, same functions): light block (LightUniforms) + light texture (static grid /
// light map), dynamic GI overlay block (GiDynamicShaders.h U6) + atlas.
constexpr int kBufLights = 2, kBufDynamicGi = 3, kTexLights = 6, kTexDynamicGi = 7;
// Probe constants: Vulkan = tail of the dynamic GI buffer; Metal = own buffer(4). Probe atlas: Vulkan sampled
// slot 0 (binding 4); Metal texture(8) (textures 0/1 are the storage outputs there).
constexpr int kBufProbesMetal = 4, kTexProbeAtlasVulkan = 0, kTexProbeAtlasMetal = 8;
// LumaWeave words at hits: Metal buffer(5); Vulkan = the tail of the dynamic GI buffer after the probes (float 136).
constexpr int kBufLumaMetal = 5;
// Vulkan accepts only TLAS slot 0 (binding 17); Metal slot 0 = [[buffer(10)]] is the texture table,
// so the Metal kernel reads the TLAS from slot 1 = [[buffer(11)]].
constexpr int kAccelSlotVulkan = 0, kAccelSlotMetal = 1;

// The raster light / dynamic GI shader text with its uniform blocks moved to storage buffers and its
// samplers to explicit compute bindings (the functions themselves are the raster ones, not copies).
inline std::string rtReplaceOnce(std::string s, const std::string& from, const std::string& to) {
    const size_t at = s.find(from);
    return at == std::string::npos ? std::string() : s.replace(at, from.size(), to);
}
// [from, to) of s (from included, to excluded); empty when an anchor is missing.
inline std::string rtBetween(const std::string& s, const std::string& from, const std::string& to) {
    const size_t a = s.find(from);
    if (a == std::string::npos) return {};
    const size_t b = s.find(to, a + from.size());
    return b == std::string::npos ? std::string() : s.substr(a, b - a);
}
// LumaWeave lights at hits: the LumaWeave Vulkan shader text itself (struct LumaLight, lumaLightPoint,
// lumaSourceRadius, directUnshadowed and the PBR-reflected lumaPbrReflected), without its buffers / main.
// Empty when an anchor moved: the kernel then compiles without RT_LUMA and PRISMA reports it.
// WebGL2 cannot execute hardware ray-query compute. Keep source APIs empty.
#if defined(__EMSCRIPTEN__)
inline std::string rtLumaGlsl() { return {}; }
inline std::string rtHitLightingGlsl() { return {}; }
inline std::string glslKernelCommon(uint32_t) { return {}; }
inline std::string glslKernel(uint32_t) { return {}; }
#else
inline std::string rtLumaGlsl() {
    const std::string lights = AIVERSE_GLSL_LUMA_VK_LIGHTS, body = AIVERSE_GLSL_LUMA_VK_DIRECT_BODY;
    const std::string light = rtBetween(lights, "struct LumaLight {", "struct Tri");
    const std::string fns = rtBetween(lights, "// Kinds 0 point", "float importance(");
    const std::string pbr = rtBetween(body, "vec3 lumaPbrReflected(", "#endif\nvoid main()");
    if (light.empty() || fns.empty() || pbr.empty()) return {};
    return "#define RT_LUMA 1\n" + light + fns + pbr;
}
inline std::string rtHitLightingGlsl() {
    std::string lights = rtReplaceOnce(AIVERSE_GLSL_LIGHTS_AT("RtLightBlock", "rtLightTex"),
        "layout(std140) uniform RtLightBlock {", "layout(set = 0, binding = 14, std430) readonly buffer RtLightBlock {");
    lights = rtReplaceOnce(lights, "uniform highp sampler2D rtLightTex;", "layout(set = 0, binding = 10) uniform highp sampler2D rtLightTex;");
    std::string gi = rtReplaceOnce(AIVERSE_GLSL_DYNAMIC_GI_AT("rtGiTex"),
        "layout(std140) uniform U6 {", "layout(set = 0, binding = 15, std430) readonly buffer RtGiBlock {");
    gi = rtReplaceOnce(gi, "uniform highp sampler2D rtGiTex;", "layout(set = 0, binding = 11) uniform highp sampler2D rtGiTex;");
    // Box reflection probes (museum/probes): their constants follow the dynamic GI block in the same storage
    // buffer, the atlas is sampled slot 0 (binding 4); the probe functions are the model shader's.
    // LumaWeave lights / clusters / candidates (rtLumaData, uvec4 words) follow the probes in the same buffer.
    gi = rtReplaceOnce(gi, "vec4 u_dynamicGiCascades[6]; };",
                       "vec4 u_dynamicGiCascades[6]; vec4 u_reflectionProbe[25]; uvec4 rtLumaData[]; };");
    const std::string probes = std::string("layout(set = 0, binding = 4) uniform highp sampler2D rtProbeAtlas;\n"
                                           "#define REFLECTION_PROBE_ATLAS rtProbeAtlas\n") + AIVERSE_GLSL_REFLECTION_PROBES;
    if (lights.empty() || gi.empty()) return {};
    return lights + gi + probes + rtLumaGlsl();   // empty light / GI pieces make the kernel fail to compile (reported)
}

// Everything except main(): bindings, records, vertex fetch, traversal, sampling, hit shading.
// Tests append their own main() (RT hit probes); glslKernel() appends the reflection main().
inline std::string glslKernelCommon(uint32_t textureCapacity) {
    std::string s;
    s += "#extension GL_EXT_nonuniform_qualifier : require\n"
         "#extension GL_EXT_buffer_reference : require\n"
         "#extension GL_EXT_buffer_reference_uvec2 : require\n";
    s += "#define AIVERSE_TEXTURE_TABLE_CAPACITY " + std::to_string(textureCapacity) + "\n";
    s += R"(
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba16f) uniform writeonly image2D outReflection;
layout(set = 0, binding = 1, rgba16f) uniform writeonly image2D outAux;
layout(set = 0, binding = 6) uniform sampler2D sceneDepth;
layout(set = 0, binding = 7) uniform sampler2D surfaceGbuffer;
layout(set = 0, binding = 8) uniform sampler2D ssrHit;
layout(set = 0, binding = 9) uniform sampler2D rtEnvironment;
layout(set = 0, binding = 16, std140) uniform RtrU {
    mat4 invViewProj; vec4 eye; vec4 size; vec4 params0; vec4 params1;
    vec4 sunDir; vec4 sunColor; vec4 skyColor; vec4 groundColor; vec4 env; vec4 pad0; vec4 pad1; vec4 fog;
    vec4 glass; vec4 ao; vec4 luma; vec4 lumaOrigin; vec4 lumaCell; vec4 lumaDims;
} cb;
layout(set = 0, binding = 17) uniform accelerationStructureEXT scene;
layout(set = 1, binding = 0) uniform sampler2D aiverseTextureTable[AIVERSE_TEXTURE_TABLE_CAPACITY];
#define RT_TEXTURE_LOD(i, uv, l) textureLod(aiverseTextureTable[nonuniformEXT(i)], uv, l)
#define tex13 rtEnvironment
#define u_environment vec4(cb.groundColor.w, cb.skyColor.w, 0.0, 0.0)
#define RT_HIT_ENVIRONMENT 1
// Point / spot lights, static light grid (baked shadows + indirect), light map: the raster dynLight
// (LightShaders.h), its block read from a storage buffer (all vec4: std430 == std140). Optional shadow
// ray for the per-pixel lights through the TLAS (shadowRays), hooked by AIVERSE_LIGHT_SHADOW.
float rtrLightShadow(vec3 p, vec3 l, float d);
#define AIVERSE_LIGHT_SHADOW(p, l, d) rtrLightShadow(p, l, d)
#define DYNAMIC_GI 1
#define AIVERSE_REFLECTION_PROBES 1
)";
    s += rtHitLightingGlsl();
    s += rt::kRtHitGlsl;
    s += AIVERSE_GLSL_SUBSURFACE_LOCAL;   // subsurface lamps behind the hit (shared with the model shader)
    s += R"(
)" ;
    s += kRtGeometryGlsl;
    s += R"(
)" ;
    s += kRtTraversalGlsl;
    s += R"(

float rtShadowVisibility(vec3 p, vec3 l) {
    return rtrTrace(p, l, 1.0e4, 5u, true).hit ? 0.0 : 1.0;
}

)" R"(// Glass (rt/shading-complete): transparent instances (mask bit1) are built non-opaque in the TLAS (RtScene
// kAccelInstanceForceNoOpaque), so every one of their triangles reaches this candidate loop. Opaque instances
// commit as usual (alpha-tested ones after rtAlphaTest); glass candidates are never committed: the nearest
// RTR_GLASS_LAYERS of them in front of the final opaque hit are kept, sorted by distance.
const uint RT_MASK_TRANSPARENT = 2u;
struct RtrGlass { int count; float t[4]; uint custom[4]; uint prim[4]; vec2 bc[4]; bool front[4]; };
RtrHit rtrTraceGlass(vec3 o, vec3 d, float tMax, int maxLayers, out RtrGlass g) {
    g.count = 0;
    for (int k = 0; k < 4; ++k) { g.t[k] = 0.0; g.custom[k] = 0u; g.prim[k] = 0u; g.bc[k] = vec2(0.0); g.front[k] = true; }
    rayQueryEXT q;
    rayQueryInitializeEXT(q, scene, gl_RayFlagsNoneEXT, 7u, o, 0.0, d, tMax);
    while (rayQueryProceedEXT(q)) {
        if (rayQueryGetIntersectionTypeEXT(q, false) != gl_RayQueryCandidateIntersectionTriangleEXT) continue;
        uint c = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false));
        uint prim = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false));
        if (!rtrRecordOk(c, prim)) continue;
        RtInstance inst = rtInstances[c];
        RtMaterial m = rtMaterials[inst.materialIndex];
        vec2 bc = rayQueryGetIntersectionBarycentricsEXT(q, false);
        if (!rtAlphaTest(m, inst, rtrUv(inst, prim, bc), 0.0)) continue;
        if ((inst.mask & RT_MASK_TRANSPARENT) == 0u) { rayQueryConfirmIntersectionEXT(q); continue; }
        float t = rayQueryGetIntersectionTEXT(q, false);
        int n = g.count;
        if (n >= maxLayers && t >= g.t[maxLayers - 1]) continue;
        int k = min(n, maxLayers - 1);   // insertion slot; the farthest layer drops out when full
        while (k > 0 && g.t[k - 1] > t) {
            g.t[k] = g.t[k - 1]; g.custom[k] = g.custom[k - 1]; g.prim[k] = g.prim[k - 1];
            g.bc[k] = g.bc[k - 1]; g.front[k] = g.front[k - 1];
            --k;
        }
        g.t[k] = t; g.custom[k] = c; g.prim[k] = prim; g.bc[k] = bc;
        g.front[k] = rtrFrontFace(inst, prim, d);
        g.count = min(n + 1, maxLayers);
    }
    RtrHit h;
    h.hit = rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT;
    h.t = h.hit ? rayQueryGetIntersectionTEXT(q, true) : 0.0;
    h.custom = h.hit ? uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true)) : 0u;
    h.prim = h.hit ? uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)) : 0u;
    h.bc = h.hit ? rayQueryGetIntersectionBarycentricsEXT(q, true) : vec2(0.0);
    if (h.hit && !rtrRecordOk(h.custom, h.prim)) h.hit = false;
    h.front = h.hit ? rtrFrontFace(rtInstances[h.custom], h.prim, d) : true;
    if (h.hit) while (g.count > 0 && g.t[g.count - 1] >= h.t) g.count -= 1;   // layers behind the opaque hit
    return h;
}

// Interleaved gradient noise (Jimenez 2014) + R2 sequence offset per frame.
float rtrIgn(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec2 rtrNoise(uvec2 p, float frame, float sampleIndex) {
    float f = frame + sampleIndex * 7.0;
    vec2 q = vec2(p) + vec2(5.588238 * f, 5.588238 * f * 0.7548776662);
    return fract(vec2(rtrIgn(q), rtrIgn(q.yx + vec2(17.0, 59.0))) + f * vec2(0.7548776662, 0.5698402910));
}
// GGX visible-normal sample (Heitz 2018), tangent space, alpha = roughness^2.
vec3 rtrSampleVndf(vec3 Ve, float alpha, vec2 xi) {
    vec3 Vh = normalize(vec3(alpha * Ve.x, alpha * Ve.y, Ve.z));
    float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    vec3 T1 = lensq > 0.0 ? vec3(-Vh.y, Vh.x, 0.0) * inversesqrt(lensq) : vec3(1.0, 0.0, 0.0);
    vec3 T2 = cross(Vh, T1);
    float r = sqrt(xi.x), phi = 2.0 * RT_PI * xi.y;
    float t1 = r * cos(phi), t2 = r * sin(phi);
    float s = 0.5 * (1.0 + Vh.z);
    t2 = (1.0 - s) * sqrt(max(1.0 - t1 * t1, 0.0)) + s * t2;
    vec3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0, 1.0 - t1 * t1 - t2 * t2)) * Vh;
    return normalize(vec3(alpha * Nh.x, alpha * Nh.y, max(Nh.z, 1e-6)));
}
vec3 rtrReflectDir(vec3 N, vec3 V, float rough, vec2 xi, float mirror) {
    vec3 R = reflect(-V, N);
    if (rough < mirror) return R;
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N)), B = cross(N, T);
    vec3 Ve = vec3(dot(V, T), dot(V, B), dot(V, N));
    vec3 H = rtrSampleVndf(Ve, rough * rough, xi);
    vec3 L = reflect(-V, T * H.x + B * H.y + N * H.z);
    return dot(L, N) > 1e-4 ? normalize(L) : R;
}
vec3 rtrOct(vec2 e) {
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    float t = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -t : t;
    n.y += n.y >= 0.0 ? -t : t;
    return normalize(n);
}
float rtrLightShadow(vec3 p, vec3 l, float d) {
    if (cb.params1.w < 0.5) return 1.0;
    return rtrTrace(p + l * 0.02, l, max(d - 0.05, 0.0), 5u, true).hit ? 0.0 : 1.0;
}
)" R"(// The model shader's local light terms at a hit: dynLight (point / spot lights, static grid with its baked
// shadows and indirect, light map) as `col += diff * dd + (F0 + 0.15 (1 - rough)(1 - metallic)) * ds`, the
// dynamic GI overlay as `col += diff * dynamicGiAt(P, n) * occlusion`, and dynLight's ambient visibility
// (the grid's sky visibility) that scales the hemisphere / environment exactly as in the model shader.
#ifdef RT_LUMA
vec3 rtrLumaLights(RtSurface s, vec3 P, vec3 V);
#endif
vec3 rtrLocalLights(RtSurface s, vec3 P, vec3 V, out float ambientVisibility) {
    ambientVisibility = 1.0;
    vec3 col = vec3(0.0);
    vec3 diff = s.base * (1.0 - s.metallic);
    if (cb.pad1.x > 0.5) {
        vec3 dd, ds;
        dynLight(P, s.normal, V, s.roughness, dd, ds, ambientVisibility, s.occlusion);
        vec3 F0 = mix(vec3(0.04), s.base, s.metallic);
        col += diff * dd + (F0 + 0.15 * (1.0 - s.roughness) * (1.0 - s.metallic)) * ds;
        if (aiverseSssActive(s.sss) && mod(s.sss.c4.w, 2.0) >= 1.0)
            col += diff * aiverseSssLocal(s.sss, P, s.normal, V, aiverseSssThin(s.sss, s.metallic), s.sss.c2.w * 0.5, s.sss.c0.rgb);
    }
    if (cb.pad1.y > 0.5) col += diff * dynamicGiAt(P, s.normal) * s.occlusion;
#ifdef RT_LUMA
    if (cb.luma.x > 0.5) col += rtrLumaLights(s, P, V);
#endif
    return col;
}
// RT ambient occlusion at a hit (hitAo): 1..2 cosine-distributed short rays through the TLAS around the hit
// normal, the occluded share weighted by (1 - t / radius). The caller scales the hit radiance by it, as PRISMA's
// SSAO scales the raster pixel (kAoApply: colour * ao), so a reflected corner darkens like the corner itself.
float rtrHitAo(vec3 P, vec3 n, uvec2 p, float sampleIndex) {
    int rays = clamp(int(cb.ao.x + 0.5), 0, 2);
    if (rays == 0 || cb.ao.y <= 0.0) return 1.0;
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, n)), B = cross(n, T);
    float occ = 0.0;
    for (int k = 0; k < 2; ++k) {
        if (k >= rays) break;
        vec2 xi = rtrNoise(p, cb.params0.z, 17.0 + sampleIndex * 2.0 + float(k));
        float r = sqrt(xi.x), phi = 2.0 * RT_PI * xi.y;
        vec3 dir = normalize(T * (r * cos(phi)) + B * (r * sin(phi)) + n * sqrt(max(1.0 - xi.x, 0.0)));
        RtrHit h = rtrTrace(P + n * 0.01, dir, cb.ao.y, 5u, false);
        if (h.hit) occ += 1.0 - h.t / cb.ao.y;
    }
    return clamp(1.0 - cb.ao.z * occ / float(rays), 0.0, 1.0);
}
// LumaWeave lights at a hit (luma.x): the LumaWeave cluster grid of the frame (LumaWeaveClusters CSR: cell =
// (first, count, total, flags bit0 = overflow -> all lights), candidates packed 4 per uvec4 after the cells) and its
// PBR-reflected direct term (lumaPbrReflected, the LumaWeave High/Ultra receiver formula, exact estimator: every
// candidate), shadow-casting lights through the TLAS with shadowRays. Data words in rtLumaData: lights (5 uvec4
// each), cells, candidates.
#ifdef RT_LUMA
LumaLight rtrLumaLight(uint i) {
    uint b = i * 5u;
    LumaLight l;
    l.positionRadius = uintBitsToFloat(rtLumaData[b]);
    l.colorIntensity = uintBitsToFloat(rtLumaData[b + 1u]);
    l.directionCone = uintBitsToFloat(rtLumaData[b + 2u]);
    l.settings = uintBitsToFloat(rtLumaData[b + 3u]);
    l.identity = rtLumaData[b + 4u];
    return l;
}
vec3 rtrLumaLights(RtSurface s, vec3 P, vec3 V) {
    uint lightCount = uint(cb.luma.y + 0.5);
    if (cb.luma.x < 0.5 || lightCount == 0u) return vec3(0.0);
    uint cellBase = lightCount * 5u, cellCount = uint(cb.lumaDims.w + 0.5);
    ivec3 dims = ivec3(cb.lumaDims.xyz + 0.5);
    ivec3 cell = ivec3(floor((P - cb.lumaOrigin.xyz) / cb.lumaCell.xyz));
    bool outside = any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, dims));
    uint first = 0u, count = lightCount;
    bool scanAll = true;
    if (outside) {
        if (cb.lumaCell.w > 0.5) return vec3(0.0);   // bounded grid: no source reaches outside it
    } else {
        uint ci = uint(cell.x) + uint(dims.x) * (uint(cell.y) + uint(dims.y) * uint(cell.z));
        if (ci >= cellCount) return vec3(0.0);   // grid and packet disagree: no lights
        uvec4 e = rtLumaData[cellBase + ci];
        scanAll = (e.w & 1u) != 0u;
        // A cell never lists more candidates than there are lights: bounds the loop even on a bad packet (an
        // unbounded count from words past the buffer hung / faulted the M3, rt/fixes-m3).
        first = e.x; count = scanAll ? lightCount : min(e.y, lightCount);
    }
    vec3 sum = vec3(0.0);
    for (uint j = 0u; j < count; ++j) {
        uint k = first + j;
        uint id = scanAll ? j : rtLumaData[cellBase + cellCount + k / 4u][k % 4u];
        if (id >= lightCount) continue;
        LumaLight l = rtrLumaLight(id);
        vec3 c = lumaPbrReflected(l, P, s.normal, V, s.base, s.metallic, s.roughness);
        if (!(max(c.r, max(c.g, c.b)) > 0.0)) continue;
        if (l.settings.z > 0.5) {
            vec3 toLight = lumaLightPoint(l, P) - P;
            float d = length(toLight);
            if (d > 0.05) c *= rtrLightShadow(P + s.normal * 0.02, toLight / d, d);
        }
        sum += c;
    }
    return sum;
}
#endif
vec3 rtrFog(vec3 col, float t) {
    return cb.fog.w > 0.0 ? mix(col, cb.fog.rgb, 1.0 - exp(-t * cb.fog.w)) : col;
}
vec3 rtrEnvironment(vec3 d, float rough) {
    float band = clamp(rough, 0.0, 1.0) * 3.0, lo = floor(band);
    return mix(environmentBand(d, lo), environmentBand(d, min(lo + 1.0, 3.0)), fract(band));
}
// Subsurface block at a hit (SubsurfaceShaders.h core): thin split with the far side's sun visibility (shadow ray
// from below the surface), wrap + backlight with the constant path, ambient of the far hemisphere.
vec3 rtrSubsurface(RtSurface s, vec3 P, vec3 V, vec3 L, vec3 sun, float vis, bool shadowRay, bool envOn, vec3 amb,
                   vec3 skyC, vec3 groundC, float ambVis) {
    vec3 n = s.normal;
    float visBack = 1.0;
    if (shadowRay && dot(n, L) < 0.0) visBack = rtShadowVisibility(P - n * 0.02, L);
    vec3 ambBack = envOn ? environmentBand(-n, 4.0) * cb.sunColor.w * ambVis : mix(groundC, skyC, -n.y * 0.5 + 0.5) * cb.sunColor.w;
    return aiverseSssSunAmbient(s.sss, s.base * (1.0 - s.metallic), s.metallic, n, V, L, sun, vis, visBack, amb, ambBack, s.occlusion);
}
// Radiance towards the ray origin: the PBR model shader's terms without shadow maps, point lights
// and baked GI (one bounce, no recursion). V points from the hit to the ray origin.
vec3 rtrShadeHit(RtSurface s, vec3 P, vec3 V, bool shadowRay) {
    vec3 n = s.normal;
    // Local lights / GI first: dynLight's ambient visibility scales sky and ground as in the model shader.
    float ambVis;
    vec3 local = rtrLocalLights(s, P, V, ambVis);
    vec3 skyC = cb.skyColor.rgb * ambVis, groundC = cb.groundColor.rgb * ambVis;
    vec3 L = normalize(cb.sunDir.xyz);
    float ndl = max(dot(n, L), 0.0), ndv = max(dot(n, V), 1e-4);
    float vis = 1.0;
    if (shadowRay && ndl > 0.0) vis = rtShadowVisibility(P + n * 0.02, L);
    vec3 sun = cb.sunColor.rgb * cb.sunDir.w;
    bool envOn = cb.env.x > 0.5;
    vec3 amb = envOn ? environmentBand(n, 4.0) : mix(groundC, skyC, n.y * 0.5 + 0.5);
    amb *= cb.sunColor.w;
    if (envOn) amb *= ambVis;
    vec3 diff = s.base * (1.0 - s.metallic);
    vec3 F0 = mix(vec3(0.04), s.base, s.metallic);
    float rough = s.roughness;
    vec3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (RT_PI * dd * dd);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float gv = 0.25 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);
    vec3 spec = D * gv * F * ndl * RT_PI;
    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 R = reflect(-V, n);
    vec3 env = mix(mix(groundC, skyC, clamp(R.y * 0.5 + 0.5, 0.0, 1.0)), amb, rough);
    if (envOn) { env = rtrEnvironment(R, rough) * cb.sunColor.w * ambVis; AB = environmentBrdf(ndv, rough, AB); }
    // Box reflection probes at the hit (the model shader's env = mix(env, probe, coverage)).
    if (cb.pad1.z > 0.5) {
        float probeTotal;
        vec3 probeSpec = reflectionProbeSpecular(P, R, rough, probeTotal);
        if (probeTotal > 0.0) env = mix(env, probeSpec, probeTotal);
    }
    vec3 col = diff * (amb * s.occlusion + sun * ndl * vis) + sun * spec * vis + env * (F0 * AB.x + AB.y) * s.occlusion;
    col += amb * s.occlusion * s.base * pow(1.0 - ndv, 3.0) * 0.25;   // the model shader's rim term
    if (aiverseSssActive(s.sss)) col += rtrSubsurface(s, P, V, L, sun, vis, shadowRay, envOn, amb, skyC, groundC, ambVis);
    return col + local + s.emissive;
}

// Multi-bounce (bounces > 1): rtrShadeHit split into what a continuation ray cannot replace (sun diffuse +
// sun lobe, diffuse ambient, rim, emissive: returned) and the split-sum environment specular
// envSpec = env * Ws with Ws = (F0 A + B) * occlusion, the share a continuation ray replaces.
// bounces = 1 keeps calling rtrShadeHit (the stage-4 result, byte for byte).
vec3 rtrShadeHitParts(RtSurface s, vec3 P, vec3 V, bool shadowRay, out vec3 envSpec, out vec3 Ws) {
    vec3 n = s.normal;
    // Local lights / GI first: dynLight's ambient visibility scales sky and ground as in the model shader.
    float ambVis;
    vec3 local = rtrLocalLights(s, P, V, ambVis);
    vec3 skyC = cb.skyColor.rgb * ambVis, groundC = cb.groundColor.rgb * ambVis;
    vec3 L = normalize(cb.sunDir.xyz);
    float ndl = max(dot(n, L), 0.0), ndv = max(dot(n, V), 1e-4);
    float vis = 1.0;
    if (shadowRay && ndl > 0.0) vis = rtShadowVisibility(P + n * 0.02, L);
    vec3 sun = cb.sunColor.rgb * cb.sunDir.w;
    bool envOn = cb.env.x > 0.5;
    vec3 amb = envOn ? environmentBand(n, 4.0) : mix(groundC, skyC, n.y * 0.5 + 0.5);
    amb *= cb.sunColor.w;
    if (envOn) amb *= ambVis;
    vec3 diff = s.base * (1.0 - s.metallic);
    vec3 F0 = mix(vec3(0.04), s.base, s.metallic);
    float rough = s.roughness;
    vec3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (RT_PI * dd * dd);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float gv = 0.25 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);
    vec3 spec = D * gv * F * ndl * RT_PI;
    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 R = reflect(-V, n);
    vec3 env = mix(mix(groundC, skyC, clamp(R.y * 0.5 + 0.5, 0.0, 1.0)), amb, rough);
    if (envOn) { env = rtrEnvironment(R, rough) * cb.sunColor.w * ambVis; AB = environmentBrdf(ndv, rough, AB); }
    // Box reflection probes at the hit (the model shader's env = mix(env, probe, coverage)).
    if (cb.pad1.z > 0.5) {
        float probeTotal;
        vec3 probeSpec = reflectionProbeSpecular(P, R, rough, probeTotal);
        if (probeTotal > 0.0) env = mix(env, probeSpec, probeTotal);
    }
    Ws = (F0 * AB.x + AB.y) * s.occlusion;
    envSpec = env * Ws;
    vec3 col = diff * (amb * s.occlusion + sun * ndl * vis) + sun * spec * vis;
    col += amb * s.occlusion * s.base * pow(1.0 - ndv, 3.0) * 0.25;
    if (aiverseSssActive(s.sss)) col += rtrSubsurface(s, P, V, L, sun, vis, shadowRay, envOn, amb, skyC, groundC, ambVis);
    return col + local + s.emissive;
}

)" R"(// Radiance of a ray that leaves the TLAS: the environment the model shader uses (atlas or hemisphere) and the
// box probe at the origin, mirror lobe. Only for glass paths (without glass a miss keeps the raster specular).
vec3 rtrMissRadiance(vec3 o, vec3 d) {
    vec3 env = cb.env.x > 0.5 ? rtrEnvironment(d, 0.0) * cb.sunColor.w
                              : mix(cb.groundColor.rgb, cb.skyColor.rgb, clamp(d.y * 0.5 + 0.5, 0.0, 1.0));
    if (cb.pad1.z > 0.5) {
        float probeTotal;
        vec3 probeSpec = reflectionProbeSpecular(o, d, 0.0, probeTotal);
        if (probeTotal > 0.0) env = mix(env, probeSpec, probeTotal);
    }
    return env;
}
// Front-to-back over the glass layers of one ray (origin o, direction d), then `behind` (the opaque hit's
// radiance, or the miss environment). Per layer, with the surface from the hit material (base colour x tint,
// alpha = base alpha x tint alpha) and its split-sum specular weight Ws (Fresnel of the layer, F0 = 0.04 for
// dielectrics, from rtrShadeHitParts):
//   radiance += T * (alpha * body + envSpec)    body = direct + diffuse ambient + emissive; envSpec = the layer's
//                                               own reflection (environment / probe) weighted by its Fresnel
//   T *= (1 - alpha) * (1 - Ws) * mix(1, base, alpha * tint)
// Ws <= 1 and alpha in [0, 1], so T never grows: energy is bounded by the opaque path.
vec3 rtrGlassComposite(RtrGlass g, vec3 o, vec3 d, vec3 behind, bool shadow) {
    vec3 sum = vec3(0.0), T = vec3(1.0);
    for (int i = 0; i < 4; ++i) {
        if (i >= g.count) break;
        RtInstance inst = rtInstances[g.custom[i]];
        RtMaterial m = rtMaterials[inst.materialIndex];
        RtVertexData vd = rtrFetch(inst, g.prim[i], g.bc[i]);
        vec3 P = o + d * g.t[i];
        RtSurface s = rtEvaluateMaterial(m, inst, vd.uv, vd.n, vd.t, vd.c, g.front[i], 0.0);
        if (dot(s.normal, d) > 0.0) s.normal = -s.normal;   // both interfaces of a solid face the ray
        float a = clamp(s.alpha, 0.0, 1.0);
        vec3 envSpec, Ws;
        vec3 body = rtrShadeHitParts(s, P, -d, shadow, envSpec, Ws);
        Ws = clamp(Ws, vec3(0.0), vec3(1.0));
        sum += T * (a * body + envSpec);
        T *= (1.0 - a) * (vec3(1.0) - Ws) * mix(vec3(1.0), s.base, a * clamp(cb.glass.z, 0.0, 1.0));
        if (max(T.r, max(T.g, T.b)) < 1e-3) return sum;
    }
    return sum + T * behind;
}

// Path from the first hit (surface sf at HP, reached along rd; dist = view distance + path length so far).
// At every hit: radiance += throughput * (direct + diffuse ambient + rim + emissive); when the path goes on
// (segments left, a lit hit surface at most bounceMaxRoughness rough) the environment specular keeps the share
// 1 - wc and a new ray (mirror below the mirror roughness, else GGX VNDF with its own noise dimension) replaces
// the share wc = 1 - smoothstep(0.75 bmr, bmr, roughness): throughput *= Ws * wc (split-sum F of the hit
// material x roughness fade, never above 1 -> energy cannot grow with the bounce count). Miss / last segment /
// throughput below the minimum: the environment specular of the surface (what bounces = 1 shows there).
vec3 rtrPath(uvec2 p, float sampleIndex, RtSurface sf0, uint flags0, vec3 HP0, vec3 rd0, float dist0, out float segments) {
    int bounces = clamp(int(cb.pad0.y + 0.5), 1, 4);
    float bmr = cb.pad0.z;
    bool shadow = cb.params1.w > 0.5;
    RtSurface sf = sf0;
    uint flags = flags0;
    vec3 HP = HP0, rd = rd0, radiance = vec3(0.0), thr = vec3(1.0);
    float dist = dist0;
    segments = 1.0;
    for (int b = 1; b < 4; ++b) {
        vec3 envSpec, Ws;
        radiance += thr * rtrShadeHitParts(sf, HP, -rd, shadow, envSpec, Ws);
        float wc = 0.0;
        if (b < bounces && (flags & RT_MAT_UNLIT) == 0u && sf.roughness <= bmr)
            wc = 1.0 - smoothstep(bmr * 0.75, bmr, sf.roughness);
        vec3 thrNext = thr * Ws * wc;
        if (wc <= 0.0 || max(thrNext.r, max(thrNext.g, thrNext.b)) < cb.pad0.w) return radiance + thr * envSpec;
        vec3 Nh = dot(sf.normal, rd) > 0.0 ? -sf.normal : sf.normal;
        vec2 xi = rtrNoise(p, cb.params0.z, sampleIndex + 4.0 * float(b));
        vec3 R2 = rtrReflectDir(Nh, -rd, sf.roughness, xi, cb.params0.w);
        vec3 o2 = HP + Nh * (cb.env.z + cb.env.w * dist);
        RtrHit h2 = rtrTrace(o2, R2, cb.params0.y, 5u, false);
        segments += 1.0;
        if (!h2.hit) return radiance + thr * envSpec;
        RtInstance inst2 = rtInstances[h2.custom];
        if (inst2.materialIndex == 0xFFFFFFFFu) return radiance + thr * envSpec;
        radiance += thr * envSpec * (1.0 - wc);
        RtMaterial m2 = rtMaterials[inst2.materialIndex];
        RtVertexData vd = rtrFetch(inst2, h2.prim, h2.bc);
        HP = o2 + R2 * h2.t;
        dist += h2.t;
        rd = R2;
        sf = rtEvaluateMaterial(m2, inst2, vd.uv, vd.n, vd.t, vd.c, h2.front, 0.0);
        flags = m2.flags;
        thr = thrNext;
    }
    vec3 envSpec, Ws;
    radiance += thr * rtrShadeHitParts(sf, HP, -rd, shadow, envSpec, Ws);
    return radiance + thr * envSpec;
}

)";
    return s;
}

inline std::string glslKernel(uint32_t textureCapacity) {
    return glslKernelCommon(textureCapacity) + R"(
void main() {
    uvec2 p = gl_GlobalInvocationID.xy;
    if (p.x >= uint(cb.size.x) || p.y >= uint(cb.size.y)) return;
    ivec2 full = ivec2(cb.size.zw);
    ivec2 fp = clamp(ivec2((vec2(p) + 0.5) * cb.size.zw / cb.size.xy), ivec2(0), full - 1);
    vec4 outR = vec4(0.0), outA = vec4(0.0);
    uint dbgRow = 0xFFFFFFFFu;   // diagnostics: first TLAS row hit (debugInstances)
    float d = texelFetch(sceneDepth, fp, 0).r;
    vec4 g = texelFetch(surfaceGbuffer, fp, 0);
    float rough = g.z;
    if (d < 0.99999 && rough > 0.02 && rough <= cb.params0.x) {
        vec2 sp = (vec2(fp) + 0.5) / vec2(full);
        if (cb.eye.w > 0.5) sp.y = 1.0 - sp.y;
        float z = cb.params1.x > 0.5 ? d : d * 2.0 - 1.0;
        vec4 h4 = cb.invViewProj * vec4(sp * 2.0 - 1.0, z, 1.0);
        vec3 P = h4.xyz / h4.w;
        vec3 N = rtrOct(g.xy);
        vec3 toEye = cb.eye.xyz - P;
        float viewDist = length(toEye);
        vec3 V = toEye / max(viewDist, 1e-4);
        if (dot(N, V) < 0.0) N = -N;
        outA.yz = vec2(rough, viewDist);
        vec4 ssr = vec4(0.0);
        bool hybrid = cb.params1.y < 0.5;
        bool ssrOn = hybrid || cb.pad0.x > 0.5;   // full mode: SSR only where every ray missed
        if (ssrOn) ssr = texelFetch(ssrHit, fp, 0);
        // Hybrid: SSR weight from its confidence (hit certainty x screen-edge x distance fade, kSsrHit). At or above
        // ssrAccept no ray is traced; in the band of 0.4 below it the traced radiance is blended into the SSR one in
        // linear HDR colour (both scene-referred, before exposure), so the SSR / RT border has no step.
        float wSsr = hybrid ? (ssr.a >= cb.env.y ? 1.0 : smoothstep(max(cb.env.y - 0.4, 0.0), cb.env.y, ssr.a)) : 0.0;
        if (wSsr >= 1.0) {
            outR = vec4(ssr.rgb, 1.0);
            outA.x = -1.0;
        } else {
            vec3 origin = P + N * (cb.env.z + cb.env.w * viewDist);
            int spp = clamp(int(cb.params1.z + 0.5), 1, 4);
            vec3 sum = vec3(0.0);
            float hits = 0.0, tSum = 0.0, segTotal = 0.0;
            bool multi = cb.pad0.y > 1.5;
            for (int i = 0; i < 4; ++i) {
                if (i >= spp) break;
                vec2 xi = rtrNoise(p, cb.params0.z, float(i));
                vec3 R = rtrReflectDir(N, V, rough, xi, cb.params0.w);
                if (cb.glass.x > 0.5) {
                    // Glass: layers in front of the opaque hit (or of the environment), then the opaque path.
                    RtrGlass gl;
                    RtrHit h = rtrTraceGlass(origin, R, cb.params0.y, clamp(int(cb.glass.y + 0.5), 1, 4), gl);
                    segTotal += 1.0;
                    bool opaque = h.hit && rtInstances[h.custom].materialIndex != 0xFFFFFFFFu;
                    if (!opaque && gl.count == 0) continue;
                    vec3 behind;
                    if (dbgRow == 0xFFFFFFFFu) dbgRow = gl.count > 0 ? gl.custom[0] : (opaque ? h.custom : 0xFFFFFFFFu);
                    if (opaque) {
                        RtInstance inst = rtInstances[h.custom];
                        RtMaterial m = rtMaterials[inst.materialIndex];
                        RtVertexData vd = rtrFetch(inst, h.prim, h.bc);
                        vec3 HP = origin + R * h.t;
                        RtSurface sf = rtEvaluateMaterial(m, inst, vd.uv, vd.n, vd.t, vd.c, h.front, 0.0);
                        if (multi) {
                            float segs = 1.0;
                            behind = rtrPath(p, float(i), sf, m.flags, HP, R, viewDist + h.t, segs);
                            segTotal += segs - 1.0;
                        } else {
                            behind = rtrShadeHit(sf, HP, -R, cb.params1.w > 0.5);
                        }
                        if (cb.ao.x > 0.5) behind *= rtrHitAo(HP, dot(sf.normal, R) > 0.0 ? -sf.normal : sf.normal, p, float(i));
                    } else {
                        behind = rtrMissRadiance(origin, R);
                    }
                    float tFront = gl.count > 0 ? gl.t[0] : h.t;
                    if (gl.count > 0) {
                        if (opaque) behind = rtrFog(behind, h.t - tFront);
                        sum += rtrFog(rtrGlassComposite(gl, origin, R, behind, cb.params1.w > 0.5), tFront);
                    } else {
                        sum += rtrFog(behind, h.t);
                    }
                    hits += 1.0;
                    tSum += tFront;
                    continue;
                }
                RtrHit h = rtrTrace(origin, R, cb.params0.y, 5u, false);
                segTotal += 1.0;
                if (!h.hit) continue;
                RtInstance inst = rtInstances[h.custom];
                if (inst.materialIndex == 0xFFFFFFFFu) continue;
                if (dbgRow == 0xFFFFFFFFu) dbgRow = h.custom;
                RtMaterial m = rtMaterials[inst.materialIndex];
                RtVertexData vd = rtrFetch(inst, h.prim, h.bc);
                vec3 HP = origin + R * h.t;
                RtSurface sf = rtEvaluateMaterial(m, inst, vd.uv, vd.n, vd.t, vd.c, h.front, 0.0);
                float ao = cb.ao.x > 0.5 ? rtrHitAo(HP, dot(sf.normal, R) > 0.0 ? -sf.normal : sf.normal, p, float(i)) : 1.0;
                if (multi) {
                    float segs = 1.0;
                    vec3 c = rtrPath(p, float(i), sf, m.flags, HP, R, viewDist + h.t, segs);
                    sum += rtrFog(cb.ao.x > 0.5 ? c * ao : c, h.t);
                    segTotal += segs - 1.0;
                } else {
                    vec3 c = rtrShadeHit(sf, HP, -R, cb.params1.w > 0.5);
                    sum += rtrFog(cb.ao.x > 0.5 ? c * ao : c, h.t);
                }
                hits += 1.0;
                tSum += h.t;
            }
            if (hits > 0.0) {
                // Misses keep the raster environment: the traced share replaces only its rays.
                vec3 traced = sum / hits;
                float coverage = hits / float(spp);
                outR = vec4(traced, coverage);
                outA.x = tSum / hits;
                if (wSsr > 0.0) outR = vec4(mix(traced, ssr.rgb, wSsr), mix(coverage, 1.0, wSsr));
            } else if (ssrOn && ssr.a > 0.0) {
                // Every ray missed the TLAS but SSR found a surface: geometry that is drawn yet not
                // traced (terrain, skinned characters, particles) -- keep the screen-space result.
                outR = vec4(ssr.rgb, ssr.a);
                outA.x = -1.0;
            }
            // w: ray segments per sample (1 = one bounce; PRISMA reports the mean path length).
            outA.w = multi ? segTotal / float(spp) : 1.0;
        }
    }
    if (cb.pad1.w > 0.5) {   // debug instance colours: rtDebugInstanceColor(row) = hashColor(row + 1)
        uint hv = dbgRow + 1u;
        hv = hv * 747796405u + 2891336453u;
        hv = ((hv >> ((hv >> 28u) + 4u)) ^ hv) * 277803737u;
        hv = (hv >> 22u) ^ hv;
        vec3 dc = vec3(float(hv & 255u), float((hv >> 8u) & 255u), float((hv >> 16u) & 255u)) / 255.0 * 0.75 + 0.2;
        outR = dbgRow != 0xFFFFFFFFu ? vec4(dc, 1.0) : vec4(0.0);
    }
    imageStore(outReflection, ivec2(p), outR);
    imageStore(outAux, ivec2(p), outA);
}
)";
}

#endif

} // namespace aiverse::render::rtrefl
