#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "TemporalVisibilityTypes.h"
#include "GpuQuery.h"

namespace aiverse::spatial {
namespace gpu_temporal_detail {

inline constexpr char kUpdateBody[]=R"S(
    if(i>=p.info.x)return;
    uint version=versions[i];
    uint bits=0u;
    if(p.info.w!=0u && state[i].x==version){
        bits=state[i].y&3u;
    }else{
        Bounds b=bounds[i];
        bool valid=validBounds(b);
        bits=(!valid||queryVisible(b,p)?1u:0u)|(!valid?2u:0u)|4u;
    }
    state[i]=uvec2(version,bits);
)S";
inline constexpr char kCompactBody[]=R"S(
    if(i>=p.info.x)return;
    uint bits=state[i].y;
    if((bits&4u)!=0u)ADD_COUNTER(3u);
    if((bits&2u)!=0u)ADD_COUNTER(1u);
    if((bits&1u)!=0u){
        uint at=ADD_COUNTER(0u);
        if(at<p.info.x)indices[at]=i;
    }
)S";
inline constexpr char kTypes[]=R"S(
struct Bounds { vec4 lo,hi; };
struct Params { vec4 lo,hi; vec4 planes[6]; uvec4 info; };
)S";
inline constexpr char kUpdateGlslBindings[]=R"S(
layout(std430,binding=0) readonly buffer InputBounds { Bounds bounds[]; };
layout(std430,binding=1) readonly buffer Versions { uint versions[]; };
layout(std430,binding=2) buffer State { uvec2 state[]; };
)S";
inline constexpr char kCompactGlslBindings[]=R"S(
layout(std430,binding=0) readonly buffer State { uvec2 state[]; };
layout(std430,binding=1) writeonly buffer Indices { uint indices[]; };
layout(std430,binding=2) buffer Counters { uint counters[]; };
#define ADD_COUNTER(n) atomicAdd(counters[n],1u)
)S";
inline std::string source(bool compact,bool metal){
    std::string s=metal?AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec2 uint2
#define uvec4 uint4
#define floatBitsToUint as_type<uint>
#define ADD_COUNTER(n) atomic_fetch_add_explicit(counters+(n),1u,memory_order_relaxed)
)S"):R"S(#version 450
layout(local_size_x=64) in;
)S";
    s+=kTypes;
    if(!compact)s+=gpu_query_detail::kPredicate;
    if(metal){
        s+="\nkernel void cs_main(";
        s+=compact?
            "device const uint2* state [[buffer(0)]],device uint* indices [[buffer(1)]],device atomic_uint* counters [[buffer(2)]],":
            "device const Bounds* bounds [[buffer(0)]],device const uint* versions [[buffer(1)]],device uint2* state [[buffer(2)]],";
        s+="constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s+=compact?kCompactGlslBindings:kUpdateGlslBindings;
        s+="\nlayout(std140,binding=8) uniform TemporalParams { Params p; };\nvoid main(){uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=compact?kCompactBody:kUpdateBody;s+="\n}";return s;
}
} // namespace gpu_temporal_detail

struct GpuTemporalVisibilityBuffers {
    gfx::BufferHandle bounds{},versions{},state{},indices{},counters{};
    bool operator==(const GpuTemporalVisibilityBuffers&)const=default;
};

// One cache instance per world/view/pass (switching identities cold-starts).
// All buffers are borrowed. Caller certifies immutable versions and bounds,
// stable ordinal identity, exclusive mutation and last-consumer fence leases.
// Advance storageEpoch on external writes to cache state/results/counters,
// reallocation or handle recycling (ordinary versioned source writes are OK);
// invalidate on a device error. Reuse is an encode receipt, not GPU completion.
// Counter reserved1 = number of bounds tests in the last encoded update;
// Reuse issues no dispatch, so counters retain their previous values.
class GpuTemporalVisibility {
    gfx::Device* owner_=nullptr;
    gfx::ComputeHandle reset_{},update_{},compact_{};
    bool warm_=false;
    uint64_t storageEpoch_=0;
    GpuTemporalVisibilityBuffers buffers_{};
    TemporalVisibilityStamp stamp_{};
    GpuQueryParams query_{};

