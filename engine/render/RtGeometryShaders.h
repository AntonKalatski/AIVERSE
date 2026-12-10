#pragma once
namespace aiverse::render::rtrefl {
#if defined(__EMSCRIPTEN__)
inline constexpr char kRtGeometryGlsl[] = "";
#else
inline constexpr char kRtGeometryGlsl[]=R"RT(layout(set = 0, binding = 12, std430) readonly buffer RtMaterials { RtMaterial rtMaterials[]; };
layout(set = 0, binding = 13, std430) readonly buffer RtInstances { RtInstance rtInstances[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RtU32 { uint v[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RtF32 { float v[]; };

const uint RT_INST_MESH = 2u;
const float RT_PI = 3.14159265359;

struct RtVertexData { vec3 n; vec2 uv; vec4 t; vec4 c; };

uint rtrIndex(RtInstance inst, uint prim, uint k) {
    return RtU32(inst.indexAddress).v[inst.firstIndex + prim * 3u + k];
}
// Vertex attributes interpolated at barycentrics b (ModelVertex 60 B or MeshVertex 28 B).
RtVertexData rtrFetch(RtInstance inst, uint prim, vec2 bc) {
    vec3 w = vec3(1.0 - bc.x - bc.y, bc.x, bc.y);
    RtF32 vf = RtF32(inst.vertexAddress);
    RtU32 vu = RtU32(inst.vertexAddress);
    uint strideWords = inst.vertexStride / 4u;
    bool mesh = (inst.flags & RT_INST_MESH) != 0u;
    RtVertexData d;
    d.n = vec3(0.0); d.uv = vec2(0.0); d.t = vec4(0.0); d.c = vec4(0.0);
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (inst.baseVertex + rtrIndex(inst, prim, k)) * strideWords;
        d.n += w[k] * vec3(vf.v[base + 3u], vf.v[base + 4u], vf.v[base + 5u]);
        if (mesh) {
            d.c += w[k] * unpackUnorm4x8(vu.v[base + 6u]);
        } else {
            d.uv += w[k] * vec2(vf.v[base + 6u], vf.v[base + 7u]);
            d.t += w[k] * vec4(vf.v[base + 8u], vf.v[base + 9u], vf.v[base + 10u], vf.v[base + 11u]);
            d.c += w[k] * unpackUnorm4x8(vu.v[base + 12u]);
        }
    }
    if (dot(d.n, d.n) < 1e-12) d.n = vec3(0.0, 1.0, 0.0);
    if (dot(d.t.xyz, d.t.xyz) < 1e-12) d.t = vec4(1.0, 0.0, 0.0, 1.0);
    d.t.w = d.t.w < 0.0 ? -1.0 : 1.0;
    return d;
}
vec2 rtrUv(RtInstance inst, uint prim, vec2 bc) {
    if ((inst.flags & RT_INST_MESH) != 0u) return vec2(0.0);
    vec3 w = vec3(1.0 - bc.x - bc.y, bc.x, bc.y);
    RtF32 vf = RtF32(inst.vertexAddress);
    uint strideWords = inst.vertexStride / 4u;
    vec2 uv = vec2(0.0);
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (inst.baseVertex + rtrIndex(inst, prim, k)) * strideWords;
        uv += w[k] * vec2(vf.v[base + 6u], vf.v[base + 7u]);
    }
    return uv;
}

// Bounds of a hit record (rt/fixes-m3): the row must be inside the instance table (glass.w rows) and its record
// complete -- material inside the material table (ao.w), resolved vertex / index addresses, a vertex stride and the
// primitive inside its index range. A TLAS instance without such a record (rejected / not yet written / stale row)
// is ignored instead of read: on Apple M3 such reads faulted the GPU (museum hall 1).
bool rtrRecordOk(uint row, uint prim) {
    if (float(row) >= cb.glass.w) return false;
    RtInstance inst = rtInstances[row];
    return float(inst.materialIndex) < cb.ao.w && inst.vertexAddress != uvec2(0u) && inst.indexAddress != uvec2(0u) &&
           inst.vertexStride >= 28u && prim < inst.indexCount / 3u;
}
// Front face of a hit from the triangle's own winding, independent of the API's facing convention (Metal's
// intersector and instance winding options vs Vulkan's object-space rule and FLIP_FACING): engine front faces are
// counter-clockwise seen from outside, so the object-space face normal cross(p1 - p0, p2 - p0), taken to world
// space by the normal matrix (exact for mirrored transforms too), points out of the front side. `d` is the world
// ray direction. The same function in the MSL kernel.
bool rtrFrontFace(RtInstance inst, uint prim, vec3 d) {
    if (inst.materialIndex == 0xFFFFFFFFu || inst.vertexAddress == uvec2(0u)) return true;   // vacated row: no record
    RtF32 vf = RtF32(inst.vertexAddress);
    uint strideWords = inst.vertexStride / 4u;
    vec3 q[3];
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (inst.baseVertex + rtrIndex(inst, prim, k)) * strideWords;
        q[k] = vec3(vf.v[base], vf.v[base + 1u], vf.v[base + 2u]);
    }
    vec3 c = cross(q[1] - q[0], q[2] - q[0]);
    vec3 ng = vec3(dot(inst.normalRow[0].xyz, c), dot(inst.normalRow[1].xyz, c), dot(inst.normalRow[2].xyz, c));
    return dot(ng, d) <= 0.0;
}
)RT";
#endif
#if defined(__EMSCRIPTEN__)
inline constexpr char kRtGeometryMsl[] = "";
#else
inline constexpr char kRtGeometryMsl[]=R"RT(struct RtInstanceRef {
    float4 normalRow[3];
    float4 tint;
    const device float* vtx; const device uint* idx;
    uint materialIndex; uint mask; uint firstIndex; uint indexCount;
    uint baseVertex; uint vertexStride; uint flags; uint reserved;
};
constant uint RT_INST_MESH = 2u;
constant float RT_PI = 3.14159265359f;
struct RtVertexData { float3 n; float2 uv; float4 t; float4 c; };
#define RTR_SCENE RTR_TRACE, \
    constant LightU& lights, texture2d<float> lightTex, constant GiDynamicU& gi, texture2d<float> giTex, \
    constant U1& probes, texture2d<float> probeAtlas, const device uint4* lumaData
