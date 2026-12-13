#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuGridTypes.h"
#include "GpuQuery.h"

namespace aiverse::spatial {
namespace gpu_grid_detail {

inline constexpr char kBlockPredicate[]=R"S(
struct GridBlock { Bounds bounds; uvec4 info; };
struct GridEntry { Bounds bounds; uvec4 info; };
bool blockVisible(GridBlock b, Params p) {
    if(b.info.z!=0u || !validBounds(b.bounds))return true;
    if(p.info.y==0u)return queryVisible(b.bounds,p);
    for(uint i=0u;i<p.info.z;++i) {
        vec4 n=p.planes[i];
        vec4 lo=b.bounds.lo,hi=b.bounds.hi;
        float x=n.x*(n.x>=0.0f?hi.x:lo.x);
        float y=n.y*(n.y>=0.0f?hi.y:lo.y);
        float z=n.z*(n.z>=0.0f?hi.z:lo.z);
        float mx=abs(n.x)*max(abs(lo.x),abs(hi.x));
        float my=abs(n.y)*max(abs(lo.y),abs(hi.y));
        float mz=abs(n.z)*max(abs(lo.z),abs(hi.z));
        float margin=(mx+my+mz+abs(n.w))*8e-6f+4e-6f;
        if(((x+y)+z)+n.w < -margin)return false;
    }
    return true;
}
bool validRange(GridBlock b, uint count) {
    return b.info.y>0u && b.info.y<=64u && b.info.x<=count &&
           b.info.y<=count-b.info.x && b.info.z<=1u;
}
)S";

inline std::string metalSource() {
    return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
#define floatBitsToUint as_type<uint>
struct Bounds { float4 lo,hi; };
struct Params { float4 lo,hi; float4 planes[6]; uint4 info; };
)S"))+gpu_query_detail::kPredicate+kBlockPredicate+AIVERSE_MSL_SOURCE(R"S(
struct GridParams { Params query; uint4 grid; };
// One threadgroup per block, one thread per entry (coalesced 48-byte rows),
// 2-D threadgroup grid so the block count is not limited to 65535.
kernel void cs_main(device const GridBlock* blocks [[buffer(0)]],
                    device const GridEntry* entries [[buffer(1)]],
                    device uint* indices [[buffer(2)]],
                    device atomic_uint* counters [[buffer(3)]],
                    constant GridParams& args [[buffer(8)]],
                    uint2 group [[threadgroup_position_in_grid]],
                    uint2 groups [[threadgroups_per_grid]],
                    uint li [[thread_index_in_threadgroup]]) {
    threadgroup uint visible;
    threadgroup atomic_uint localCount;
    threadgroup uint localBase;
    const Params p=args.query;
    const uint block=group.y*groups.x+group.x;
    const bool liveBlock=block<args.grid.x;
    if(li==0u){
        visible=0u;
        atomic_store_explicit(&localCount,0u,memory_order_relaxed);
        if(liveBlock){
            const GridBlock b=blocks[block];
            if(!validRange(b,p.info.x))
                atomic_fetch_or_explicit(counters+2,1u,memory_order_relaxed);
            else if(blockVisible(b,p)){
                visible=1u;
                atomic_fetch_add_explicit(counters+3,b.info.y,memory_order_relaxed);
            }
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    bool emit=false;uint index=0u;
    if(liveBlock&&visible!=0u){
        const GridBlock b=blocks[block];
        if(li<b.info.y){
            const GridEntry e=entries[b.info.x+li];
            if(e.info.x>=p.info.x)
                atomic_fetch_or_explicit(counters+2,1u,memory_order_relaxed);
            else{
                index=e.info.x;
                if(!validBounds(e.bounds)){
                    atomic_fetch_add_explicit(counters+1,1u,memory_order_relaxed);emit=true;
                }else emit=queryVisible(e.bounds,p);
            }
        }
    }
    uint slot=0u;
    if(emit)slot=atomic_fetch_add_explicit(&localCount,1u,memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if(li==0u){
        const uint n=atomic_load_explicit(&localCount,memory_order_relaxed);
        localBase=n?atomic_fetch_add_explicit(counters,n,memory_order_relaxed):0u;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if(emit){
        if(localBase+slot<p.info.x)indices[localBase+slot]=index;
        else atomic_fetch_or_explicit(counters+2,1u,memory_order_relaxed);
    }
}
)S");
}

inline std::string glslSource() {
    return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Bounds { vec4 lo,hi; };
struct Params { vec4 lo,hi; vec4 planes[6]; uvec4 info; };
)S")+gpu_query_detail::kPredicate+kBlockPredicate+R"S(
layout(std430,binding=0) readonly buffer Blocks { GridBlock blocks[]; };
layout(std430,binding=1) readonly buffer Entries { GridEntry entries[]; };
layout(std430,binding=2) writeonly buffer Indices { uint indices[]; };
layout(std430,binding=3) buffer Counters { uint counters[]; };
layout(std140,binding=8) uniform GridParams { Params p; uvec4 grid; };
shared uint visible;
shared uint localCount;
shared uint localBase;
// One workgroup per block, one invocation per entry (coalesced rows); the
// 2-D workgroup grid lifts the 65535 block limit. No early returns: every
// invocation reaches every barrier.
void main() {
    uint block=gl_WorkGroupID.y*gl_NumWorkGroups.x+gl_WorkGroupID.x;
    uint li=gl_LocalInvocationID.x;
    bool liveBlock=block<grid.x;
    if(li==0u){
        visible=0u;localCount=0u;
        if(liveBlock){
            GridBlock b=blocks[block];
            if(!validRange(b,p.info.x))atomicOr(counters[2],1u);
            else if(blockVisible(b,p)){visible=1u;atomicAdd(counters[3],b.info.y);}
        }
    }
    memoryBarrierShared();barrier();
    bool emit=false;uint index=0u;
    if(liveBlock&&visible!=0u){
        GridBlock b=blocks[block];
        if(li<b.info.y){
            GridEntry e=entries[b.info.x+li];
            if(e.info.x>=p.info.x)atomicOr(counters[2],1u);
            else{
                index=e.info.x;
                if(!validBounds(e.bounds)){atomicAdd(counters[1],1u);emit=true;}
                else emit=queryVisible(e.bounds,p);
            }
        }
    }
    uint slot=0u;
    if(emit)slot=atomicAdd(localCount,1u);
    memoryBarrierShared();barrier();
    if(li==0u)localBase=localCount>0u?atomicAdd(counters[0],localCount):0u;
    memoryBarrierShared();barrier();
    if(emit){
        if(localBase+slot<p.info.x)indices[localBase+slot]=index;
        else atomicOr(counters[2],1u);
    }
}
)S";
}
} // namespace gpu_grid_detail

// All GPU buffers are caller-owned, immutable packet buffers must originate
// from buildGpuGrid for the same snapshot. The range checks detect obvious
// malformed packets but cannot prove a partition or conservative cell union.
// Counters: produced, invalidBounds, invalidPacket, testedEntries.
// If invalidPacket != 0 the result must not be used; use flat/CPU fallback.
struct GpuGridBuffers {
    gfx::BufferHandle blocks{},entries{},indices{},counters{};
};

class GpuGridQuery {
public:
    GpuGridQuery()=default;
    GpuGridQuery(const GpuGridQuery&)=delete;
    GpuGridQuery& operator=(const GpuGridQuery&)=delete;
    static bool supported(const gfx::Device& d) {
        return GpuFlatQuery::supported(d) &&
            (d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(4,0));
    }
    bool initialize(gfx::Device& d) {
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(reset_.valid()&&query_.valid())return true;
        owner_=&d;
        reset_=gpu_query_detail::createKernel(d,gpu_query_detail::kResetMsl,
            gpu_query_detail::kResetGlsl,"SPATIUM grid reset",1u);
        const auto m=gpu_grid_detail::metalSource(),g=gpu_grid_detail::glslSource();
        query_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),
            "SPATIUM grid query",15u);
        if(!reset_.valid()||!query_.valid()){shutdown(d);return false;}
        return true;
    }
    bool dispatch(gfx::Device& d,const GpuGridBuffers& b,const GpuGridParams& p) {
        if(owner_!=&d||!reset_.valid()||!query_.valid()||!supported(d)||
           !validGpuQuery(p.query)||!d.frameSerial()||p.grid[1]||p.grid[2]||p.grid[3])
            return false;
        const size_t count=p.query.info[0],blocks=p.grid[0];
        if(blocks>count || (count&&(!blocks||blocks<(count+63)/64)))return false;
        if(!gpu_query_detail::bufferFits(d,b.counters,sizeof(GpuQueryCounters)))return false;
        if(count) {
            const gfx::BufferHandle handles[]={b.blocks,b.entries,b.indices,b.counters};
            for(size_t i=0;i<4;++i)
                for(size_t j=0;j<i;++j)if(handles[i]==handles[j])return false;
            if(!gpu_query_detail::bufferFits(d,b.blocks,blocks*sizeof(GpuGridBlock))||
               !gpu_query_detail::bufferFits(d,b.entries,count*sizeof(GpuGridEntry))||
               !gpu_query_detail::bufferFits(d,b.indices,count*sizeof(uint32_t)))return false;
        }
        if(!d.beginCompute(reset_))return false;
        d.setComputeBuffer(0,b.counters);
        const uint32_t resetInfo[]={4,0,0,0};
        d.setComputeUniforms(resetInfo,sizeof resetInfo);
        const bool cleared=d.dispatchChecked(4);
        d.endCompute();
        if(!cleared)return false;
        if(!count)return true;
        if(!d.beginCompute(query_))return false;
        d.setComputeBuffer(0,b.blocks);
        d.setComputeBuffer(1,b.entries);
        d.setComputeBuffer(2,b.indices);
        d.setComputeBuffer(3,b.counters);
        d.setComputeUniforms(&p,sizeof p);
        // 64 invocations per block; spill block rows into Y beyond 65535.
        const uint32_t groupsX=std::min<uint32_t>(p.grid[0],65535u);
        const uint32_t groupsY=(p.grid[0]+groupsX-1)/groupsX;
        const bool ok=d.dispatchChecked(groupsX*64u,groupsY);
        d.endCompute();
        return ok;
    }
    void shutdown(gfx::Device& d) {
        if(owner_!=&d)return;
        if(query_.valid())d.destroyCompute(query_);
        if(reset_.valid())d.destroyCompute(reset_);
        owner_=nullptr;query_={};reset_={};
    }
private:
    gfx::Device* owner_=nullptr;
    gfx::ComputeHandle reset_{},query_{};
};

} // namespace aiverse::spatial