    static bool fits(gfx::Device& d,const GpuTemporalVisibilityBuffers& b,size_t count){
        if(!gpu_query_detail::bufferFits(d,b.counters,sizeof(GpuQueryCounters)))return false;
        if(!count)return true;
        const gfx::BufferHandle h[]={b.bounds,b.versions,b.state,b.indices,b.counters};
        const size_t bytes[]={count*sizeof(GpuBounds),count*sizeof(uint32_t),
            count*sizeof(TemporalVisibilityEntry),count*sizeof(uint32_t),sizeof(GpuQueryCounters)};
        for(size_t i=0;i<5;++i){
            if(!gpu_query_detail::bufferFits(d,h[i],bytes[i]))return false;
            for(size_t j=0;j<i;++j)if(h[i]==h[j])return false;
        }
        return true;
    }
    static bool encode(gfx::Device& d,gfx::ComputeHandle kernel,
                       std::span<const gfx::BufferHandle> handles,
                       const void* params,size_t bytes,uint32_t count){
        if(!d.beginCompute(kernel))return false;
        for(size_t i=0;i<handles.size();++i)d.setComputeBuffer(int(i),handles[i]);
        d.setComputeUniforms(params,bytes);
        const bool ok=d.dispatchChecked(count);d.endCompute();return ok;
    }
public:
    GpuTemporalVisibility()=default;
    GpuTemporalVisibility(const GpuTemporalVisibility&)=delete;
    GpuTemporalVisibility& operator=(const GpuTemporalVisibility&)=delete;
    static bool supported(const gfx::Device& d){return GpuFlatQuery::supported(d);}
    void invalidate() noexcept {warm_=false;}
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(reset_.valid()&&update_.valid()&&compact_.valid())return true;
        owner_=&d;
        reset_=gpu_query_detail::createKernel(d,gpu_query_detail::kResetMsl,
            gpu_query_detail::kResetGlsl,"SPATIUM temporal reset",1u);
        auto m=gpu_temporal_detail::source(false,true),g=gpu_temporal_detail::source(false,false);
        update_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM temporal update",7u);
        m=gpu_temporal_detail::source(true,true);g=gpu_temporal_detail::source(true,false);
        compact_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM temporal compaction",7u);
        if(!reset_.valid()||!update_.valid()||!compact_.valid()){shutdown(d);return false;}
        return true;
    }
    bool submit(gfx::Device& d,const GpuTemporalVisibilityBuffers& b,
                const TemporalVisibilityStamp& stamp,const GpuQueryParams& query,
                uint64_t storageEpoch,TemporalVisibilityRoute& route){
        route=TemporalVisibilityRoute::Full;
        if(owner_!=&d||!reset_.valid()||!update_.valid()||!compact_.valid()||
           !supported(d)||!d.frameSerial()||!storageEpoch||!stamp.valid()||
           !validGpuQuery(query)||!fits(d,b,query.info[0])){
            invalidate();return false;
        }
        route=chooseTemporalVisibility(warm_&&storageEpoch_==storageEpoch&&buffers_==b,
            stamp_,query_,stamp,query);
        if(route==TemporalVisibilityRoute::Reuse)return true;
        // Never publish old results after a partial encode failure.
        invalidate();
        const uint32_t zero[]={4,0,0,0};
        const gfx::BufferHandle resetHandles[]={b.counters};
        if(!encode(d,reset_,resetHandles,zero,sizeof zero,4))return false;
        if(query.info[0]){
            auto params=query;
            params.info[3]=route==TemporalVisibilityRoute::Refresh?1u:0u;
            const gfx::BufferHandle updateHandles[]={b.bounds,b.versions,b.state};
            const gfx::BufferHandle compactHandles[]={b.state,b.indices,b.counters};
            if(!encode(d,update_,updateHandles,&params,sizeof params,query.info[0])||
               !encode(d,compact_,compactHandles,&params,sizeof params,query.info[0]))return false;
        }
        buffers_=b;stamp_=stamp;query_=query;storageEpoch_=storageEpoch;warm_=true;
        return true;
    }
    // Settle all queued work before destroying the pipelines.
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto* h:{&reset_,&update_,&compact_}){if(h->valid())d.destroyCompute(*h);*h={};}
        owner_=nullptr;storageEpoch_=0;invalidate();
    }
};

} // namespace aiverse::spatial
