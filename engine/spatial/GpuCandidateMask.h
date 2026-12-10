#pragma once
#include "GpuCandidateMaskTypes.h"
#include "GpuQuery.h"

namespace aiverse::spatial {
class GpuCandidateMask {
    gfx::Device* owner_=nullptr;
    gfx::ComputeHandle clear_{},mark_{};
public:
    GpuCandidateMask()=default;
    GpuCandidateMask(const GpuCandidateMask&)=delete;
    GpuCandidateMask& operator=(const GpuCandidateMask&)=delete;
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!GpuFlatQuery::supported(d))return false;
        if(clear_.valid()&&mark_.valid())return true;
        owner_=&d;
        clear_=gpu_query_detail::createKernel(d,gpu_query_detail::kResetMsl,
            gpu_query_detail::kResetGlsl,"SPATIUM candidate mask clear",1u);
        auto m=candidate_mask_detail::markSource(true),g=candidate_mask_detail::markSource(false);
        mark_=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM candidate mask mark",7u);
        if(!clear_.valid()||!mark_.valid()){shutdown(d);return false;}
        return true;
    }
    // Same-frame ordered compute; all inputs and output borrowed until
    // last consumer completes. False may leave partial GPU work queued.
    bool dispatch(gfx::Device& d,gfx::BufferHandle indices,gfx::BufferHandle counters,
                  gfx::BufferHandle mask,uint32_t count){
        if(owner_!=&d||!clear_.valid()||!mark_.valid()||!GpuFlatQuery::supported(d)||
           !d.frameSerial()||!count||count>kMaxGpuQueryEntries||
           indices==counters||indices==mask||counters==mask||
           !gpu_query_detail::bufferFits(d,indices,size_t(count)*4)||
           !gpu_query_detail::bufferFits(d,counters,sizeof(GpuQueryCounters))||
           !gpu_query_detail::bufferFits(d,mask,(size_t(count)+1)*4))return false;
        if(!d.beginCompute(clear_))return false;
        d.setComputeBuffer(0,mask);
        const uint32_t resetInfo[]={count+1,0,0,0};
        d.setComputeUniforms(resetInfo,sizeof resetInfo);
        const bool cleared=d.dispatchChecked(count+1);d.endCompute();
        if(!cleared||!d.beginCompute(mark_))return false;
        d.setComputeBuffer(0,indices);d.setComputeBuffer(1,counters);d.setComputeBuffer(2,mask);
        const uint32_t info[]={count,0,0,0};
        d.setComputeUniforms(info,sizeof info);
        const bool ok=d.dispatchChecked(count);d.endCompute();return ok;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        if(clear_.valid())d.destroyCompute(clear_);
        if(mark_.valid())d.destroyCompute(mark_);
        clear_={};mark_={};owner_=nullptr;
    }
};
} // namespace aiverse::spatial
