#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuWideBvhQuery.h"
#include "GpuRadixSort.h"
#include <cmath>
#include <limits>

namespace aiverse::spatial {

// Batched closest-hit rays against a plain wide BVH packet (buildGpuWideBvh
// or GpuMortonBvhBuilder output). One thread per ray walks every root with
// the packet's escape links (stackless). Hit = entry AABB slab entry time in
// [tMin,tMax]; ties keep the lowest original index. SPATIUM stage 42.
struct alignas(16) GpuRay {
    std::array<float,4> origin{}; // xyz, w = tMin
    std::array<float,4> dir{};    // xyz, w = tMax
};
struct alignas(8) GpuRayHit {
    uint32_t index=0xffffffffu; // original input index, ~0 = miss
    float t=0;
};
static_assert(sizeof(GpuRay)==32&&sizeof(GpuRayHit)==8);
struct alignas(16) GpuRayParams {
    std::array<uint32_t,4> info{}; // rays, entries, nodes (incl. directory), roots
};
// Slab entry time of a ray against a box; false if missed or invalid. Axes
// with a zero direction component require the origin inside the slab.
inline bool gpuRaySlab(const GpuRay& r,const GpuBounds& b,float tMax,float& t){
    float near=r.origin[3],far=tMax;
    for(int a=0;a<3;++a){
        if(!(b.lo[a]<=b.hi[a]))return false;
        if(r.dir[a]==0){if(r.origin[a]<b.lo[a]||r.origin[a]>b.hi[a])return false;continue;}
        float t1=(b.lo[a]-r.origin[a])/r.dir[a],t2=(b.hi[a]-r.origin[a])/r.dir[a];
        near=std::max(near,std::min(t1,t2));far=std::min(far,std::max(t1,t2));
    }
    if(!(near<=far))return false;
    t=near;return true;
}
// Brute-force CPU reference over the original boxes.
inline std::vector<GpuRayHit> gpuRayReference(std::span<const GpuBounds> boxes,std::span<const GpuRay> rays){
    std::vector<GpuRayHit> out(rays.size());
    for(size_t i=0;i<rays.size();++i){
        auto& h=out[i];
        for(uint32_t j=0;j<boxes.size();++j){
            float t;
            const float limit=h.index==0xffffffffu?rays[i].dir[3]:h.t;
            if(gpuRaySlab(rays[i],boxes[j],limit,t)&&(h.index==0xffffffffu||t<h.t||(t==h.t&&j<h.index)))h={j,t};
        }
    }
    return out;
}

namespace gpu_ray_detail {
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Ray r=rays[i];
    uint best=0xffffffffu;
    float bestT=r.dir.w;
    for(uint root=0u;root<p.info.w;++root){
        WNode top=nodes[root];
        uint at=top.info.x,end=top.info.z;
        if(at<p.info.w||at>=end||end>p.info.z)continue;
        for(uint step=0u;step<127u&&at<end;++step){
            WNode n=nodes[at];
            float t;
            if(n.info.w==0u&&!slab(r,n.bounds,bestT,t)){at=n.info.z;continue;}
            if(n.info.y==0u){++at;continue;}
            for(uint j=0u;j<n.info.y;++j){
                uint e=n.info.x+j;
                if(e>=p.info.y)break;
                Entry en=entries[e];
                if(slab(r,en.bounds,bestT,t)&&(best==0xffffffffu||t<bestT||(t==bestT&&en.info.x<best))){best=en.info.x;bestT=t;}
            }
            at=n.info.z;
        }
    }
    hits[i]=uvec2(best,best==0xffffffffu?0u:floatBitsToUint(bestT));
)S";
inline constexpr char kSlab[]=R"S(
bool slab(Ray r,Box b,float tMax,thread_t float& t){
    float near=r.origin.w,far=tMax;
    for(int a=0;a<3;++a){
        if(!(b.lo[a]<=b.hi[a]))return false;
        if(r.dir[a]==0.0){if(r.origin[a]<b.lo[a]||r.origin[a]>b.hi[a])return false;continue;}
        float t1=(b.lo[a]-r.origin[a])/r.dir[a],t2=(b.hi[a]-r.origin[a])/r.dir[a];
        near=max(near,min(t1,t2));far=min(far,max(t1,t2));
    }
    if(!(near<=far))return false;
    t=near;return true;
}
)S";
inline std::string source(bool metal){
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec2 uint2
#define uvec4 uint4
#define vec4 float4
#define floatBitsToUint as_type<uint>
#define thread_t thread
struct Box { float4 lo,hi; };
struct WNode { Box bounds; uint4 info; };
struct Entry { Box bounds; uint4 info; };
struct Ray { float4 origin,dir; };
struct Params { uint4 info; };
)S");
        s+=kSlab;
        s+="kernel void cs_main(device const WNode* nodes [[buffer(0)]],device const Entry* entries [[buffer(1)]],device const Ray* rays [[buffer(2)]],device uint2* hits [[buffer(3)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
