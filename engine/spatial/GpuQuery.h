#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuQueryTypes.h"
#include "engine/gfx/Gfx.h"
#include <string>

namespace aiverse::spatial {
namespace gpu_query_detail {

// Shared predicate body for the Metal and portable GLSL entry points.
// Float presentation only; never use this path for deterministic simulation.
inline constexpr char kPredicate[]=R"S(
bool validBounds(Bounds b) {
    for(uint k=0u;k<3u;++k)
        if((floatBitsToUint(b.lo[k])&0x7fffffffu)>0x7f7fffffu ||
           (floatBitsToUint(b.hi[k])&0x7fffffffu)>0x7f7fffffu ||
           !(abs(b.lo[k])<=1e15f && abs(b.hi[k])<=1e15f && b.lo[k]<=b.hi[k]))
            return false;
    return true;
}
bool queryVisible(Bounds b, Params p) {
    if(p.info.y==0u) {
        for(uint k=0u;k<3u;++k)
            if(b.hi[k]<p.lo[k] || p.hi[k]<b.lo[k]) return false;
        return true;
    }
    for(uint k=0u;k<p.info.z;++k) {
        vec4 n=p.planes[k];
        float x=n.x*(n.x>=0.0f?b.hi.x:b.lo.x);
        float y=n.y*(n.y>=0.0f?b.hi.y:b.lo.y);
        float z=n.z*(n.z>=0.0f?b.hi.z:b.lo.z);
        float margin=(abs(x)+abs(y)+abs(z)+abs(n.w))*2e-6f+1e-6f;
        if(((x+y)+z)+n.w < -margin) return false;
    }
    return true;
}
)S";

inline std::string metalSource() {
    return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define floatBitsToUint as_type<uint>
struct Bounds { float4 lo,hi; };
struct Params { float4 lo,hi; float4 planes[6]; uint4 info; };
)S"))+kPredicate+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(device const Bounds* bounds [[buffer(0)]],
                    device uint* indices [[buffer(1)]],
                    device atomic_uint* counters [[buffer(2)]],
                    constant Params& p [[buffer(8)]],
                    uint i [[thread_position_in_grid]],
                    uint li [[thread_position_in_threadgroup]]) {
    // Workgroup-aggregated compaction: one global atomic per 64 threads.
    threadgroup atomic_uint localCount;
    threadgroup uint localBase;
    if(li==0u)atomic_store_explicit(&localCount,0u,memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    bool emit=false;
    if(i<p.info.x){
        const Bounds b=bounds[i];
        if(!validBounds(b)){
            atomic_fetch_add_explicit(counters+1,1u,memory_order_relaxed);emit=true;
        }else emit=queryVisible(b,p);
    }
    uint slot=0u;
    if(emit)slot=atomic_fetch_add_explicit(&localCount,1u,memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if(li==0u){
        const uint n=atomic_load_explicit(&localCount,memory_order_relaxed);
        localBase=n?atomic_fetch_add_explicit(counters,n,memory_order_relaxed):0u;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // Capacity is guaranteed >= input count by checked host binding.
    if(emit&&localBase+slot<p.info.x)indices[localBase+slot]=i;
}
)S");
}

inline std::string glslSource() {
    return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Bounds { vec4 lo,hi; };
struct Params { vec4 lo,hi; vec4 planes[6]; uvec4 info; };
layout(std430,binding=0) readonly buffer InputBounds { Bounds bounds[]; };
layout(std430,binding=1) writeonly buffer OutputIndices { uint indices[]; };
layout(std430,binding=2) buffer Counters { uint counters[]; };
layout(std140,binding=8) uniform QueryParams { Params p; };
)S")+kPredicate+R"S(
shared uint localCount;
shared uint localBase;
void main() {
    // Workgroup-aggregated compaction: one global atomic per 64 threads.
    // Every invocation reaches every barrier (no early return).
    uint i=gl_GlobalInvocationID.x;
    uint li=gl_LocalInvocationID.x;
    if(li==0u)localCount=0u;
    memoryBarrierShared();barrier();
    bool emit=false;
    if(i<p.info.x){
        Bounds b=bounds[i];
        if(!validBounds(b)){atomicAdd(counters[1],1u);emit=true;}
        else emit=queryVisible(b,p);
    }
    uint slot=0u;
    if(emit)slot=atomicAdd(localCount,1u);
    memoryBarrierShared();barrier();
    if(li==0u)localBase=localCount>0u?atomicAdd(counters[0],localCount):0u;
    memoryBarrierShared();barrier();
    if(emit&&localBase+slot<p.info.x)indices[localBase+slot]=i;
}
)S";
}
inline constexpr char kResetMsl[]=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
kernel void cs_main(device uint* counters [[buffer(0)]],
                    constant uint4& info [[buffer(8)]],
                    uint i [[thread_position_in_grid]]) {
    if(i<info.x)counters[i]=0u;
}
)S");
inline constexpr char kResetGlsl[]=R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) writeonly buffer Counters { uint counters[]; };
layout(std140,binding=8) uniform ResetParams { uvec4 info; };
void main(){uint i=gl_GlobalInvocationID.x;if(i<info.x)counters[i]=0u;}
)S";

