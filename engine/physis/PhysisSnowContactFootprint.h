#pragma once
// Explicit footprint rasterization for any load producer: a foot, tyre,
// crawler pad or arbitrary supported object. The owner resolves real
// contact geometry and splits charts/cells; this code never invents a
// contact from a transform, velocity, camera or visual particle.
#include "PhysisSnowContacts.h"
#include <span>

namespace aiverse::physis {
struct SnowContactRectangle {
    Entity column=kNullEntity;
    // Half-open local normalized cell rectangle, Q16 [0,1].
    // This is a uniform-pressure chart footprint, not an oriented mesh.
    uint32_t u0=0,v0=0,u1=0,v1=0;
    uint64_t normalLoadMilliN=0;
};
constexpr size_t snowContactMaxFootprintBins=256;
inline std::optional<std::vector<SnowLoadContact>> rasterizeSnowContactRectangle(
        const SnowContactRectangle& rect,uint64_t parentAreaCm2,uint64_t tick,
        const SnowContactConfig& c){
    constexpr uint64_t one=kQ16One;
    if(!validSnowContactConfig(c)||!rect.column.valid()||rect.u0>=rect.u1||rect.v0>=rect.v1||
       rect.u1>one||rect.v1>one||!rect.normalLoadMilliN||
       rect.normalLoadMilliN>snowContactMaxForceMilliN||
       parentAreaCm2>snowMaxAreaCm2||parentAreaCm2<uint64_t(c.subdivisions)*c.subdivisions)return {};
    const uint64_t n=c.subdivisions;
    const uint64_t u0=uint64_t(rect.u0)*n,v0=uint64_t(rect.v0)*n;
    const uint64_t u1=uint64_t(rect.u1)*n,v1=uint64_t(rect.v1)*n;
    const uint64_t x0=u0/one,y0=v0/one,x1=(u1+one-1)/one,y1=(v1+one-1)/one;
    if((x1-x0)*(y1-y0)>snowContactMaxFootprintBins)return {};
    std::vector<SnowLoadContact> out;out.reserve(size_t((x1-x0)*(y1-y0)));
    uint64_t totalArea=0;
    for(uint64_t y=y0;y<y1;++y)for(uint64_t x=x0;x<x1;++x){
        const auto dx=std::min(u1,(x+1)*one)-std::max(u0,x*one);
        const auto dy=std::min(v1,(y+1)*one)-std::max(v0,y*one);
        const auto bin=snowContactBinArea(parentAreaCm2,c.subdivisions,uint32_t(x),uint32_t(y));
        const auto area=snowVolumeProportion(bin,dx*dy,one*one);
        if(!area)continue; // sub-square-centimetre coverage is unresolved
        totalArea+=area;
        out.push_back({{rect.column,uint16_t(x),uint16_t(y)},tick,0,area,true});
    }
    if(!totalArea)return {};
    // Prefix differences conserve the supplied normal load exactly despite
    // integer rounding. Stable row-major order; no arbitrary load per bin.
    uint64_t prefix=0,assigned=0;
    for(auto& load:out){
        prefix+=load.coveredAreaCm2;
        const auto cumulative=snowVolumeProportion(rect.normalLoadMilliN,prefix,totalArea);
        load.normalLoadMilliN=cumulative-assigned;assigned=cumulative;
    }
    return out;
}

// Commit a complete producer batch into preallocated ECS sample entities.
// The caller owns slot lifetime and schedules this after actual contacts,
// before the snow contact system. Unused slots become inactive. One call
// per producer; never share slot ownership between different producers.
inline bool publishSnowContactSamples(World& world,uint64_t tick,
        std::span<const Entity> slots,std::span<const SnowLoadContact> loads){
    const auto* state=world.resourceConst<SnowContactState>();
    if(!state||!validSnowContactConfig(state->config)||state->lastTick==UINT64_MAX||
       tick!=state->lastTick+1||loads.size()>slots.size()||slots.size()>snowContactMaxSamples)return false;
    std::set<uint64_t> unique;
    for(Entity e:slots)
        if(!world.alive(e)||!world.has<SnowLoadContact>(e)||!unique.insert(e.packed()).second)return false;
    for(const auto& load:loads)
        if(!load.active||load.completedTick!=tick||!validSnowLoadContact(load,state->config)||
           !world.alive(load.site.column))return false;
    // All value writes target existing components; no structural churn or
    // whole-World copy per individual foot/wheel. Caller holds its ECS
    // serial producer barrier. The later snow pass validates actual bins.
    if(!slots.empty()&&!world.prepareExistingWrite<SnowLoadContact>())return false;
    for(size_t i=0;i<slots.size();++i)
        world.get<SnowLoadContact>(slots[i])=i<loads.size()?loads[i]:SnowLoadContact{};
    return true;
}
} // namespace aiverse::physis