#define RTR_SCENE_ARGS RTR_TRACE_ARGS, lights, lightTex, gi, giTex, probes, probeAtlas, lumaData

static uint rtrIndex(const device RtInstanceRef& r, uint prim, uint k) {
    return r.idx[r.firstIndex + prim * 3u + k];
}
static RtVertexData rtrFetch(const device RtInstanceRef& r, uint prim, float2 bc) {
    float3 w = float3(1.0f - bc.x - bc.y, bc.x, bc.y);
    const device uint* vu = reinterpret_cast<const device uint*>(r.vtx);
    uint strideWords = r.vertexStride / 4u;
    bool mesh = (r.flags & RT_INST_MESH) != 0u;
    RtVertexData d;
    d.n = float3(0.0f); d.uv = float2(0.0f); d.t = float4(0.0f); d.c = float4(0.0f);
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (r.baseVertex + rtrIndex(r, prim, k)) * strideWords;
        d.n += w[k] * float3(r.vtx[base + 3u], r.vtx[base + 4u], r.vtx[base + 5u]);
        if (mesh) {
            d.c += w[k] * unpack_unorm4x8_to_float(vu[base + 6u]);
        } else {
            d.uv += w[k] * float2(r.vtx[base + 6u], r.vtx[base + 7u]);
            d.t += w[k] * float4(r.vtx[base + 8u], r.vtx[base + 9u], r.vtx[base + 10u], r.vtx[base + 11u]);
            d.c += w[k] * unpack_unorm4x8_to_float(vu[base + 12u]);
        }
    }
    if (dot(d.n, d.n) < 1e-12f) d.n = float3(0.0f, 1.0f, 0.0f);
    if (dot(d.t.xyz, d.t.xyz) < 1e-12f) d.t = float4(1.0f, 0.0f, 0.0f, 1.0f);
    d.t.w = d.t.w < 0.0f ? -1.0f : 1.0f;
    return d;
}
static float2 rtrUv(const device RtInstanceRef& r, uint prim, float2 bc) {
    if ((r.flags & RT_INST_MESH) != 0u) return float2(0.0f);
    float3 w = float3(1.0f - bc.x - bc.y, bc.x, bc.y);
    uint strideWords = r.vertexStride / 4u;
    float2 uv = float2(0.0f);
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (r.baseVertex + rtrIndex(r, prim, k)) * strideWords;
        uv += w[k] * float2(r.vtx[base + 6u], r.vtx[base + 7u]);
    }
    return uv;
}
static const device RtInstanceRef& rtrRef(const device RtInstance* instances, uint row) {
    return reinterpret_cast<const device RtInstanceRef*>(instances)[row];
}
// Bounds of a hit record (the GLSL rtrRecordOk): row inside the instance table, material inside the material
// table, resolved addresses, stride, primitive inside its index range. Records the kernel cannot read are not traced.
static bool rtrRecordOk(uint2 bounds, const device RtInstance* instances, uint row, uint prim) {
    if (row >= bounds.x) return false;
    const device RtInstanceRef& r = rtrRef(instances, row);
    return r.materialIndex < bounds.y && r.vtx != nullptr && r.idx != nullptr && r.vertexStride >= 28u &&
           prim < r.indexCount / 3u;
}
// Front face from the triangle's winding (the GLSL rtrFrontFace). is_*_triangle_front_facing() is not used: it
// depends on the intersector winding (default clockwise) combined with the instance option
// TriangleFrontFacingWindingCCW (gfx::metalInstanceOptions), and on Apple M3 it reported the outside of engine (CCW)
// triangles as back faces: hit normals flipped, sun-lit faces shaded as unlit, RT reflections darker than raster
// and SSR, unlit faces lit (rt/fixes-m3, docs/handoffs/rt-fixes-m3-2026-11-30.md).
static bool rtrFrontFace(const device RtInstanceRef& r, uint prim, float3 d) {
    if (r.materialIndex == 0xFFFFFFFFu || r.vtx == nullptr) return true;   // vacated row: no record
    uint strideWords = r.vertexStride / 4u;
    float3 q[3];
    for (uint k = 0u; k < 3u; ++k) {
        uint base = (r.baseVertex + rtrIndex(r, prim, k)) * strideWords;
        q[k] = float3(r.vtx[base], r.vtx[base + 1u], r.vtx[base + 2u]);
    }
    float3 c = cross(q[1] - q[0], q[2] - q[0]);
    float3 ng = float3(dot(r.normalRow[0].xyz, c), dot(r.normalRow[1].xyz, c), dot(r.normalRow[2].xyz, c));
    return dot(ng, d) <= 0.0f;
})RT";
#endif
}
