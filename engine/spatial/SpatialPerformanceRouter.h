#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::spatial {

enum class SpatialBackend : uint8_t {
    CpuFlat,CpuHash,CpuHierarchical,CpuBvh2,CpuBvh4,CpuBvh8,
    CpuPresentationFlat,CpuCompact,CpuTemporal,
    GpuFlat,GpuGrid,GpuWide,GpuCompact,GpuMorton,GpuTemporal,
    Count
};
enum class SpatialSemantics : uint8_t { IntegerAabb,FloatAabb,FloatFrustum };
enum class SpatialResidency : uint8_t { Cpu,Gpu,Both };
enum class SpatialMeasurement : uint8_t { CpuWall,PhysicalGpuCompleted,SoftwareGpu };
// Shared measurement-provenance gate. Compute completion on a software or
// unknown adapter is not physical GPU calibration, even if its timer works.
inline constexpr bool spatialMeasurementAdmissible(bool gpu,SpatialMeasurement source){
    return source==(gpu?SpatialMeasurement::PhysicalGpuCompleted:SpatialMeasurement::CpuWall);
}
// Shared relative-improvement rule; callers must supply comparable costs.
inline bool spatialMeasuredImprovement(double candidate,double baseline,double fraction){
    return std::isfinite(candidate)&&std::isfinite(baseline)&&std::isfinite(fraction)&&
        candidate>=0&&baseline>0&&fraction>=0&&fraction<1&&
        candidate<baseline*(1-fraction);
}
inline constexpr bool spatialGpu(SpatialBackend b){
    return b>=SpatialBackend::GpuFlat&&b<SpatialBackend::Count;
}
inline constexpr bool spatialCompatible(SpatialBackend b,SpatialSemantics s){
    if(b>=SpatialBackend::Count)return false;
    return s==SpatialSemantics::IntegerAabb ?
        b<=SpatialBackend::CpuBvh8 : b>=SpatialBackend::CpuPresentationFlat;
}

// No extrapolation across workload classes, devices or scene distributions.
// Caller chooses a stable nonzero workloadClass that separates distributions,
// query selectivity and cache warmth. Counts describe the complete batch.
struct SpatialWorkload {
    uint64_t platform=0,workloadClass=0;
    uint32_t objects=0,changed=0,queries=0;
    SpatialSemantics semantics=SpatialSemantics::FloatAabb;
    SpatialResidency input=SpatialResidency::Cpu,output=SpatialResidency::Cpu;
    bool rebuild=false;
    bool operator==(const SpatialWorkload&)const=default;
    bool valid()const{
        return platform&&workloadClass&&queries&&changed<=objects&&
            semantics<=SpatialSemantics::FloatFrustum&&input<=SpatialResidency::Both&&
            output<=SpatialResidency::Both;
    }
};

// Nonoverlapping critical-path phase costs for one complete batch, in us.
// The caller must not sum overlapping CPU and GPU work or use encode time
// as GPU completion time. switchUs is additional one-time transition cost,
// conservatively bounded across the source routes for this workload.
struct SpatialCostSample {
    double buildUs=0,updateUs=0,queryUs=0,compactUs=0,transferUs=0,syncUs=0,switchUs=0;
    double recurring()const{return buildUs+updateUs+queryUs+compactUs+transferUs+syncUs;}
    bool valid()const{
        for(double x:{buildUs,updateUs,queryUs,compactUs,transferUs,syncUs,switchUs})
            if(!std::isfinite(x)||x<0||x>1e12)return false;
        return recurring()>0;
    }
};
struct SpatialProfile {
    SpatialWorkload workload{};
    SpatialBackend backend=SpatialBackend::Count;
    uint64_t lastTick=0;
    uint32_t samples=0;
    double recurringUs=0,switchUs=0;
};
class SpatialCalibration {
    static constexpr size_t capacity_=128;
    std::vector<SpatialProfile> profiles_;
public:
    void clear(){profiles_.clear();}
    size_t size()const{return profiles_.size();}
    // Measurements are certified by their producer. Reject software GPU and
    // mismatched clocks; a GPU sample must represent completed physical work.
    bool record(const SpatialWorkload& workload,SpatialBackend backend,
                SpatialMeasurement source,const SpatialCostSample& sample,uint64_t tick,
                uint64_t maxGap=600){
        if(!workload.valid()||!spatialCompatible(backend,workload.semantics)||!sample.valid()||
           !tick||!spatialMeasurementAdmissible(spatialGpu(backend),source))
            return false;
        auto it=std::find_if(profiles_.begin(),profiles_.end(),[&](const auto& p){
            return p.backend==backend&&p.workload==workload;
        });
        if(it==profiles_.end()){
            if(profiles_.size()==capacity_){
                it=std::min_element(profiles_.begin(),profiles_.end(),[](const auto& a,const auto& b){
                    return a.lastTick<b.lastTick;
                });
                *it={workload,backend,tick,1,sample.recurring(),sample.switchUs};
            }else profiles_.push_back({workload,backend,tick,1,sample.recurring(),sample.switchUs});
            return true;
        }
        // A producer reports at most one observation per monotonic tick.
        if(tick<=it->lastTick)return false;
        // Do not revive a stale calibrated profile with one fresh sample.
        if(tick-it->lastTick>maxGap){
            *it={workload,backend,tick,1,sample.recurring(),sample.switchUs};
            return true;
        }
        constexpr double alpha=.25;
        it->recurringUs+=(sample.recurring()-it->recurringUs)*alpha;
        it->switchUs+=(sample.switchUs-it->switchUs)*alpha;
        it->lastTick=tick;
        if(it->samples<UINT32_MAX)++it->samples;
        return true;
    }
    // Borrowed pointer is valid only until the next calibration mutation.
    const SpatialProfile* find(const SpatialWorkload& w,SpatialBackend b,uint64_t now,
                               uint32_t minimumSamples,uint64_t maxAge)const{
        for(const auto& p:profiles_)
            if(p.backend==b&&p.workload==w&&p.samples>=minimumSamples&&
               now>=p.lastTick&&now-p.lastTick<=maxAge)return &p;
        return nullptr;
    }
};

