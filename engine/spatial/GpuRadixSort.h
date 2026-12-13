#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuQuery.h"
#include <array>
#include <string>

namespace aiverse::spatial {

// Stable GPU LSD radix sort of uint2 (key, value) pairs by key (4 bits per
// pass, 256 pairs per workgroup). Stability plus value-ordered input gives a
// (key, value) total order, so the result is unique and identical across
// backends. Per pass: digit counts per workgroup (digit-major), a multi-level
// exclusive scan, then a stable scatter. O(n) work per pass, no global
// atomics, no subgroup operations (portable to GLES 3.1 and Metal).
inline constexpr uint32_t kRadixPairsPerGroup=256,kRadixDigits=16,kRadixMaxLevels=8;
struct GpuRadixPlan {
    uint32_t count=0,blocks=0,levels=0,scratchWords=0;
    std::array<uint32_t,kRadixMaxLevels> offset{},length{};
    bool valid=false;
};
inline GpuRadixPlan planGpuRadixSort(uint32_t count){
    GpuRadixPlan p;
    if(!count||count>kMaxGpuQueryEntries)return p;
    p.count=count;p.blocks=(count+kRadixPairsPerGroup-1)/kRadixPairsPerGroup;
    uint64_t length=uint64_t(p.blocks)*kRadixDigits,offset=0;
    for(;;){
        if(p.levels==kRadixMaxLevels)return GpuRadixPlan{};
        p.offset[p.levels]=uint32_t(offset);p.length[p.levels]=uint32_t(length);++p.levels;
        offset+=length;
        if(length<=kRadixPairsPerGroup)break;
        length=(length+kRadixPairsPerGroup-1)/kRadixPairsPerGroup;
    }
    p.scratchWords=uint32_t(offset);p.valid=true;
    return p;
}
inline size_t gpuRadixScratchBytes(uint32_t count){return size_t(planGpuRadixSort(count).scratchWords)*4;}

namespace gpu_radix_detail {
enum class Pass:uint32_t{Count,Scan,Add,Scatter,Total};
struct alignas(16) Params {std::array<uint32_t,4> a{},b{};};
static_assert(sizeof(Params)==32);
// a=(count, blocks, shift, 0); b=(levelOffset, levelLength, upperOffset|~0, 0)
inline constexpr char kCountBody[]=R"S(
    for(uint d=0u;d<16u;++d)cnt[t*16u+d]=0u;
    for(uint k=0u;k<4u;++k){
        uint j=w*256u+t*4u+k;
        if(j<p.a.x)cnt[t*16u+((keys[j].x>>p.a.z)&15u)]+=1u;
    }
    BARRIER
    if(t<16u){
        uint sum=0u;
        for(uint q=0u;q<64u;++q)sum+=cnt[q*16u+t];
        scan[t*p.a.y+w]=sum;
    }
)S";
inline constexpr char kScanBody[]=R"S(
    uint off=p.b.x,len=p.b.y,base=w*256u+t*4u;
    uint v0=base<len?scan[off+base]:0u;
    uint v1=base+1u<len?scan[off+base+1u]:0u;
    uint v2=base+2u<len?scan[off+base+2u]:0u;
    uint v3=base+3u<len?scan[off+base+3u]:0u;
    part[t]=v0+v1+v2+v3;
    BARRIER
    if(t==0u){
        uint acc=0u;
        for(uint q=0u;q<64u;++q){uint x=part[q];part[q]=acc;acc+=x;}
        if(p.b.z!=0xffffffffu)scan[p.b.z+w]=acc;
    }
    BARRIER
    uint acc=part[t];
    if(base<len)scan[off+base]=acc;
    acc+=v0;
    if(base+1u<len)scan[off+base+1u]=acc;
    acc+=v1;
    if(base+2u<len)scan[off+base+2u]=acc;
    acc+=v2;
    if(base+3u<len)scan[off+base+3u]=acc;
)S";
inline constexpr char kAddBody[]=R"S(
    if(i<p.b.y)scan[p.b.x+i]+=scan[p.b.z+i/256u];
)S";
inline constexpr char kScatterBody[]=R"S(
    for(uint d=0u;d<16u;++d)cnt[t*16u+d]=0u;
    uvec2 kv[4];uint dg[4];
    for(uint k=0u;k<4u;++k){
        uint j=w*256u+t*4u+k;
        dg[k]=16u;
        if(j<p.a.x){kv[k]=keysIn[j];dg[k]=(kv[k].x>>p.a.z)&15u;cnt[t*16u+dg[k]]+=1u;}
    }
    BARRIER
    if(t<16u){
        uint acc=0u;
        for(uint q=0u;q<64u;++q){uint x=cnt[q*16u+t];cnt[q*16u+t]=acc;acc+=x;}
    }
    BARRIER
    for(uint k=0u;k<4u;++k){
        if(dg[k]==16u)continue;
        uint d=dg[k];
        uint rank=cnt[t*16u+d];
        cnt[t*16u+d]=rank+1u;
        keysOut[scan[d*p.a.y+w]+rank]=kv[k];
    }
)S";
inline std::string replaceAll(std::string s,const std::string& from,const std::string& to){
    for(size_t at=s.find(from);at!=std::string::npos;at=s.find(from,at+to.size()))s.replace(at,from.size(),to);
    return s;
}
inline std::string source(Pass pass,bool metal){
    const char* body=pass==Pass::Count?kCountBody:pass==Pass::Scan?kScanBody:pass==Pass::Add?kAddBody:kScatterBody;
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec2 uint2
#define uvec4 uint4
struct Params { uint4 a,b; };
kernel void cs_main()S");
        switch(pass){
        case Pass::Count:s+="device const uint2* keys [[buffer(0)]],device uint* scan [[buffer(1)]],";break;
        case Pass::Scan:case Pass::Add:s+="device uint* scan [[buffer(0)]],";break;
        default:s+="device const uint2* keysIn [[buffer(0)]],device uint2* keysOut [[buffer(1)]],device const uint* scan [[buffer(2)]],";break;
        }
        s+="constant Params& p [[buffer(8)]],";
        if(pass==Pass::Add)s+="uint i [[thread_position_in_grid]]){\n";
        else{
            s+="uint t [[thread_position_in_threadgroup]],uint w [[threadgroup_position_in_grid]]){\n";
            s+=pass==Pass::Scan?"    threadgroup uint part[64];\n":"    threadgroup uint cnt[1024];\n";
        }
        s+=replaceAll(body,"BARRIER","threadgroup_barrier(mem_flags::mem_threadgroup);");
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
struct Params { uvec4 a,b; };
layout(std140,binding=8) uniform RadixUniforms { Params p; };
)S";
        switch(pass){
        case Pass::Count:s+="layout(std430,binding=0) readonly buffer K{uvec2 keys[];};\nlayout(std430,binding=1) writeonly buffer S{uint scan[];};\nshared uint cnt[1024];\n";break;
        case Pass::Scan:s+="layout(std430,binding=0) buffer S{uint scan[];};\nshared uint part[64];\n";break;
        case Pass::Add:s+="layout(std430,binding=0) buffer S{uint scan[];};\n";break;
        default:s+="layout(std430,binding=0) readonly buffer K{uvec2 keysIn[];};\nlayout(std430,binding=1) writeonly buffer O{uvec2 keysOut[];};\nlayout(std430,binding=2) readonly buffer S{uint scan[];};\nshared uint cnt[1024];\n";break;
        }
        s+="void main(){\n";
        if(pass==Pass::Add)s+="    uint i=gl_GlobalInvocationID.x;\n";
        else s+="    uint t=gl_LocalInvocationID.x,w=gl_WorkGroupID.x;\n";
        s+=replaceAll(body,"BARRIER","memoryBarrierShared();barrier();");
    }
    s+="}\n";
    return s;
}
} // namespace gpu_radix_detail

