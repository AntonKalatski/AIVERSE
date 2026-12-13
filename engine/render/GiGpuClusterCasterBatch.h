// Borrowed GPU cluster selection batch; no mesh or GPU buffer ownership.
// The selector adapter certifies exact current source/selection lifetime.
// The BVH producer owns the fixed scan/expand pipelines, never arbitrary host code.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GiGpuCasterRefitTopology.h"
#include "GiGpuCasterStatus.h"
#include "../gfx/Gfx.h"
#include <array>
#include <functional>
#include <utility>

namespace aiverse::render {
namespace strata { class GpuCasterFrontier; }
inline constexpr uint32_t kGiGpuClusterCasterMaxClusters=2048;
inline constexpr size_t kGiGpuClusterCasterMaxBatches=64;
inline bool giGpuClusterCasterBackendSupported(const gfx::Device& dev){
    const auto b=dev.info().backend;
    return b==gfx::Backend::Metal||(b==gfx::Backend::Vulkan&&dev.supportsBufferPushConstantCompute(6)&&dev.supportsStorageBufferCopy());
}
struct alignas(16) GiGpuClusterCasterUniforms {
    mat4 world{};
    std::array<uint32_t,4> range{}; // cluster cap, destination, reserve, instance
    std::array<uint32_t,4> identity{}; // primitive, material, node base, node count
    std::array<uint32_t,4> indices{}; // absolute first index, count, base vertex, local first vertex
    std::array<uint32_t,4> vertices{}; // local vertex count, reserved
};
static_assert(sizeof(GiGpuClusterCasterUniforms)==128);

inline bool giGpuClusterCasterBufferFits(const gfx::Device& dev,gfx::BufferHandle h,uint64_t bytes){
    gfx::BufferInfo info{};
    return h.valid()&&bytes&&dev.bufferInfo(h,info)&&bytes<=info.logicalBytes;
}

class GiGpuClusterCasterBatch {
public:
    bool valid()const noexcept{
        return stamp_.valid()&&bool(ownerCurrent_)&&pool_.valid()&&metadata_.valid()&&
               ranges_.valid()&&counters_.valid()&&offsets_.valid()&&
               uniforms_.range[0]&&uniforms_.range[0]<=kGiGpuClusterCasterMaxClusters&&
               uniforms_.range[2]&&uniforms_.range[2]<=GiGpuBvh::kMaxPagedTriangles;
    }
    uint32_t reservedTriangles()const noexcept{return uniforms_.range[2];}
    gfx::BufferHandle scratch()const noexcept{return offsets_;}
    std::array<gfx::BufferHandle,5> sourceBuffers()const noexcept{return {pool_,metadata_,ranges_,counters_,offsets_};}
    bool uses(gfx::BufferHandle h)const noexcept{
        return h==pool_||h==metadata_||h==ranges_||h==counters_||h==offsets_;
    }
    bool aliasesSelection(const GiGpuClusterCasterBatch& b)const noexcept{
        return b.uses(offsets_)||uses(b.offsets_)||ranges_==b.ranges_||counters_==b.counters_;
    }
    bool current(const gfx::Device& dev,uint64_t sceneToken,uint64_t revision)const{
        if(!valid()||!giGpuClusterCasterBackendSupported(dev)||!dev.gpuHealthy()||
           !stamp_.matches(dev.frameSerial(),dev.gpuSubmissionFence(),sceneToken,revision)||
           !ownerCurrent_(dev,sceneToken,revision))return false;
        const std::array<gfx::BufferHandle,5> handles{pool_,metadata_,ranges_,counters_,offsets_};
        for(size_t i=0;i<handles.size();++i)
            for(size_t j=0;j<i;++j)if(handles[i]==handles[j])return false;
        const auto cap=uniforms_.range[0];
        const uint64_t indexEnd=uint64_t(uniforms_.indices[0])+uniforms_.indices[1];
        const uint64_t vertexEnd=uint64_t(uniforms_.indices[2])+uniforms_.indices[3]+uniforms_.vertices[0];
        return uniforms_.range[3]&&uniforms_.identity[3]&&uniforms_.indices[1]&&
               uniforms_.vertices[0]&&indexEnd<=UINT32_MAX&&vertexEnd<=UINT32_MAX/15u&&
               giGpuClusterCasterBufferFits(dev,pool_,indexEnd*sizeof(uint32_t))&&
               giGpuClusterCasterBufferFits(dev,pool_,vertexEnd*60u)&&
               giGpuClusterCasterBufferFits(dev,ranges_,uint64_t(cap)*32u)&&
               giGpuClusterCasterBufferFits(dev,counters_,16u)&&
               giGpuClusterCasterBufferFits(dev,offsets_,(uint64_t(cap)+1)*sizeof(uint32_t));
    }
    // The destination is an inactive, fence-owned part of the one combined
    // BVH. Status is initialized once by the caller before all expansions.
    bool encodeGpu(gfx::Device& dev,gfx::ComputeHandle scan,gfx::ComputeHandle expand,
        uint64_t sceneToken,uint64_t revision,gfx::BufferHandle triangles,gfx::BufferHandle status,
        uint32_t firstTriangle,uint32_t totalTriangles)const;
    bool encodeMetal(gfx::Device& dev,gfx::ComputeHandle scan,gfx::ComputeHandle expand,
        uint64_t sceneToken,uint64_t revision,gfx::BufferHandle triangles,gfx::BufferHandle status,
        uint32_t firstTriangle,uint32_t totalTriangles)const{
        return dev.info().backend==gfx::Backend::Metal&&encodeGpu(dev,scan,expand,sceneToken,revision,
                                                                  triangles,status,firstTriangle,totalTriangles);
    }
private:
    // Only the existing complete-frontier adapter can mint a batch.
    // Copying it retains the immutable selection description, not its owners.
    friend class strata::GpuCasterFrontier;
    GiGpuCasterFrameStamp stamp_{};
    GiGpuClusterCasterUniforms uniforms_{};
    gfx::BufferHandle pool_{},metadata_{},ranges_{},counters_{},offsets_{};
    std::function<bool(const gfx::Device&,uint64_t,uint64_t)> ownerCurrent_;
};

// 32-byte selected cluster records and 16-byte counter ABI are shared with
// the selector. No CPU readback or alternative frontier selection.
inline constexpr const char* kGiGpuClusterCasterScanMsl=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Selected { uint token,first,count,material,node,primitive,local,reserved; };
struct Params { float4x4 world; uint4 range,identity,indices,vertices; };
kernel void cs_main(device const Selected* selected [[buffer(0)]],
    device const uint* counters [[buffer(1)]],device uint* offsets [[buffer(2)]],
    device atomic_uint* status [[buffer(3)]],constant Params& p [[buffer(8)]],
    uint id [[thread_position_in_grid]]){
    if(id!=0u)return;
    offsets[0]=0u;
    uint count=counters[0],sum=0u;
    if(counters[1]!=0u||counters[3]!=0u||count==0u||count>p.range.x){
        atomic_fetch_or_explicit(status,1u,memory_order_relaxed);return;
    }
    for(uint i=0u;i<count;++i){
        Selected s=selected[i];
        if(s.token!=p.range.w||s.primitive!=p.identity.x||s.material!=p.identity.y||
           s.node<p.identity.z||s.node-p.identity.z>=p.identity.w||
           s.reserved!=0u||s.count==0u||s.count%3u!=0u||
           s.local>=p.indices.y||s.count>p.indices.y-s.local||
           s.first!=p.indices.x+s.local||s.count/3u>p.range.z-sum){
            atomic_fetch_or_explicit(status,1u,memory_order_relaxed);return;
        }
        sum+=s.count/3u;offsets[i+1u]=sum;
    }
}
)MSL");
inline constexpr const char* kGiGpuClusterCasterExpandMsl=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Selected { uint token,first,count,material,node,primitive,local,reserved; };
struct Tri { float4 a,b,c,albedo; };
struct Params { float4x4 world; uint4 range,identity,indices,vertices; };
kernel void cs_main(device Tri* tris [[buffer(0)]],device const uint* pool [[buffer(1)]],
    device const Selected* selected [[buffer(2)]],device const uint* counters [[buffer(3)]],
    device const uint* offsets [[buffer(4)]],device atomic_uint* status [[buffer(5)]],
    constant Params& p [[buffer(8)]],uint id [[thread_position_in_grid]]){
    if(id>=p.range.z)return;
    Tri t;t.a=t.b=t.c=t.albedo=float4(0.f);
    // Every reserved slot gets initialized even if scan failed. Degenerate
    // padding never intersects a ray; the caller must still gate refit/rays
    // on the shared exact complete/error status. No invented casters.
    if(atomic_load_explicit(status,memory_order_relaxed)==0u){
        uint count=counters[0];
        if(count>0u&&count<=p.range.x&&id<offsets[count]){
            uint lo=0u,hi=count;
            while(lo+1u<hi){uint mid=lo+(hi-lo)/2u;if(offsets[mid]<=id)lo=mid;else hi=mid;}
            Selected s=selected[lo];
            uint first=s.first+(id-offsets[lo])*3u;
            float4 v[3];bool good=true;
            for(uint k=0u;k<3u;++k){
                uint index=pool[first+k];
                if(index<p.indices.w||index-p.indices.w>=p.vertices.x){good=false;break;}
                uint at=(p.indices.z+index)*15u;
                float4 w=p.world*float4(as_type<float>(pool[at]),as_type<float>(pool[at+1u]),
                                      as_type<float>(pool[at+2u]),1.f);
                if(!all(isfinite(w))||any(abs(w.xyz)>float3(50000000.f))){good=false;break;}
                v[k]=float4(w.xyz,0.f);
            }
            if(good){t.a=v[0];t.b=v[1];t.c=v[2];}
            else atomic_fetch_or_explicit(status,1u,memory_order_relaxed);
        }
    }
    tris[p.range.y+id]=t;
}
)MSL");