inline bool bufferFits(const gfx::Device& d,gfx::BufferHandle h,size_t bytes) {
    gfx::BufferInfo info{};
    return h.valid() && d.bufferInfo(h,info) &&
           info.computeStorageBindable && info.logicalBytes>=bytes;
}
inline gfx::ComputeHandle createKernel(gfx::Device& d,const char* msl,
                                      const char* glsl,const char* label,
                                      uint32_t mask) {
    gfx::ComputeDesc desc{};
    desc.msl=msl;desc.glsl=glsl;desc.label=label;
    desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;
    desc.storageUniformSlots=9;
    desc.glesPortable=true;desc.glesBufferMask=mask;
    return d.createCompute(desc);
}
} // namespace gpu_query_detail

// Caller-owned RHI buffers: no extra scene authority or GPU-to-CPU readback.
// All handles must be live storage buffers, nonaliasing, retained until the
// last consumer fence. Use distinct outputs/counters per in-flight query.
struct GpuQueryBuffers {
    gfx::BufferHandle bounds{}, indices{}, counters{};
};

class GpuFlatQuery {
public:
    GpuFlatQuery()=default;
    GpuFlatQuery(const GpuFlatQuery&)=delete;
    GpuFlatQuery& operator=(const GpuFlatQuery&)=delete;

    static bool supported(const gfx::Device& d) { return supportedOn(d,false); }
    // resident: compute whose results come back only through readBufferAsync and fences (no blocking
    // readBuffer): WebGPU in the web game (Device::supportsResidentCompute, docs/webgpu.md W6).
    static bool supportedOn(const gfx::Device& d,bool resident) {
        if(!d.gpuHealthy()||!(resident?d.supportsResidentCompute():d.supportsCompute()))return false;
        switch(d.info().backend) {
        case gfx::Backend::Metal: return true;
        case gfx::Backend::Vulkan: return d.supportsStorageUniformCompute(9);
        // Vulkan GLSL translated offline to WGSL (docs/webgpu.md, W4); same StorageUniforms ABI.
        case gfx::Backend::WebGPU: return d.supportsStorageUniformCompute(9);
        case gfx::Backend::GLES3: return d.supportsGlesComputeResources(3,0);
        default: return false;
        }
    }

    // Explicit owner-thread lifecycle. No cross-device pipeline reuse.
    bool initialize(gfx::Device& d) {
        if(owner_ && owner_!=&d)return false;
        if(!supported(d))return false;
        if(reset_.valid()&&query_.valid())return true;
        owner_=&d;
        reset_=gpu_query_detail::createKernel(d,gpu_query_detail::kResetMsl,
            gpu_query_detail::kResetGlsl,"SPATIUM query reset",1u);
        const auto m=gpu_query_detail::metalSource();
        const auto g=gpu_query_detail::glslSource();
        query_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),
            "SPATIUM flat GPU query",7u);
        if(!reset_.valid()||!query_.valid()){shutdown(d);return false;}
        return true;
    }

    // Record reset then query in the current ordered frame, outside render
    // encoders. True means encoding accepted, NOT GPU completion. False
    // invalidates this submission: use CPU fallback and do not consume output.
    bool dispatch(gfx::Device& d,const GpuQueryBuffers& b,const GpuQueryParams& p) {
        if(owner_!=&d||!reset_.valid()||!query_.valid()||!supported(d)||
           !validGpuQuery(p)||!d.frameSerial())return false;
        const size_t count=p.info[0];
        if(!gpu_query_detail::bufferFits(d,b.counters,sizeof(GpuQueryCounters)))
            return false;
        if(count && (b.counters==b.bounds||b.counters==b.indices||b.bounds==b.indices||
                     !gpu_query_detail::bufferFits(d,b.bounds,count*sizeof(GpuBounds))||
                     !gpu_query_detail::bufferFits(d,b.indices,count*sizeof(uint32_t))))
            return false;

        if(!d.beginCompute(reset_))return false;
        d.setComputeBuffer(0,b.counters);
        const std::array<uint32_t,4> resetInfo{4,0,0,0};
        d.setComputeUniforms(resetInfo.data(),sizeof(resetInfo));
        const bool cleared=d.dispatchChecked(4);
        d.endCompute();
        if(!cleared)return false;
        if(!count)return true;

        if(!d.beginCompute(query_))return false;
        d.setComputeBuffer(0,b.bounds);
        d.setComputeBuffer(1,b.indices);
        d.setComputeBuffer(2,b.counters);
        d.setComputeUniforms(&p,sizeof(p));
        const bool ok=d.dispatchChecked(p.info[0]);
        d.endCompute();
        return ok;
    }

    // Caller settles submitted work before shutdown, as with other RHI owners.
    void shutdown(gfx::Device& d) {
        if(owner_!=&d)return;
        if(query_.valid())d.destroyCompute(query_);
        if(reset_.valid())d.destroyCompute(reset_);
        query_={};reset_={};owner_=nullptr;
    }
private:
    gfx::Device* owner_=nullptr;
    gfx::ComputeHandle reset_{},query_{};
};

} // namespace aiverse::spatial
