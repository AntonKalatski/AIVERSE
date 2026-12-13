// Modeling library: GPU twin of the sculpt dab (Sculpt.h sculptDab), Vulkan / GLES 3.1 / Metal from one body.
// One dispatch per dab, ping-pong between two vertex buffers (float4: xyz position, w mask); smooth reads neighbours
// in the CPU's CSR order (MeshTopology offsets / neighbors), so results differ only by float contraction.
// Check: Tolerance (authoring geometry, not simulation state): |gpu - cpu| <= 1e-5 + 1e-5 |p| per coordinate and mask
// after a whole stroke set (fixture tests/render/compute_gpu_sculpt_fixture.h).
#pragma once
#include "Sculpt.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::modeling {

struct alignas(16) GpuSculptParams {
    std::array<uint32_t, 4> info{};      // vertex count, brush, clip, 0
    std::array<float, 4> center{};       // xyz, radius
    std::array<float, 4> normal{};       // xyz, strength
    std::array<float, 4> extra{};        // sign
};

namespace gpu_sculpt_detail {
inline constexpr char kBody[] = R"S(
    uint n=p.info.x;
    if(i>=n)return;
    vec4 v=pin[i];
    pout[i]=v;
    uint brush=p.info.y;
    if(brush==4u){pout[i]=vec4(v.x,v.y,v.z,1.0-v.w);return;}
    if(brush==5u){pout[i]=vec4(v.x,v.y,v.z,0.0);return;}
    uint clip=p.info.z;
    bool keep=true;
    for(uint k=0u;k<3u;++k){
        uint c=(clip>>(2u*k))&3u;
        float pk=k==0u?v.x:(k==1u?v.y:v.z);
        if((c==1u&&!(pk>=0.0))||(c==2u&&!(pk<0.0)))keep=false;
    }
    if(!keep)return;
    float r=p.center.w;float r2=r*r;
    float dx=v.x-p.center.x;float dy=v.y-p.center.y;float dz=v.z-p.center.z;
    float dd=dx*dx+dy*dy+dz*dz;
    if(!(dd<r2))return;
    float q=1.0-dd/r2;
    float f=p.normal.w*q*q;
    float sgn=p.extra.x;
    if(brush==3u){pout[i]=vec4(v.x,v.y,v.z,clamp(v.w+sgn*f,0.0,1.0));return;}
    float w=f*(1.0-v.w);
    if(brush==0u){
        float m=sgn*w*r*0.1;
        pout[i]=vec4(v.x+p.normal.x*m,v.y+p.normal.y*m,v.z+p.normal.z*m,v.w);
    }else if(brush==2u){
        float h=(dx*p.normal.x+dy*p.normal.y+dz*p.normal.z)*w;
        pout[i]=vec4(v.x-p.normal.x*h,v.y-p.normal.y*h,v.z-p.normal.z*h,v.w);
    }else{
        uint b=offsets[i];uint e=offsets[i+1u];
        if(b==e)return;
        float sx=0.0;float sy=0.0;float sz=0.0;
        for(uint k=b;k<e;++k){vec4 o=pin[neighbors[k]];sx=sx+o.x;sy=sy+o.y;sz=sz+o.z;}
        float inv=1.0/float(e-b);
        pout[i]=vec4(v.x+w*(sx*inv-v.x),v.y+w*(sy*inv-v.y),v.z+w*(sz*inv-v.z),v.w);
    }
)S";
inline constexpr char kParams[] = "uvec4 info; vec4 center; vec4 normal; vec4 extra;";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "pin"}, {"uint", "offsets"}, {"uint", "neighbors"}, {"vec4", "pout", false}}, kParams, "", kBody);
}
} // namespace gpu_sculpt_detail

inline GpuSculptParams gpuSculptParams(const SculptDab& d, uint32_t count) {
    GpuSculptParams p;
    p.info = {count, uint32_t(d.brush), d.clip, 0};
    p.center = {d.center.x, d.center.y, d.center.z, d.radius};
    p.normal = {d.normal.x, d.normal.y, d.normal.z, d.strength};
    p.extra = {d.sign, 0, 0, 0};
    return p;
}
inline std::vector<std::array<float, 4>> gpuSculptPack(const std::vector<render::float4>& s) {
    std::vector<std::array<float, 4>> out(s.size());
    for (size_t i = 0; i < s.size(); ++i) out[i] = {s[i].x, s[i].y, s[i].z, s[i].w};
    return out;
}

class GpuSculpt {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_sculpt_detail::source(true), gpu_sculpt_detail::source(false), 4}}, "GPU modeling sculpt");
    }
    // One sculptDab: in -> out (vec4 per welded vertex), topology as MeshTopology offsets (count + 1) / neighbors.
    bool dab(gfx::Device& d, gfx::BufferHandle in, gfx::BufferHandle offsets, gfx::BufferHandle neighbors, gfx::BufferHandle out,
             uint32_t count, const SculptDab& dab) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({in, offsets, neighbors, out}) || !(dab.radius > 0) || uint32_t(dab.brush) > 5u)
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, in, size_t(count) * 16) || !bufferFits(d, out, size_t(count) * 16) || !bufferFits(d, offsets, size_t(count + 1) * 4))
            return false;
        const auto p = gpuSculptParams(dab, count);
        return set_.encode(d, 0, {in, offsets, neighbors, out}, &p, sizeof p, count);
    }
    // All dabs ping-pong between a and b; returns the buffer holding the result (a for an even dab count), or an
    // invalid handle on failure.
    gfx::BufferHandle apply(gfx::Device& d, gfx::BufferHandle a, gfx::BufferHandle b, gfx::BufferHandle offsets, gfx::BufferHandle neighbors,
                            uint32_t count, const std::vector<SculptDab>& dabs) {
        for (const auto& x : dabs) {
            if (!dab(d, a, offsets, neighbors, b, count, x)) return {};
            std::swap(a, b);
        }
        return a;
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
