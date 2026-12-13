#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "../gfx/metal/MetalOrderedRuns.h"
#include <vector>

namespace aiverse::render {

// Both Hi-Z partitions keep their original sparse arguments for fallback.
// Ordered ICB commands and dense Inst rows occupy disjoint unused tails.
// The early buffer also retains the source rows for the second pass.
struct GpuLodRuns {
    static constexpr size_t capacity=65536u*20u;
    static constexpr uint32_t firstSlot(uint32_t count){return (count+3u)&~3u;}
    static constexpr size_t instanceOffset(uint32_t count,uint32_t n){
        return ((size_t(firstSlot(count))+n)*20+15)&~size_t(15);
    }
    static constexpr size_t sourceOffset(uint32_t n){return capacity-size_t(n)*144;}
    static bool fits(uint32_t count,uint32_t n){
        return count && n && n<=65536 && count<=65536 && instanceOffset(count,n)+size_t(n)*288<=capacity;
    }
    struct Page {
        uint32_t begin=0,end=0,first=0,slots=0,logical=0;
    };
    std::vector<uint32_t> items;
    std::vector<Page> pages;
    gfx::ComputeHandle pipeline{};
    uint32_t slots=0,early=0,late=0;
    uint32_t rowsPerLane=1;
    bool submitted=false;
    void reset(){items.clear();pages.clear();slots=early=late=0;submitted=false;}

    static bool pack(gfx::Device& d,gfx::ComputeHandle& pipeline,gfx::BufferHandle args,
                     gfx::BufferHandle source,uint32_t sparseCount,uint32_t slotCount,uint32_t width=1) {
        if(d.info().backend!=gfx::Backend::Metal || !args.valid() || !source.valid() ||
           (width!=1 && width!=4) || !fits(sparseCount,slotCount))return false;
        static constexpr char msl[]=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Args { uint count, instances, first; int base; uint firstInstance; };
struct Params { uint count,slots,first,rows,src,width; };
kernel void cs_main(device uchar* out [[buffer(0)]],device const uchar* input [[buffer(1)]],
                    constant Params& p [[buffer(8)]],
                    uint i [[thread_position_in_grid]],uint t [[thread_index_in_threadgroup]]) {
    threadgroup Args shared[256];
    threadgroup uint ranks[257];
    threadgroup uint counts[64];
    const uint block=(i-t)*p.width, lane=t*p.width;
    uint active=0;
    device const float4* src=(device const float4*)(input+p.src);
    for(uint k=0;k<p.width;++k){
        uint idx=block+lane+k;
        Args a={};
        if(idx<p.slots){
            uint slot=uint(src[idx*9u+8u].x);
            if(slot<p.count)a=((device const Args*)out)[slot];
        }
        shared[lane+k]=a;
        active+=uint(a.instances!=0);
    }
    counts[t]=active;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // Each lane owns consecutive inputs. Prefixes and local order together
    // assign deterministic rows without an atomic or a global scan.
    uint rank=0;
    for(uint j=0;j<t;++j)rank+=counts[j];
    if(t==63u)ranks[256]=rank+active;
    for(uint k=0;k<p.width;++k){
        Args a=shared[lane+k];
        if(!a.instances)continue;
        ranks[rank]=lane+k;
        device const float4* inRow=src+(block+lane+k)*9u;
        device float4* row=(device float4*)(out+p.rows)+(block+rank)*9u;
        for(uint j=0;j<8;++j)row[j]=inRow[j];
        uint mask=a.firstInstance&63u;
        bool nearPart=mask<18u;
        row[8]=float4(float(mask-(nearPart?1u:18u))/16.0f,nearPart?1.0f:0.0f,inRow[8].zw);
        ++rank;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    const uint live=ranks[256];
    for(uint k=0;k<p.width;++k){
        uint n=lane+k;
        if(block+n>=p.slots)break;
        Args run={};
        if(n<live){
            Args current=shared[ranks[n]];
            Args prev=shared[ranks[n?n-1:0]];
            if(n==0 || current.first!=prev.first || current.count!=prev.count || current.base!=prev.base){
                run=current;
                run.firstInstance=block+n;
                run.instances=1;
                for(uint j=n+1;j<live;++j){
                    Args next=shared[ranks[j]];
                    if(next.first!=run.first || next.count!=run.count || next.base!=run.base)break;
                    ++run.instances;
                }
            }
        }
        ((device Args*)out)[p.first+block+n]=run;
    }
}
)MSL");
        if(!pipeline.valid())pipeline=d.createCompute({msl,nullptr,"GPU LOD ordered instance runs"});
        if(!pipeline.valid() || !d.beginCompute(pipeline))return false;
        d.setComputeBuffer(0,args);d.setComputeBuffer(1,source);
        const uint32_t params[]={sparseCount,slotCount,firstSlot(sparseCount),
            uint32_t(instanceOffset(sparseCount,slotCount)),uint32_t(sourceOffset(slotCount)),width};
        d.setComputeUniforms(params,sizeof params);
        const bool dispatched=d.dispatchChecked((slotCount+width-1)/width);
        d.endCompute();
        return dispatched;
    }
};
}