#define thread_t
struct Box { vec4 lo,hi; };
struct WNode { Box bounds; uvec4 info; };
struct Entry { Box bounds; uvec4 info; };
struct Ray { vec4 origin,dir; };
struct Params { uvec4 info; };
layout(std140,binding=8) uniform RayUniforms { Params p; };
layout(std430,binding=0) readonly buffer N{WNode nodes[];};
layout(std430,binding=1) readonly buffer E{Entry entries[];};
layout(std430,binding=2) readonly buffer R{Ray rays[];};
layout(std430,binding=3) writeonly buffer H{uvec2 hits[];};
)S";
        // GLSL has no `thread` qualifier; out parameter instead.
        std::string slab=kSlab;
        slab=gpu_radix_detail::replaceAll(slab,"thread_t float& t","out float t");
        s+=slab;
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=kBody;
    s+="}\n";
    return s;
}
} // namespace gpu_ray_detail

class GpuRayQuery {
    gfx::ComputeHandle kernel_{};
    gfx::Device* owner_=nullptr;
public:
    GpuRayQuery()=default;
    GpuRayQuery(const GpuRayQuery&)=delete;
    GpuRayQuery& operator=(const GpuRayQuery&)=delete;
    static bool supported(const gfx::Device& d){
        return GpuFlatQuery::supported(d)&&(d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(4,0));
    }
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernel_.valid())return true;
        owner_=&d;
        const auto m=gpu_ray_detail::source(true),g=gpu_ray_detail::source(false);
        kernel_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU ray BVH",15u);
        if(!kernel_.valid()){shutdown(d);return false;}
        return true;
    }
    // nodes/entries: plain wide BVH packet; rays: GpuRay; hits: GpuRayHit.
    bool dispatch(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle entries,gfx::BufferHandle rays,
                  gfx::BufferHandle hits,const GpuRayParams& p){
        if(owner_!=&d||!kernel_.valid()||!d.frameSerial()||!p.info[0]||p.info[0]>kMaxGpuQueryEntries||
           !p.info[1]||!p.info[3]||p.info[2]<2*p.info[3])return false;
        const gfx::BufferHandle h[]={nodes,entries,rays,hits};
        for(size_t i=0;i<4;++i)for(size_t j=0;j<i;++j)if(h[i]==h[j])return false;
        if(!gpu_query_detail::bufferFits(d,nodes,size_t(p.info[2])*sizeof(GpuWideNode))||
           !gpu_query_detail::bufferFits(d,entries,size_t(p.info[1])*sizeof(GpuGridEntry))||
           !gpu_query_detail::bufferFits(d,rays,size_t(p.info[0])*sizeof(GpuRay))||
           !gpu_query_detail::bufferFits(d,hits,size_t(p.info[0])*sizeof(GpuRayHit)))return false;
        if(!d.beginCompute(kernel_))return false;
        for(uint32_t i=0;i<4;++i)d.setComputeBuffer(i,h[i]);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(p.info[0]);d.endCompute();return ok;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        if(kernel_.valid())d.destroyCompute(kernel_);
        kernel_={};owner_=nullptr;
    }
};

} // namespace aiverse::spatial
