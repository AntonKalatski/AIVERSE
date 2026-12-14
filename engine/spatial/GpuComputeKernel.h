#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuQuery.h"
#include <initializer_list>
#include <string>
#include <vector>

namespace aiverse::spatial {

// Shared kernel scaffolding for SPATIUM stage 45 GPU twins. One shader body is
// written once in a small GLSL/MSL common subset and wrapped for Metal and for
// GLSL 450 (Vulkan, and the portable GLES 3.1 path). Rules for bodies:
//  - types: uint, int, float, bool, uvec2/3/4, ivec2/3/4, vec2/3/4 (Metal maps
//    them to uint2.. / int2.. / float2..);
//  - the thread index is `i`, uniforms are `p` (a struct of 16-byte vectors);
//  - out parameters: `OUT(float) t`; private arrays and loops as in C;
//  - atomics: ATOMIC_ADD/MIN/MAX(buffer,index,value) return the old value,
//    ATOMIC_LOAD(buffer,index); the buffer must be declared atomic;
//  - bit casts: floatBitsToUint / uintBitsToFloat / floatBitsToInt;
//  - exact 64-bit integers: I64 helpers below (i64mul, i64add, i64sub, i64sign,
//    i64cmp, i64from). GLSL builds them from imulExtended/uaddCarry, Metal uses
//    long, so both are exact and identical.
struct GpuKernelBinding {
    const char* type;   // element type, e.g. "uvec4" or a struct declared in `declarations`
    const char* name;
    bool readOnly=true;
    bool atomic=false;  // uint elements used through ATOMIC_* (Metal: atomic_uint)
};

namespace gpu_kernel_detail {
inline constexpr char kMetalPrelude[]=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec2 uint2
#define uvec3 uint3
#define uvec4 uint4
#define ivec2 int2
#define ivec3 int3
#define ivec4 int4
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define OUT(T) thread T&
#define INOUT(T) thread T&
#define floatBitsToUint(x) as_type<uint>(x)
#define floatBitsToInt(x) as_type<int>(x)
#define uintBitsToFloat(x) as_type<float>(x)
#define inversesqrt rsqrt
#define equal(a,b) ((a)==(b))
#define ATOMIC_ADD(b,at,v) atomic_fetch_add_explicit((b)+(at),(v),memory_order_relaxed)
#define ATOMIC_MIN(b,at,v) atomic_fetch_min_explicit((b)+(at),(v),memory_order_relaxed)
#define ATOMIC_MAX(b,at,v) atomic_fetch_max_explicit((b)+(at),(v),memory_order_relaxed)
#define ATOMIC_LOAD(b,at) atomic_load_explicit((b)+(at),memory_order_relaxed)
#define I64 long
inline long i64from(int a){return long(a);}
inline long i64mul(int a,int b){return long(a)*long(b);}
inline long i64add(long a,long b){return a+b;}
inline long i64sub(long a,long b){return a-b;}
inline int i64sign(long a){return a<0?-1:(a>0?1:0);}
inline int i64cmp(long a,long b){return a<b?-1:(a>b?1:0);}
)S");
inline constexpr char kGlslPrelude[]=R"S(#version 450
layout(local_size_x=64) in;
#define OUT(T) out T
#define INOUT(T) inout T
#define ATOMIC_ADD(b,at,v) atomicAdd(b[at],(v))
#define ATOMIC_MIN(b,at,v) atomicMin(b[at],(v))
#define ATOMIC_MAX(b,at,v) atomicMax(b[at],(v))
#define ATOMIC_LOAD(b,at) b[at]
#define I64 uvec2
uvec2 i64from(int a){return uvec2(uint(a),a<0?0xffffffffu:0u);}
uvec2 i64mul(int a,int b){int hi,lo;imulExtended(a,b,hi,lo);return uvec2(uint(lo),uint(hi));}
uvec2 i64add(uvec2 a,uvec2 b){uint c;uint lo=uaddCarry(a.x,b.x,c);return uvec2(lo,a.y+b.y+c);}
uvec2 i64sub(uvec2 a,uvec2 b){uint c;uint lo=usubBorrow(a.x,b.x,c);return uvec2(lo,a.y-b.y-c);}
int i64sign(uvec2 a){return int(a.y)<0?-1:((a.x|a.y)!=0u?1:0);}
int i64cmp(uvec2 a,uvec2 b){return i64sign(i64sub(a,b));}
)S";
} // namespace gpu_kernel_detail

