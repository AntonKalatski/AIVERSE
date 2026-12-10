#pragma once
#include <aiverselib/process/ProcessSimulation.h>
#include <limits>

namespace aiverse::lib::process {
// Exact bounded enumeration of explicitly supplied resource alternatives.
// Cost is a caller-defined integer for the complete scenario horizon, not payroll.
struct PoolOption { Id id; Pool pool; std::int64_t cost; };
struct PoolChoices { Id pool; std::vector<PoolOption> options; };
enum class Objective { lowestCost, lowestWait, lowestElapsed };
struct OptimizeLimits {
    std::int64_t budget = 0, fixedCost = 0;
    std::uint32_t minCompleted = 0;
    Time maxMeanWait = maxTime, maxGroupMeanWait = maxTime;
    std::uint32_t repeats = 1, top = 5;
    std::uint64_t seed = 0;
    Objective objective = Objective::lowestCost;
    Time maxMeanElapsed = maxTime;
};
struct RankedOption {
    std::vector<std::pair<Id,Id>> selection;
    std::int64_t cost = 0, completedAcrossRuns = 0;
    std::uint32_t worstCompleted = 0;
    Time meanWait = 0, worstMeanWait = 0, worstGroupMeanWait = 0;
    Time meanElapsed = 0, worstMeanElapsed = 0;
    bool operator==(const RankedOption&) const = default;
};
struct Optimization {
    std::size_t combinations = 0, evaluated = 0, overBudget = 0, infeasible = 0, feasible = 0;
    std::vector<RankedOption> ranked;
    bool operator==(const Optimization&) const = default;
};
inline bool rankLess(const RankedOption& a, const RankedOption& b, Objective objective) {
    if (objective==Objective::lowestCost && a.cost!=b.cost) return a.cost<b.cost;
    if (objective==Objective::lowestElapsed && a.meanElapsed!=b.meanElapsed) return a.meanElapsed<b.meanElapsed;
    if (a.meanWait!=b.meanWait) return a.meanWait<b.meanWait;
    if (a.completedAcrossRuns!=b.completedAcrossRuns) return a.completedAcrossRuns>b.completedAcrossRuns;
    if (a.cost!=b.cost) return a.cost<b.cost;
    return a.selection<b.selection;
}
inline Optimization optimize(const Scenario& base, std::vector<PoolChoices> choices, const OptimizeLimits& limits) {
    constexpr std::int64_t maxCost = 1000000000000LL;
    const auto baseWork = validate(base);
    if (base.jobs.empty() || choices.empty() || choices.size() > 8 || limits.budget < 0 || limits.budget > maxCost ||
        limits.fixedCost < 0 || limits.fixedCost > maxCost || limits.minCompleted > base.jobs.size() ||
        limits.maxMeanWait < 0 || limits.maxMeanWait > maxTime || limits.maxGroupMeanWait < 0 || limits.maxGroupMeanWait > maxTime ||
        limits.maxMeanElapsed < 0 || limits.maxMeanElapsed > maxTime ||
        !limits.repeats || limits.repeats > 100 || !limits.top || limits.top > 20 ||
        (limits.objective != Objective::lowestCost && limits.objective != Objective::lowestWait && limits.objective != Objective::lowestElapsed))
        throw std::invalid_argument("optimizer limits");
    std::sort(choices.begin(),choices.end(),[](const auto& a,const auto& b){return a.pool<b.pool;});
    std::map<Id,std::size_t> index;
    for (std::size_t i=0;i<base.pools.size();++i) index.emplace(base.pools[i].id,i);
    std::size_t combinations=1, work=baseWork+base.jobs.size()+base.pools.size();
    Id previous=0;
    for (auto& dimension : choices) {
        if (dimension.pool==previous || !index.contains(dimension.pool) || dimension.options.empty() || dimension.options.size()>32)
            throw std::invalid_argument("invalid optimizer dimension");
        previous=dimension.pool;
        if (combinations > 512/dimension.options.size()) throw std::invalid_argument("optimizer combination budget");
        combinations*=dimension.options.size();
        std::sort(dimension.options.begin(),dimension.options.end(),[](const auto& a,const auto& b){return a.id<b.id;});
        Id last=0;
        std::size_t maxCalendar=0;
        for (const auto& option : dimension.options) {
            if (!option.id || option.id==last || option.pool.id!=dimension.pool || option.cost<0 || option.cost>maxCost ||
                !option.pool.capacity || option.pool.capacity>100000 || option.pool.calendar.size()>1024)
                throw std::invalid_argument("invalid optimizer option");
            last=option.id;
            Time at=-1;
            for (const auto& c : option.pool.calendar) {
                if (c.at<=at || c.at<0 || c.at>=base.horizon || c.capacity>option.pool.capacity)
                    throw std::invalid_argument("invalid optimizer calendar");
                at=c.at;
            }
            maxCalendar=std::max(maxCalendar,option.pool.calendar.size());
        }
        work+=maxCalendar; // conservative upper bound: includes replaced baseline calendars too
    }
    if (work>2000000/combinations/limits.repeats) throw std::invalid_argument("optimizer simulation budget");
    Optimization out;
    out.combinations=combinations;
    Scenario scenario=base;
    std::map<Id,Time> arrivals;
    for (const auto& j:base.jobs) arrivals.emplace(j.id,j.arrival);
    std::vector<std::size_t> digits(choices.size(),0);
    for (std::size_t k=0;k<combinations;++k) {
        RankedOption candidate;
        candidate.cost=limits.fixedCost;
        candidate.worstCompleted=static_cast<std::uint32_t>(base.jobs.size());
        for (std::size_t i=0;i<choices.size();++i) {
            const auto& d=choices[i];
            const auto& option=d.options[digits[i]];
            candidate.cost+=option.cost;
            candidate.selection.emplace_back(d.pool,option.id);
            scenario.pools[index.at(d.pool)]=option.pool;
        }
        if (candidate.cost>limits.budget) ++out.overBudget;
        else {
            ++out.evaluated;
            Time allWait=0, allElapsed=0;
            for (std::uint32_t r=0;r<limits.repeats;++r) {
                const auto result=run(scenario,algorithms::deriveSeed(limits.seed,0,r));
                candidate.completedAcrossRuns+=result.completed;
                candidate.worstCompleted=std::min(candidate.worstCompleted,result.completed);
                std::map<std::uint32_t,std::pair<Time,std::int64_t>> groups;
                Time sum=0, elapsed=0;
                for (const auto& job:result.jobs) {
                    sum+=job.observedWait;
                    elapsed+=(job.state==State::completed?job.completedAt:base.horizon)-arrivals.at(job.id);
                    auto& g=groups[job.priority]; g.first+=job.observedWait; ++g.second;
                }
                const auto count=static_cast<Time>(result.jobs.size());
                allWait+=sum;
                allElapsed+=elapsed;
                candidate.worstMeanElapsed=std::max(candidate.worstMeanElapsed,(elapsed+count-1)/count);
                candidate.worstMeanWait=std::max(candidate.worstMeanWait,(sum+count-1)/count);
                for (const auto& [priority,g]:groups)
                    candidate.worstGroupMeanWait=std::max(candidate.worstGroupMeanWait,(g.first+g.second-1)/g.second);
            }
            const auto count=static_cast<Time>(base.jobs.size())*limits.repeats;
            candidate.meanWait=(allWait+count-1)/count;
            candidate.meanElapsed=(allElapsed+count-1)/count;
            if (candidate.worstCompleted<limits.minCompleted || candidate.worstMeanWait>limits.maxMeanWait ||
                candidate.worstGroupMeanWait>limits.maxGroupMeanWait || candidate.worstMeanElapsed>limits.maxMeanElapsed) ++out.infeasible;
            else { ++out.feasible; out.ranked.push_back(std::move(candidate)); }
        }
        for (std::size_t i=digits.size();i>0;--i) {
            if (++digits[i-1]<choices[i-1].options.size()) break;
            digits[i-1]=0;
        }
    }
    std::sort(out.ranked.begin(),out.ranked.end(),[&](const auto& a,const auto& b){
        return rankLess(a,b,limits.objective);
    });
    if (out.ranked.size()>limits.top) out.ranked.resize(limits.top);
    return out;
}
} // namespace aiverse::lib::process
