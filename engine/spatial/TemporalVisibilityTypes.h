#pragma once
#include "GpuQueryTypes.h"
#include "SpatialSimd.h"
#include <bit>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// A cache is scoped to one world, view and pass. Epochs change on topology,
// origin, predicate policy or per-object version rollover. A camera cut may
// advance policyEpoch even if the numerical query is unchanged.
struct TemporalVisibilityKey {
    uint64_t world=0,view=0,pass=0,topology=0,originEpoch=0,policyEpoch=0,versionEpoch=0;
    bool operator==(const TemporalVisibilityKey&)const=default;
    bool valid()const{return world&&view&&topology&&originEpoch&&policyEpoch&&versionEpoch;}
};
struct TemporalVisibilityStamp {
    TemporalVisibilityKey key{};
    uint64_t revision=0,previousRevision=0;
    bool valid()const{return key.valid()&&revision&&previousRevision<revision;}
};
enum class TemporalVisibilityRoute { Full, Refresh, Reuse };

inline bool sameVisibilityFloat(float a,float b) noexcept {
    return std::bit_cast<uint32_t>(a)==std::bit_cast<uint32_t>(b);
}
inline bool sameVisibilityQuery(const GpuQueryParams& a,const GpuQueryParams& b) noexcept {
    if(a.info!=b.info)return false;
    if(a.info[1]==uint32_t(QueryMode::Aabb)){
        for(size_t i=0;i<3;++i)
            if(!sameVisibilityFloat(a.box.lo[i],b.box.lo[i])||
               !sameVisibilityFloat(a.box.hi[i],b.box.hi[i]))return false;
    }else{
        for(uint32_t p=0;p<a.info[2]&&p<6;++p)
            for(size_t i=0;i<4;++i)
                if(!sameVisibilityFloat(a.planes[p][i],b.planes[p][i]))return false;
    }
    return true;
}
inline TemporalVisibilityRoute chooseTemporalVisibility(
    bool warm,const TemporalVisibilityStamp& previous,const GpuQueryParams& oldQuery,
    const TemporalVisibilityStamp& next,const GpuQueryParams& query) noexcept {
    if(!warm||previous.key!=next.key||!sameVisibilityQuery(oldQuery,query))
        return TemporalVisibilityRoute::Full;
    if(next.revision==previous.revision)return TemporalVisibilityRoute::Reuse;
    if(next.revision>previous.revision&&next.previousRevision==previous.revision)
        return TemporalVisibilityRoute::Refresh;
    return TemporalVisibilityRoute::Full;
}

// The scene certifies ordinal identity and a version for each input object.
// Every changed XYZ AABB must acquire a different version; version values
// cannot be reused within versionEpoch. Equal scene revisions mean immutable
// bounds and versions. Missing history/revision gaps, rollback, changed query
// or epochs force a cold evaluation. This is frustum/AABB only, not HZB.
inline constexpr uint32_t kTemporalVisible=1u,kTemporalInvalid=2u,kTemporalTested=4u;
struct alignas(8) TemporalVisibilityEntry {uint32_t version=0,bits=0;};
static_assert(sizeof(TemporalVisibilityEntry)==8);
struct TemporalVisibilityStats {
    TemporalVisibilityRoute route=TemporalVisibilityRoute::Full;
    uint32_t tested=0,visible=0,invalid=0;
};

class TemporalVisibilityCpu {
    bool warm_=false;
    TemporalVisibilityStamp stamp_{};
    GpuQueryParams query_{};
    std::vector<TemporalVisibilityEntry> state_;
    std::vector<uint32_t> visible_;
    std::vector<uint8_t> flags_;
    uint32_t invalid_=0;
public:
    void invalidate() noexcept {warm_=false;}
    const std::vector<uint32_t>& visible()const noexcept{return visible_;}
    bool valid()const noexcept{return warm_;}
    TemporalVisibilityStats update(std::span<const GpuBounds> bounds,
        std::span<const uint32_t> versions,const TemporalVisibilityStamp& stamp,
        const GpuQueryParams& query){
        if(!stamp.valid()||!validGpuQuery(query)||bounds.size()!=query.info[0]||
           versions.size()!=bounds.size())
            throw std::invalid_argument("invalid temporal visibility input");
        const auto route=chooseTemporalVisibility(warm_,stamp_,query_,stamp,query);
        if(route==TemporalVisibilityRoute::Reuse)
            return {route,0,uint32_t(visible_.size()),invalid_};
        std::vector<uint32_t> result;
        result.reserve(bounds.size());
        state_.resize(bounds.size());
        uint32_t tested=0,invalid=0;
        if(route==TemporalVisibilityRoute::Full){
            // Full refresh: one SIMD batch (docs/simd.md); same bits as the per-item oracle below.
            flags_.resize(bounds.size());
            spatialQueryFlags(bounds,query,flags_);
            for(uint32_t i=0;i<bounds.size();++i){
                const uint8_t f=flags_[i];
                state_[i]={versions[i],((f&kSpatialQueryVisible)?kTemporalVisible:0u)|
                                       ((f&kSpatialQueryInvalid)?kTemporalInvalid:0u)};
            }
            tested=uint32_t(bounds.size());
        }
        for(uint32_t i=0;i<bounds.size();++i){
            auto& e=state_[i];
            if(route!=TemporalVisibilityRoute::Full&&e.version!=versions[i]){
                const bool valid=validGpuBounds(bounds[i]);
                e={versions[i],(!valid||gpuQueryVisible(bounds[i],query)?kTemporalVisible:0u)|
                                (!valid?kTemporalInvalid:0u)};
                ++tested;
            }
            if(e.bits&kTemporalVisible)result.push_back(i);
            if(e.bits&kTemporalInvalid)++invalid;
        }
        visible_.swap(result);invalid_=invalid;
        stamp_=stamp;query_=query;warm_=true;
        return {route,tested,uint32_t(visible_.size()),invalid};
    }
};

} // namespace aiverse::spatial