class GpuRadixSort {
    using Pass=gpu_radix_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Total)> kernels_{};
    gfx::Device* owner_=nullptr;
    bool encode(gfx::Device& d,Pass pass,std::initializer_list<gfx::BufferHandle> buffers,
                const gpu_radix_detail::Params& p,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
public:
    GpuRadixSort()=default;
    GpuRadixSort(const GpuRadixSort&)=delete;
    GpuRadixSort& operator=(const GpuRadixSort&)=delete;
    static bool supported(const gfx::Device& d){return GpuFlatQuery::supported(d);}
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        constexpr uint32_t masks[]={3u,1u,1u,7u};
        for(size_t i=0;i<kernels_.size();++i){
            const auto m=gpu_radix_detail::source(Pass(i),true),g=gpu_radix_detail::source(Pass(i),false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU radix sort",masks[i]);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        return true;
    }
    // Sorts `count` pairs by the low `keyBits` key bits, ping-ponging between
    // a and b; `sorted` receives the buffer that holds the result. Encoding
    // only (no completion). False: unusable result, caller falls back.
    bool sort(gfx::Device& d,gfx::BufferHandle a,gfx::BufferHandle b,gfx::BufferHandle scratch,
              uint32_t count,uint32_t keyBits,gfx::BufferHandle& sorted){
        sorted={};
        const auto plan=planGpuRadixSort(count);
        if(owner_!=&d||!plan.valid||!keyBits||keyBits>32||!d.frameSerial()||a==b||a==scratch||b==scratch||
           !gpu_query_detail::bufferFits(d,a,size_t(count)*8)||!gpu_query_detail::bufferFits(d,b,size_t(count)*8)||
           !gpu_query_detail::bufferFits(d,scratch,size_t(plan.scratchWords)*4))return false;
        for(auto k:kernels_)if(!k.valid())return false;
        auto in=a,out=b;
        for(uint32_t shift=0;shift<keyBits;shift+=4){
            gpu_radix_detail::Params p{};
            p.a={count,plan.blocks,shift,0};
            if(!encode(d,Pass::Count,{in,scratch},p,plan.blocks*64u))return false;
            for(uint32_t l=0;l<plan.levels;++l){
                p.b={plan.offset[l],plan.length[l],l+1<plan.levels?plan.offset[l+1]:0xffffffffu,0};
                if(!encode(d,Pass::Scan,{scratch},p,(plan.length[l]+255u)/256u*64u))return false;
            }
            for(uint32_t l=plan.levels-1;l-->0;){
                p.b={plan.offset[l],plan.length[l],plan.offset[l+1],0};
                if(!encode(d,Pass::Add,{scratch},p,plan.length[l]))return false;
            }
            if(!encode(d,Pass::Scatter,{in,out,scratch},p,plan.blocks*64u))return false;
            std::swap(in,out);
        }
        sorted=in;return true;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& k:kernels_){if(k.valid())d.destroyCompute(k);k={};}
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
