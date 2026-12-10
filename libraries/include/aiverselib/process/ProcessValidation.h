#pragma once
#include <aiverselib/process/ProcessOptimizer.h>

namespace aiverse::lib::process {
// Holdout is independent of the search's service seed domain. Demand is a
// fixed population with stochastic arrival displacement and peak compression.
struct HoldoutLimits {
    std::uint32_t repeats = 20;
    Time arrivalJitter = 0;
    std::uint32_t peakPermille = 2000;
};
struct HoldoutStats {
    std::uint32_t repeats=0, passed=0, completionFailures=0, waitFailures=0, groupFailures=0, elapsedFailures=0;
    std::uint32_t worstCompleted=0;
    std::int64_t completedAcrossRuns=0;
    Time meanWait=0, p95MeanWait=0, meanElapsed=0, worstGroupMeanWait=0;
    bool operator==(const HoldoutStats&) const = default;
};
struct HoldoutResult {
    HoldoutStats nominal, peak;
    bool operator==(const HoldoutResult&) const = default;
};
inline void validateHoldout(const Scenario& s,const OptimizeLimits& limits,const HoldoutLimits& h) {
    if (s.jobs.empty() || !h.repeats || h.repeats>100 || h.arrivalJitter<0 || h.arrivalJitter>maxTime ||
        h.peakPermille<1000 || h.peakPermille>4000 || limits.minCompleted>s.jobs.size() ||
        limits.maxMeanWait<0 || limits.maxMeanWait>maxTime || limits.maxGroupMeanWait<0 || limits.maxGroupMeanWait>maxTime ||
        limits.maxMeanElapsed<0 || limits.maxMeanElapsed>maxTime)
        throw std::invalid_argument("holdout limits");
    if (validate(s)+s.jobs.size()+s.pools.size()>1000000/h.repeats)
        throw std::invalid_argument("holdout simulation budget");
}
inline Scenario holdoutDemand(const Scenario& base,const HoldoutLimits& h,std::uint64_t arrivalSeed,bool peak) {
    if (base.horizon<=0 || base.horizon>maxTime || h.arrivalJitter<0 || h.arrivalJitter>maxTime ||
        h.peakPermille<1000 || h.peakPermille>4000) throw std::invalid_argument("holdout demand limits");
    Scenario s=base;
    Time origin=base.horizon;
    for (const auto& j:base.jobs) origin=std::min(origin,j.arrival);
    for (auto& j:s.jobs) {
        algorithms::Pcg32 rng(algorithms::deriveSeed(arrivalSeed,1,j.id));
        const auto displacement=h.arrivalJitter ? Time(*rng.below(std::uint64_t(2*h.arrivalJitter+1)))-h.arrivalJitter : 0;
        const auto shifted=std::clamp(j.arrival+displacement,Time(0),base.horizon-1);
        j.arrival=peak ? origin+(shifted-origin)*1000/h.peakPermille : shifted;
    }
    return s;
}
inline HoldoutResult validateCandidate(const Scenario& selected,const OptimizeLimits& limits,const HoldoutLimits& h) {
    validateHoldout(selected,limits,h);
    auto evaluate=[&](bool peak) {
        HoldoutStats out; out.repeats=h.repeats; out.worstCompleted=static_cast<std::uint32_t>(selected.jobs.size());
        Time totalWait=0,totalElapsed=0;
        std::vector<Time> means;
        const auto count=static_cast<Time>(selected.jobs.size());
        for (std::uint32_t r=0;r<h.repeats;++r) {
            // Different domains than training (0), paired across candidates and regimes.
            const auto demandSeed=algorithms::deriveSeed(limits.seed,0x484f4c44415252ULL,r);
            const auto serviceSeed=algorithms::deriveSeed(limits.seed,0x484f4c44535256ULL,r);
            const auto demand=holdoutDemand(selected,h,demandSeed,peak);
            const auto result=run(demand,serviceSeed);
            std::map<Id,Time> arrivals;
            for (const auto& j:demand.jobs) arrivals.emplace(j.id,j.arrival);
            std::map<std::uint32_t,std::pair<Time,Time>> groups;
            Time wait=0,elapsed=0,groupWorst=0;
            for (const auto& j:result.jobs) {
                wait+=j.observedWait;
                elapsed+=(j.state==State::completed?j.completedAt:demand.horizon)-arrivals.at(j.id);
                auto& g=groups[j.priority]; g.first+=j.observedWait; ++g.second;
            }
            for (const auto& [priority,g]:groups)
                groupWorst=std::max(groupWorst,(g.first+g.second-1)/g.second);
            const auto meanWait=(wait+count-1)/count, meanElapsed=(elapsed+count-1)/count;
            const bool c=result.completed<limits.minCompleted,w=meanWait>limits.maxMeanWait,
                       g=groupWorst>limits.maxGroupMeanWait,e=meanElapsed>limits.maxMeanElapsed;
            out.completionFailures+=c; out.waitFailures+=w; out.groupFailures+=g; out.elapsedFailures+=e;
            if (!(c||w||g||e)) ++out.passed;
            out.worstCompleted=std::min(out.worstCompleted,result.completed);
            out.completedAcrossRuns+=result.completed;
            out.worstGroupMeanWait=std::max(out.worstGroupMeanWait,groupWorst);
            means.push_back(meanWait); totalWait+=wait; totalElapsed+=elapsed;
        }
        const auto samples=count*h.repeats;
        out.meanWait=(totalWait+samples-1)/samples;
        out.meanElapsed=(totalElapsed+samples-1)/samples;
        std::sort(means.begin(),means.end());
        out.p95MeanWait=means[(h.repeats*95+99)/100-1];
        return out;
    };
    return {evaluate(false),evaluate(true)};
}
inline Scenario selectedScenario(Scenario base,const std::vector<PoolChoices>& choices,const RankedOption& ranked) {
    if (ranked.selection.size()!=choices.size()) throw std::invalid_argument("incomplete holdout selection");
    std::set<Id> seen;
    for (const auto& [pool,id]:ranked.selection) {
        const auto d=std::find_if(choices.begin(),choices.end(),[&](const auto& v){return v.pool==pool;});
        const auto p=std::find_if(base.pools.begin(),base.pools.end(),[&](const auto& v){return v.id==pool;});
        if (d==choices.end() || p==base.pools.end() || !seen.insert(pool).second)
            throw std::invalid_argument("invalid holdout selection");
        const auto option=std::find_if(d->options.begin(),d->options.end(),[&](const auto& v){return v.id==id;});
        if (option==d->options.end() || option->pool.id!=pool) throw std::invalid_argument("unknown holdout option");
        *p=option->pool;
    }
    validate(base); return base;
}
} // namespace aiverse::lib::process