inline bool GiGpuClusterCasterBatch::encodeGpu(gfx::Device& dev,gfx::ComputeHandle scan,
        gfx::ComputeHandle expand,uint64_t sceneToken,uint64_t revision,
        gfx::BufferHandle triangles,gfx::BufferHandle status,uint32_t firstTriangle,
        uint32_t totalTriangles)const{
    if(!current(dev,sceneToken,revision)||!dev.canUpdateSharedBuffers()||
       !scan.valid()||!expand.valid()||scan==expand||triangles==status||
       uses(triangles)||uses(status)||!totalTriangles||totalTriangles>GiGpuBvh::kMaxPagedTriangles||
       firstTriangle>totalTriangles||reservedTriangles()>totalTriangles-firstTriangle||
       !giGpuClusterCasterBufferFits(dev,triangles,uint64_t(totalTriangles)*sizeof(GiGpuBvhTri))||
       !giGpuClusterCasterBufferFits(dev,status,sizeof(uint32_t)))return false;
    auto u=uniforms_;u.range[1]=firstTriangle;
    if(!dev.beginCompute(scan))return false;
    dev.setComputeBuffer(0,ranges_);dev.setComputeBuffer(1,counters_);
    dev.setComputeBuffer(2,offsets_);dev.setComputeBuffer(3,status);
    dev.setComputeUniforms(&u,sizeof(u));
    const bool scanned=dev.dispatchChecked(1);dev.endCompute();
    if(!scanned||!dev.gpuHealthy())return false;
    if(!dev.beginCompute(expand))return false;
    dev.setComputeBuffer(0,triangles);dev.setComputeBuffer(1,pool_);
    dev.setComputeBuffer(2,ranges_);dev.setComputeBuffer(3,counters_);
    dev.setComputeBuffer(4,offsets_);dev.setComputeBuffer(5,status);
    dev.setComputeUniforms(&u,sizeof(u));
    const bool encoded=dev.dispatchChecked(u.range[2]);dev.endCompute();
    return encoded&&dev.gpuHealthy();
}
} // namespace aiverse::render
