#pragma once
#include "MortonSnapshotPolicy.h"
#include "SpatialPerformanceRouter.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace aiverse::spatial {

// Caller-owned workload identity. Change epoch on device, scene, camera,
// workload, selector settings or timing scope changes. Compare only
// equivalent workloads, not arbitrary samples from different passes.
struct MortonTimingKey {
    uint64_t workload=0,epoch=0;
    uint32_t count=0;
    bool valid()const{return workload&&epoch&&count&&count<=4096;}
    bool operator==(const MortonTimingKey&)const=default;
};

// Legacy baseline is separate from all maintenance routes.
enum class MortonCostRoute : uint8_t { Legacy, Rebuild, FullRefit, DirtyRefit, Reuse };
inline bool mortonCostRoute(MortonSnapshotRoute route,MortonCostRoute& out) {
    switch(route) {
    case MortonSnapshotRoute::Rebuild:out=MortonCostRoute::Rebuild;return true;
    case MortonSnapshotRoute::FullRefit:out=MortonCostRoute::FullRefit;return true;
    case MortonSnapshotRoute::DirtyRefit:out=MortonCostRoute::DirtyRefit;return true;
    case MortonSnapshotRoute::Reuse:out=MortonCostRoute::Reuse;return true;
    default:return false;
    }
}
struct MortonRouteEstimate {
    double cpuMs=0,gpuMs=0;
    uint32_t samples=0;
    uint64_t frame=0;
    bool fresh(uint64_t now)const{return samples&&now>=frame&&now-frame<=128;}
};
class MortonMeasuredRoute {
public:
    bool prepare(const MortonTimingKey& key,uint64_t frame) {
        if(!key.valid()||!frame){reset();return false;}
        if(!(key==key_)||frame<frame_)reset();
        key_=key;frame_=frame;
        return true;
    }
    void reset(){key_={};frame_=0;estimates_={};preferred_={};}
    bool record(const MortonTimingKey& key,MortonCostRoute route,uint64_t frame,
                double cpuMs,double gpuMs,SpatialMeasurement source) {
        const auto i=size_t(route);
        if(!spatialMeasurementAdmissible(true,source)||!key_.valid()||!(key==key_)||i>=estimates_.size()||!frame||
           frame>frame_||frame_-frame>128||
           !std::isfinite(cpuMs)||!std::isfinite(gpuMs)||cpuMs<0||gpuMs<=0||
           cpuMs>60000||gpuMs>60000)return false;
        auto& e=estimates_[i];
        if(frame<=e.frame)return false;
        if(!e.fresh(frame))e={};
        e.samples=std::min(32u,e.samples+1);
        const double weight=1.0/double(std::min(8u,e.samples));
        e.cpuMs+=(cpuMs-e.cpuMs)*weight;
        e.gpuMs+=(gpuMs-e.gpuMs)*weight;
        e.frame=frame;
        return true;
    }
    MortonRouteEstimate estimate(MortonCostRoute route)const {
        const auto i=size_t(route);
        return i<estimates_.size()&&estimates_[i].fresh(frame_)?estimates_[i]:MortonRouteEstimate{};
    }
    // CPU+GPU is a cost proxy, not frame wall time or FPS. Additionally
    // require neither side to regress more than 5%. Conservative default:
    // no evidence, stale evidence, no admission or no parity => legacy.
    // Diagnostic benchmark exploration remains an explicit host action.
    bool prefer(MortonCostRoute route,bool parity,bool admitted) {
        const auto i=size_t(route);
        if(i==0||i>=estimates_.size())return false;
        const auto baseline=estimate(MortonCostRoute::Legacy),candidate=estimate(route);
        if(!parity||!admitted||baseline.samples<3||candidate.samples<3||
           candidate.cpuMs>baseline.cpuMs*1.05||candidate.gpuMs>baseline.gpuMs*1.05) {
            preferred_[i]=false;return false;
        }
        const double improvement=preferred_[i]?0.05:0.15;
        preferred_[i]=spatialMeasuredImprovement(candidate.cpuMs+candidate.gpuMs,
            baseline.cpuMs+baseline.gpuMs,improvement);
        return preferred_[i];
    }
private:
    MortonTimingKey key_{};
    uint64_t frame_=0;
    std::array<MortonRouteEstimate,5> estimates_{};
    std::array<bool,5> preferred_{};
};

} // namespace aiverse::spatial
