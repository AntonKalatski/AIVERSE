// Modeling library: GPU twin of the bevel ring vertices of 3D text and logos (Outline.h outlineRingVertex), one kernel
// body for Vulkan / GLES 3.1 / Metal. One thread per (profile ring, contour vertex): position = point (1 - t) + target t at
// the ring's z, incoming / outgoing profile normals (averaged for smooth corners).
// Check: Tolerance (authoring geometry, not simulation state): |gpu - cpu| <= 1e-6 + 1e-6 |p| per position coordinate
// and 1e-5 per normal component (float contraction differs). Fixture: tests/render/compute_gpu_modeling_image_fixture.h.
// Catalog: modeling.outline_extrude.
#pragma once
#include "Outline.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <vector>

namespace aiverse::modeling {

struct alignas(16) GpuOutlineParams {
    std::array<uint32_t, 4> info{};   // vertex count, ring count, total threads, 0
};

namespace gpu_outline_detail {
inline constexpr char kRings[] = R"S(
    uint n=p.info.x;
    if(i>=p.info.z)return;
    uint k=i/n;uint v=i-k*n;
    vec4 pm=verts[v*2u];vec4 nn=verts[v*2u+1u];
    vec4 r=rings[k];
    vec2 ni=vec2(nn.x,nn.y);vec2 no=vec2(nn.z,nn.w);
    if(smoothFlags[v]!=0u){
        float sx=ni.x+no.x;float sy=ni.y+no.y;
        float len=sqrt(sx*sx+sy*sy);
        float inv=len>1e-12?1.0/len:0.0;
        ni=vec2(sx*inv,sy*inv);no=ni;
    }
    float keep=1.0-r.x;
    positions[i]=vec4(pm.x*keep+pm.z*r.x,pm.y*keep+pm.w*r.x,r.y,0.0);
    normalsIn[i]=vec4(ni.x*r.z,ni.y*r.z,r.w,0.0);
    normalsOut[i]=vec4(no.x*r.z,no.y*r.z,r.w,0.0);
)S";
inline std::string rings(bool metal) {
    return spatial::gpuKernelSource(metal,
                                    {{"vec4", "verts"}, {"uint", "smoothFlags"}, {"vec4", "rings"}, {"vec4", "positions", false},
                                     {"vec4", "normalsIn", false}, {"vec4", "normalsOut", false}},
                                    "uvec4 info;", "", kRings);
}
} // namespace gpu_outline_detail

// Buffer layouts: verts 2 x vec4 per contour vertex (point.xy, target.xy; normalIn.xy, normalOut.xy), smooth one uint per
// vertex, rings one vec4 (inset, z, a, b) per ring; outputs one vec4 per (ring, vertex), ring-major.
inline std::vector<std::array<float, 4>> gpuOutlinePackVertices(const std::vector<OutlineVertex>& v) {
    std::vector<std::array<float, 4>> out(v.size() * 2);
    for (size_t i = 0; i < v.size(); ++i) {
        out[i * 2] = {v[i].point.x, v[i].point.y, v[i].target.x, v[i].target.y};
        out[i * 2 + 1] = {v[i].normalIn.x, v[i].normalIn.y, v[i].normalOut.x, v[i].normalOut.y};
    }
    return out;
}
inline std::vector<uint32_t> gpuOutlinePackSmooth(const std::vector<OutlineVertex>& v) {
    std::vector<uint32_t> out(v.size());
    for (size_t i = 0; i < v.size(); ++i) out[i] = v[i].smooth;
    return out;
}
inline std::vector<std::array<float, 4>> gpuOutlinePackRings(const std::vector<OutlineRing>& r) {
    std::vector<std::array<float, 4>> out(r.size());
    for (size_t i = 0; i < r.size(); ++i) out[i] = {r[i].inset, r[i].z, r[i].a, r[i].b};
    return out;
}

class GpuOutline {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 6); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_outline_detail::rings(true), gpu_outline_detail::rings(false), 6}}, "GPU modeling outline rings");
    }
    bool rings(gfx::Device& d, gfx::BufferHandle verts, gfx::BufferHandle smooth, gfx::BufferHandle ringTable, gfx::BufferHandle positions,
               gfx::BufferHandle normalsIn, gfx::BufferHandle normalsOut, uint32_t vertexCount, uint32_t ringCount) {
        const uint64_t total = uint64_t(vertexCount) * ringCount;
        if (!set_.ready(d) || !d.frameSerial() || !vertexCount || !ringCount || total > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({verts, smooth, ringTable, positions, normalsIn, normalsOut}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, verts, size_t(vertexCount) * 32) || !bufferFits(d, smooth, size_t(vertexCount) * 4) ||
            !bufferFits(d, ringTable, size_t(ringCount) * 16) || !bufferFits(d, positions, size_t(total) * 16) ||
            !bufferFits(d, normalsIn, size_t(total) * 16) || !bufferFits(d, normalsOut, size_t(total) * 16))
            return false;
        GpuOutlineParams p;
        p.info = {vertexCount, ringCount, uint32_t(total), 0};
        return set_.encode(d, 0, {verts, smooth, ringTable, positions, normalsIn, normalsOut}, &p, sizeof p, uint32_t(total));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
