#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "StrataGpuCulling.h"
#include <limits>

namespace aiverse::render::strata {

// Metal ICB's existing encoder requires 2..256 command slots, each with
// its own instance uniform record. A single primitive can contribute
// several ranges; the eventual renderer must repeat the exact transform
// record for each slot. This bridge emits arguments only, never ICB draws.
struct MetalIcbArgumentParams {
    uint32_t selectionCapacity=0,commandCapacity=0,stagedFirst=0,stagedCount=0;
    uint32_t fallbackFirst=0,fallbackCount=0,baseVertex=0,token=0;
    uint32_t primitive=0,material=0;
    bool valid()const{
        return selectionCapacity&&selectionCapacity<=256&&
            commandCapacity>=2&&commandCapacity<=256&&commandCapacity>=selectionCapacity&&
            stagedCount&&stagedCount%3u==0&&fallbackCount&&fallbackCount%3u==0&&
            uint64_t(stagedFirst)+stagedCount<=UINT32_MAX&&
            uint64_t(fallbackFirst)+fallbackCount<=UINT32_MAX&&
            baseVertex<=uint32_t(INT32_MAX)&&token;
    }
};
static_assert(sizeof(MetalIcbArgumentParams)==40);

inline constexpr char kMetalIcbArgumentsMsl[]=AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Selected {
    uint token,first,count,material,node,primitive,localFirst,reserved;
};
struct Command {
    uint indexCount,instanceCount,firstIndex;
    int baseVertex;
    uint firstInstance;
};
struct Params {
    uint selectionCapacity,commandCapacity,stagedFirst,stagedCount;
    uint fallbackFirst,fallbackCount,baseVertex,token,primitive,material;
};
// Bounded single-thread validation before publishing ANY draw argument.
// No partial visibility when a range or count is malformed. The output is
// independent storage, compatible with the existing Metal ICB encoder.
kernel void cs_main(device const Selected* ranges [[buffer(0)]],
                    device const uint* counters [[buffer(1)]],
                    device Command* commands [[buffer(2)]],
                    device uint* status [[buffer(3)]],
                    constant Params& p [[buffer(8)]],
                    uint tid [[thread_position_in_grid]]){
    if(tid!=0u)return;
    const uint produced=counters[0];
    bool failed=counters[1]!=0u||counters[3]!=0u||produced>p.selectionCapacity;
    for(uint i=0u;!failed&&i<produced;++i){
        Selected s=ranges[i];
        if(s.token!=p.token||s.primitive!=p.primitive||s.material!=p.material||
           s.reserved||!s.count||s.count%3u||
           s.localFirst>p.stagedCount||s.count>p.stagedCount-s.localFirst||
           s.first!=p.stagedFirst+s.localFirst)failed=true;
    }
    // The staged frontier must not contain duplicate node records or
    // overlapping index spans. Reject rather than issue repeated geometry.
    for(uint i=0u;!failed&&i<produced;++i)
        for(uint j=0u;j<i;++j){
            Selected a=ranges[i],b=ranges[j];
            if(a.node==b.node||(a.localFirst<b.localFirst+b.count&&
                b.localFirst<a.localFirst+a.count)){failed=true;break;}
        }
    for(uint i=0u;i<p.commandCapacity;++i){
        Command c={0u,0u,0u,0,0u};
        if(failed&&i==0u)c={p.fallbackCount,1u,p.fallbackFirst,int(p.baseVertex),0u};
        else if(!failed&&i<produced)c={ranges[i].count,1u,ranges[i].first,int(p.baseVertex),0u};
        commands[i]=c;
    }
    status[0]=failed?1u:0u;
}
)MSL");

// Borrowed output buffers; caller retains all leases through the last GPU
// consumer fence. The status word is diagnostic, not a draw admission gate.
class MetalIcbArguments {
public:
    MetalIcbArguments()=default;
    MetalIcbArguments(const MetalIcbArguments&)=delete;
    MetalIcbArguments& operator=(const MetalIcbArguments&)=delete;
    bool dispatch(gfx::Device& d,const GpuSelectionSubmission& selection,
        const MetalIcbArgumentParams& p,gfx::BufferHandle commands,gfx::BufferHandle status){
        using spatial::gpu_query_detail::bufferFits;
        if((owner_&&owner_!=&d)||d.info().backend!=gfx::Backend::Metal||
           !d.supportsCompute()||!d.gpuHealthy()||!d.gpuSubmissionFence()||
           !d.canUpdateSharedBuffers()||!selection.valid()||selection.indirect.valid()||
           !selection.spatialPrefilterApplied||selection.temporalApplied||
           selection.submittedInstances!=1||selection.frameSerial!=d.frameSerial()||
           !p.valid()||selection.capacity!=p.selectionCapacity||
           commands==status||commands==selection.ranges||commands==selection.counters||
           status==selection.ranges||status==selection.counters||
           selection.ranges==selection.counters||
           !bufferFits(d,selection.ranges,size_t(p.selectionCapacity)*sizeof(GpuSelectedCluster))||
           !bufferFits(d,selection.counters,sizeof(GpuSelectionCounters))||
           !bufferFits(d,commands,size_t(p.commandCapacity)*sizeof(gfx::DrawIndexedIndirectCommand))||
           !bufferFits(d,status,sizeof(uint32_t)))return false;
        owner_=&d;
        if(!pipeline_.valid())pipeline_=d.createCompute({kMetalIcbArgumentsMsl,nullptr,
            "STRATA Metal ICB argument validation"});
        if(!pipeline_.valid()||!d.beginCompute(pipeline_))return false;
        d.setComputeBuffer(0,selection.ranges);d.setComputeBuffer(1,selection.counters);
        d.setComputeBuffer(2,commands);d.setComputeBuffer(3,status);
        d.setComputeUniforms(&p,sizeof(p));
        const bool ok=d.dispatchChecked(1);d.endCompute();
        return ok&&d.gpuHealthy();
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        if(pipeline_.valid())d.destroyCompute(pipeline_);
        pipeline_={};owner_=nullptr;
    }
private:
    gfx::Device* owner_=nullptr;
    gfx::ComputeHandle pipeline_{};
};

} // namespace aiverse::render::strata
