#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuQueryTypes.h"
#include <span>
#include <string>
#include <vector>

namespace aiverse::spatial {

// Mask word zero is a fail-open flag; the remaining words are indexed by
// original source ordinal. The list is trusted only if the producer's
// topology, bounds, query and revision/lifetime contract is certified.
// Bad counters, out-of-range or duplicate ordinals retain every instance.
inline std::vector<uint32_t> candidateMaskCpu(uint32_t count,
    std::span<const uint32_t> indices,const GpuQueryCounters& counters){
    if(count>kMaxGpuQueryEntries)return {};
    std::vector<uint32_t> mask(size_t(count)+1);
    if(counters.reserved0||counters.produced>count||
       counters.produced>indices.size()||counters.invalidBounds>counters.produced){
        mask[0]=1;return mask;
    }
    for(uint32_t i=0;i<counters.produced;++i){
        const auto id=indices[i];
        if(id>=count||mask[id+1])mask[0]=1;
        else mask[id+1]=1;
    }
    return mask;
}
inline bool candidateMaskRetains(std::span<const uint32_t> mask,uint32_t ordinal){
    return mask.empty()||mask[0]!=0||size_t(ordinal)>=mask.size()-1||mask[size_t(ordinal)+1]!=0;
}
namespace candidate_mask_detail {
inline constexpr char kMarkBody[]=R"S(
    uint count=info.x;
    if(i>=count)return;
    uint produced=counters[0];
    if(counters[2]!=0u||produced>count||counters[1]>produced){
        if(i==0u)MASK_BAD();
        return;
    }
    if(i>=produced)return;
    uint id=indices[i];
    if(id>=count){MASK_BAD();return;}
    if(MASK_SET(id+1u)!=0u)MASK_BAD();
)S";
inline std::string markSource(bool metal){
    std::string s=metal?AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define MASK_BAD() atomic_fetch_or_explicit(mask,1u,memory_order_relaxed)
#define MASK_SET(i) atomic_exchange_explicit(mask+(i),1u,memory_order_relaxed)
kernel void cs_main(device const uint* indices [[buffer(0)]],
                    device const uint* counters [[buffer(1)]],
                    device atomic_uint* mask [[buffer(2)]],
                    constant uint4& info [[buffer(8)]],
                    uint i [[thread_position_in_grid]]){
)S"):R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Indices {uint indices[];};
layout(std430,binding=1) readonly buffer Counters {uint counters[];};
layout(std430,binding=2) buffer Mask {uint mask[];};
layout(std140,binding=8) uniform Control {uvec4 info;};
#define MASK_BAD() atomicOr(mask[0],1u)
#define MASK_SET(i) atomicExchange(mask[(i)],1u)
void main(){uint i=gl_GlobalInvocationID.x;
)S";
    s+=kMarkBody;s+="\n}";return s;
}
}
} // namespace aiverse::spatial
