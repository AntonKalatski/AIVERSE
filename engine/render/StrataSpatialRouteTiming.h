#pragma once
#include "StrataSpatialSnapshotGpu.h"
#include "engine/spatial/MortonMeasuredRoute.h"
#include <chrono>

namespace aiverse::render::strata {

// Diagnostic benchmark bridge. Host measures equivalent isolated calls,
// including CPU preparation, uploads, selector encode and GPU execution.
// Do not use overlapping/nested scopes or compare differing workloads.
class StrataSpatialRouteTiming {
public:
    using Key=spatial::MortonTimingKey;
    using Route=spatial::MortonCostRoute;
    using Clock=std::chrono::steady_clock;
    StrataSpatialRouteTiming()=default;
    StrataSpatialRouteTiming(const StrataSpatialRouteTiming&)=delete;
    StrataSpatialRouteTiming& operator=(const StrataSpatialRouteTiming&)=delete;

    bool prepare(gfx::Device& d,const Key& key,uint64_t frame) {
        if(owner_&&owner_!=&d)return false;
        owner_=&d;
        if(activeTag_)return false;
        if(d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !d.gpuHealthy()||!key.valid()||!frame||frame!=d.frameSerial()){
            reset(d);return false;
        }
        if(!(key==key_)||frame<frame_){reset(d);owner_=&d;}
        key_=key;frame_=frame;
        if(!policy_.prepare(key,frame))return false;
        auto& router=d.gpuScopeTimingRouter();
        router.poll(d);
        for(auto& p:pending_)if(p.tag){
            if(frame<p.frame||frame-p.frame>128){router.cancel(p.tag);p={};continue;}
            if(!d.gpuCompletedFence()||d.gpuCompletedFence()<p.fence)continue;
            if(auto sample=router.take(p.tag)){
                if(sample->valid)policy_.record(key_,p.route,p.frame,p.cpuMs,sample->milliseconds,
                    spatial::SpatialMeasurement::PhysicalGpuCompleted);
                p={};
            }
        }
        return true;
    }

    // Begin BEFORE CPU preparation. Finish even on failed dispatch.
    // If timing is unsupported, the host may still run an untimed trial.
    bool begin(gfx::Device& d) {
        if(owner_!=&d||activeTag_||!key_.valid()||frame_!=d.frameSerial()||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !d.gpuHealthy()||!d.gpuSubmissionFence())return false;
        bool free=false;for(const auto& p:pending_)if(!p.tag){free=true;break;}
        if(!free)return false;
        const auto start=Clock::now();
        const auto tag=d.gpuScopeTimingRouter().begin(d);
        if(!tag)return false;
        activeTag_=tag;activeFence_=d.gpuSubmissionFence();start_=start;
        return true;
    }
    void finish(gfx::Device& d,Route actual,bool accepted) {
        if(owner_!=&d||!activeTag_)return;
        d.endGpuScope();
        const double cpu=std::chrono::duration<double,std::milli>(Clock::now()-start_).count();
        const auto tag=activeTag_,fence=activeFence_;
        activeTag_=activeFence_=0;
        if(accepted&&d.info().executionKind==gfx::GpuExecutionKind::Physical&&
           d.gpuHealthy()&&frame_==d.frameSerial()&&fence==d.gpuSubmissionFence())
            for(auto& p:pending_)if(!p.tag){p={tag,fence,frame_,actual,cpu};return;}
        d.gpuScopeTimingRouter().cancel(tag);
    }
    void finishSpatial(gfx::Device& d,const GpuSelectionSubmission& result,bool accepted) {
        Route actual=Route::Legacy;
        const bool valid=accepted&&result.valid()&&result.spatialPrefilterApplied&&
            spatial::mortonCostRoute(result.spatialMaintenance,actual);
        finish(d,actual,valid);
    }
    bool prefer(Route actual,bool parity,bool admitted) {
        return policy_.prefer(actual,parity,admitted);
    }
    spatial::MortonRouteEstimate estimate(Route route)const{return policy_.estimate(route);}

    // Reset on source/device failure or before owner teardown. Never cancel
    // another subsystem's tickets; no direct raw timing drain.
    void reset(gfx::Device& d){
        if(owner_&&owner_!=&d)return;
        if(activeTag_){d.endGpuScope();d.gpuScopeTimingRouter().cancel(activeTag_);}
        for(auto& p:pending_)if(p.tag)d.gpuScopeTimingRouter().cancel(p.tag);
        activeTag_=activeFence_=0;pending_={};policy_.reset();key_={};frame_=0;owner_=nullptr;
    }
private:
    struct Pending{uint64_t tag=0,fence=0,frame=0;Route route=Route::Legacy;double cpuMs=0;};
    gfx::Device* owner_=nullptr;
    Key key_{};
    uint64_t frame_=0,activeTag_=0,activeFence_=0;
    Clock::time_point start_{};
    std::array<Pending,8> pending_{};
    spatial::MortonMeasuredRoute policy_;
};

} // namespace aiverse::render::strata