// Peak budgets include scratch, retained history, output, overlapping old/new
// allocations during a route switch, and staging/transfer buffers. Costs are
// supplied by the actual resource owner, never inferred from node size alone.
struct SpatialCandidate {
    SpatialBackend backend=SpatialBackend::Count;
    bool supported=false,parityCertified=false,transferSupported=false;
    uint64_t peakCpuBytes=0,peakGpuBytes=0,logicalWork=0;
};
struct SpatialRoutePolicy {
    uint64_t maxCpuBytes=0,maxGpuBytes=0,maxWork=0;
    uint64_t minDwell=30,maxSampleAge=600;
    uint32_t minimumSamples=3,horizon=60;
    double minImprovement=.15;
    bool allowGpu=false,authoritative=false;
    SpatialBackend fallback=SpatialBackend::Count;
};
enum class SpatialRouteReason : uint8_t {
    NoSafeRoute,AuthoritativePinned,Uncalibrated,Dwell,Hysteresis,MeasuredSwitch,MeasuredKeep
};
struct SpatialRouteDecision {
    SpatialBackend backend=SpatialBackend::Count;
    SpatialRouteReason reason=SpatialRouteReason::NoSafeRoute;
    double estimatedUs=0;
    bool valid()const{return backend!=SpatialBackend::Count;}
};

// Pure planning; never changes the active backend. Caller reports current
// only after successful resource publication, and records switch tick then.
// Unknown/expired profiles cannot trigger a switch. No safe fallback means
// refusal, not an unsafe implicit route. Timing never drives lockstep logic.
inline SpatialRouteDecision chooseSpatialRoute(const SpatialWorkload& w,
        std::span<const SpatialCandidate> candidates,const SpatialCalibration& calibration,
        const SpatialRoutePolicy& policy,SpatialBackend current,uint64_t now,uint64_t lastSwitch){
    if(!w.valid()||!now||!policy.minimumSamples||!policy.horizon||
       !std::isfinite(policy.minImprovement)||policy.minImprovement<0||policy.minImprovement>=1)
        return {};
    auto eligible=[&](const SpatialCandidate& c){
        if(!spatialCompatible(c.backend,w.semantics)||!c.supported||!c.parityCertified||
           !c.transferSupported||c.peakCpuBytes>policy.maxCpuBytes||
           c.peakGpuBytes>policy.maxGpuBytes||c.logicalWork>policy.maxWork)return false;
        if(spatialGpu(c.backend)&&(!policy.allowGpu||policy.authoritative))return false;
        return true;
    };
    auto candidate=[&](SpatialBackend b)->const SpatialCandidate*{
        const SpatialCandidate* found=nullptr;
        for(const auto& c:candidates)if(c.backend==b){
            if(found)return nullptr; // ambiguous duplicate descriptor
            found=&c;
        }
        return found&&eligible(*found)?found:nullptr;
    };
    const auto* fallback=spatialGpu(policy.fallback)?nullptr:candidate(policy.fallback);
    if(policy.authoritative){
        if(!fallback||w.semantics!=SpatialSemantics::IntegerAabb||
           w.input==SpatialResidency::Gpu||w.output==SpatialResidency::Gpu)return {};
        return {fallback->backend,SpatialRouteReason::AuthoritativePinned,0};
    }
    const auto* base=candidate(current);
    if(!base)base=fallback;
    if(!base)return {};
    auto* baseline=calibration.find(w,base->backend,now,policy.minimumSamples,policy.maxSampleAge);
    // Expired/missing physical evidence cannot retain a GPU route. A CPU
    // fallback must also be admissible before any GPU candidate is selected.
    if(spatialGpu(base->backend)&&(!baseline||!fallback)){
        base=fallback;
        if(!base)return {};
        baseline=calibration.find(w,base->backend,now,policy.minimumSamples,policy.maxSampleAge);
    }
    if(!baseline)return {base->backend,SpatialRouteReason::Uncalibrated,0};
    auto result=SpatialRouteDecision{base->backend,SpatialRouteReason::MeasuredKeep,baseline->recurringUs};
    if(current==base->backend&&(now<lastSwitch||now-lastSwitch<policy.minDwell)){
        result.reason=SpatialRouteReason::Dwell;return result;
    }
    // Require a valid comparative baseline. Switch overhead is amortized
    // over a caller-specified conservative expected residency horizon.
    for(const auto& c:candidates){
        if(c.backend==base->backend||!candidate(c.backend)||(spatialGpu(c.backend)&&!fallback))continue;
        const auto* profile=calibration.find(w,c.backend,now,policy.minimumSamples,policy.maxSampleAge);
        if(!profile)continue;
        const double cost=profile->recurringUs+profile->switchUs/double(policy.horizon);
        if(cost<result.estimatedUs||(cost==result.estimatedUs&&c.backend<result.backend)){
            result={c.backend,SpatialRouteReason::MeasuredSwitch,cost};
        }
    }
    if(result.backend!=base->backend&&
       !spatialMeasuredImprovement(result.estimatedUs,baseline->recurringUs,policy.minImprovement))
        return {base->backend,SpatialRouteReason::Hysteresis,baseline->recurringUs};
    return result;
}

} // namespace aiverse::spatial