// declarations: structs and helper functions shared by both dialects.
// params: the fields of the uniform struct `Params` (16-byte vectors only).
inline std::string gpuKernelSource(bool metal,std::initializer_list<GpuKernelBinding> bindings,
                                   const std::string& params,const std::string& declarations,
                                   const std::string& body){
    std::string s=metal?gpu_kernel_detail::kMetalPrelude:gpu_kernel_detail::kGlslPrelude;
    s+="struct Params { "+params+" };\n";
    // GLSL functions that read a buffer must follow the buffer declarations:
    // text after the marker "// @functions" is emitted after them (Metal
    // functions take such buffers as explicit pointer parameters instead).
    const auto split=declarations.find("// @functions");
    const std::string types=split==std::string::npos?declarations:declarations.substr(0,split);
    const std::string functions=split==std::string::npos?std::string():declarations.substr(split);
    s+=types;
    if(metal)s+=functions;
    uint32_t slot=0;
    if(metal){
        s+="kernel void cs_main(";
        for(const auto& b:bindings){
            s+=std::string("device ")+(b.atomic?"atomic_uint":(std::string(b.readOnly?"const ":"")+b.type))+"* "+b.name+
               " [[buffer("+std::to_string(slot++)+")]],";
        }
        s+="constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s+="layout(std140,binding=8) uniform SpatiumUniforms { Params p; };\n";
        for(const auto& b:bindings){
            s+="layout(std430,binding="+std::to_string(slot)+") "+(b.readOnly&&!b.atomic?"readonly ":"")+"buffer B"+
               std::to_string(slot)+"{"+(b.atomic?"uint":b.type)+" "+b.name+"[];};\n";
            ++slot;
        }
        s+=functions;
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=body;
    s+="\n}\n";
    return s;
}

// A set of compiled kernels with the encode/validation pattern every SPATIUM
// GPU twin uses: one owner device, distinct buffers, checked dispatch.
class GpuKernelSet {
    std::vector<gfx::ComputeHandle> kernels_;
    gfx::Device* owner_=nullptr;
public:
    GpuKernelSet()=default;
    GpuKernelSet(const GpuKernelSet&)=delete;
    GpuKernelSet& operator=(const GpuKernelSet&)=delete;
    gfx::Device* owner()const{return owner_;}
    bool ready(const gfx::Device& d)const{
        if(owner_!=&d||kernels_.empty())return false;
        for(auto k:kernels_)if(!k.valid())return false;
        return true;
    }
    // sources: {metal, glsl, buffer count} per kernel.
    struct Source {std::string metal,glsl;uint32_t buffers=0;};
    bool initialize(gfx::Device& d,const std::vector<Source>& sources,const char* label){
        if(owner_&&owner_!=&d)return false;
        if(ready(d))return true;
        owner_=&d;kernels_.assign(sources.size(),{});
        for(size_t i=0;i<sources.size();++i){
            const uint32_t mask=sources[i].buffers>=32?0xffffffffu:((1u<<sources[i].buffers)-1u);
            kernels_[i]=gpu_query_detail::createKernel(d,sources[i].metal.c_str(),sources[i].glsl.c_str(),label,mask);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        return true;
    }
    bool encode(gfx::Device& d,size_t kernel,std::initializer_list<gfx::BufferHandle> buffers,const void* params,
                size_t paramBytes,uint32_t threads){
        if(!ready(d)||kernel>=kernels_.size()||!threads||threads>kMaxGpuQueryEntries)return false;
        if(!d.beginCompute(kernels_[kernel]))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(params,paramBytes);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& k:kernels_){if(k.valid())d.destroyCompute(k);k={};}
        kernels_.clear();owner_=nullptr;
    }
};

// True when no two handles are equal (SPATIUM buffers never alias).
inline bool gpuBuffersDistinct(std::initializer_list<gfx::BufferHandle> list){
    for(auto a=list.begin();a!=list.end();++a)for(auto b=list.begin();b!=a;++b)if(*a==*b)return false;
    return true;
}
// GLES needs `storageBuffers` SSBOs in one compute stage; Vulkan/Metal always pass.
inline bool gpuKernelSupported(const gfx::Device& d,uint32_t storageBuffers,bool resident=false){
    return GpuFlatQuery::supportedOn(d,resident)&&(d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(storageBuffers,0));
}

} // namespace aiverse::spatial
