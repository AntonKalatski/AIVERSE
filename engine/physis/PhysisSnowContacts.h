#pragma once
// Shared ECS pressure sample and sparse, persistent local snow imprints.
// No game, movement, renderer, or physics-scene dependency. Host supplies
// real contact normal loads and sampled covered areas at a completed tick.
#include "PhysisSnowContactKernel.h"
#include "../core/Archive.h"
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

namespace aiverse::physis {
enum class SnowContactTopology : uint8_t { Plane,Planet };
struct SnowContactSite {
    Entity column=kNullEntity;
    uint16_t u=0,v=0;
    bool operator==(const SnowContactSite&)const=default;
    bool operator<(const SnowContactSite& b)const noexcept{
        return std::tuple{column.packed(),v,u}<std::tuple{b.column.packed(),b.v,b.u};
    }
};
struct SnowLoadContact {
    SnowContactSite site{};
    uint64_t completedTick=0,normalLoadMilliN=0,coveredAreaCm2=0;
    bool active=false;
};
struct SnowContactTrack {
    SnowContactSite site{};
    SnowContactIndent indent{};
    bool operator==(const SnowContactTrack&)const=default;
};
struct SnowContactRemainder {
    Entity column=kNullEntity;
    uint64_t volume=0; // plane only: depth rounding remainder < parent area
};
struct SnowContactState {
    SnowContactConfig config{};
    SnowContactTopology topology=SnowContactTopology::Plane;
    uint64_t lastTick=0;
    std::vector<SnowContactTrack> tracks;
    std::vector<SnowContactRemainder> remainders;
};
inline bool validSnowContactSite(SnowContactSite site,const SnowContactConfig& c)noexcept{
    return site.column.valid()&&site.u<c.subdivisions&&site.v<c.subdivisions;
}
inline bool validSnowLoadContact(const SnowLoadContact& c,const SnowContactConfig& cfg)noexcept{
    return !c.active||(validSnowContactSite(c.site,cfg)&&c.coveredAreaCm2>0&&
        c.coveredAreaCm2<=snowMaxAreaCm2&&c.normalLoadMilliN<=snowContactMaxForceMilliN);
}
inline bool validSnowContactState(const SnowContactState& s)noexcept{
    if(!validSnowContactConfig(s.config)||
       (s.topology!=SnowContactTopology::Plane&&s.topology!=SnowContactTopology::Planet)||
       s.tracks.size()>snowContactMaxTracks||s.remainders.size()>snowContactMaxColumns||
       (s.topology==SnowContactTopology::Planet&&!s.remainders.empty()))return false;
    for(size_t i=0;i<s.tracks.size();++i){
        const auto& t=s.tracks[i];
        if(!validSnowContactSite(t.site,s.config)||!validSnowContactIndent(t.indent,s.config)||
           (!t.indent.depthRaw&&!t.indent.rateCarry)||
           (i&&!(s.tracks[i-1].site<t.site)))return false;
    }
    for(size_t i=0;i<s.remainders.size();++i){
        const auto& r=s.remainders[i];
        if(!r.column.valid()||!r.volume||r.volume>=snowMaxAreaCm2||
           (i&&s.remainders[i-1].column.packed()>=r.column.packed()))return false;
    }
    return true;
}
inline void io(Archive& a,SnowContactConfig& c){
    a(c.subdivisions,c.yieldPa,c.fullPa,c.indentationMmPerSecond,c.maxIndentationMm,c.fillPermille,c.tickRate);
}
inline void io(Archive& a,SnowContactSite& c){a(c.column,c.u,c.v);}
inline void io(Archive& a,SnowLoadContact& c){
    a(c.site,c.completedTick,c.normalLoadMilliN,c.coveredAreaCm2,c.active);
}
inline void io(Archive& a,SnowContactTrack& c){a(c.site,c.indent.depthRaw,c.indent.rateCarry);}
inline void io(Archive& a,SnowContactRemainder& c){a(c.column,c.volume);}
inline void io(Archive& a,SnowContactState& s){
    a(s.config,s.topology,s.lastTick);
    const auto tracks=a.count(s.tracks.size(),20);
    if(!a.ok()||tracks>snowContactMaxTracks){a.fail();return;}
    if(!a.writing())s.tracks.resize(tracks);
    for(auto& t:s.tracks)a(t);
    const auto remainders=a.count(s.remainders.size(),16);
    if(!a.ok()||remainders>snowContactMaxColumns){a.fail();return;}
    if(!a.writing())s.remainders.resize(remainders);
    for(auto& r:s.remainders)a(r);
    if(!validSnowContactState(s))a.fail();
}

struct SnowContactColumnInput {
    SnowContactBulk bulk{};
    uint32_t freshDepthRaw=0; // actual accepted fresh snowfall, not intensity
    bool active=true;
};
struct SnowContactColumnChange {
    Entity column=kNullEntity;
    uint64_t area=0,bulk=0,originalBulk=0;
};
struct SnowContactPlan {
    SnowContactState next;
    std::vector<SnowContactColumnChange> columns;
    uint32_t compactedBins=0;
};
namespace snow_contact_detail {
struct Work {
    SnowContactColumnInput input{};
    SnowContactBulk bulk{};
};
struct Load {uint64_t force=0,area=0;};
}
// Reader(Entity,SnowContactColumnInput&) resolves the existing authoritative
// column and current tick. No mutation during planning. Stale input samples
// are ignored; future samples and invalid current sites reject the batch.
// Dead old tracks are retired; a current contact to a dead column rejects.
// Inactive planar cells retain their old track and do not accept new load.
template<class Reader>
inline std::optional<SnowContactPlan> planSnowContactTick(
        const World& world,uint64_t tick,SnowContactTopology topology,Reader&& reader){
    const auto* old=world.resourceConst<SnowContactState>();
    if(!old||!validSnowContactState(*old)||old->topology!=topology||
       old->lastTick==UINT64_MAX||tick!=old->lastTick+1||
       world.countExisting<SnowLoadContact>()>snowContactMaxSamples)return {};
    const auto& cfg=old->config;
    SnowContactPlan out;out.next.config=cfg;out.next.topology=topology;out.next.lastTick=tick;
    std::map<uint64_t,snow_contact_detail::Work> columns;
    const auto column=[&](Entity e)->snow_contact_detail::Work*{
        if(!world.alive(e))return nullptr;
        if(auto it=columns.find(e.packed());it!=columns.end())return &it->second;
        if(columns.size()>=snowContactMaxColumns)return nullptr;
        SnowContactColumnInput value;
        if(!reader(e,value)||!value.bulk.area||value.bulk.area>snowMaxAreaCm2||
           value.bulk.minimum>value.bulk.bulk||
           value.bulk.bulk>value.bulk.area*uint64_t(200)*Fixed::kOne||
           value.freshDepthRaw>uint64_t(200)*Fixed::kOne)return nullptr;
        return &columns.emplace(e.packed(),snow_contact_detail::Work{value,value.bulk}).first->second;
    };
    for(const auto& r:old->remainders){
        if(!world.alive(r.column))continue;
        auto* w=column(r.column);
        if(!w||r.volume>=w->bulk.area)return {};
        w->bulk.bulk-=std::min(r.volume,w->bulk.bulk-w->bulk.minimum);
    }
    std::map<SnowContactSite,SnowContactIndent> tracks;
    for(const auto& t:old->tracks){
        if(!world.alive(t.site.column))continue;
        auto* w=column(t.site.column);
        if(!w)return {};
        if(!snowContactBinArea(w->bulk.area,cfg.subdivisions,t.site.u,t.site.v))return {};
        auto indent=t.indent;
        if(w->input.active)recoverSnowContactIndent(indent,w->bulk,w->input.freshDepthRaw,cfg);
        if(indent.depthRaw||indent.rateCarry)tracks.emplace(t.site,indent);
    }
    std::map<SnowContactSite,snow_contact_detail::Load> loads;
    bool valid=true;
    world.eachExistingConst<SnowLoadContact>([&](Entity e,const SnowLoadContact& c){
        if(!valid||!world.alive(e)||!c.active||c.completedTick<tick)return;
        if(c.completedTick!=tick||!validSnowLoadContact(c,cfg)){valid=false;return;}
        auto* w=column(c.site.column);
        if(!w){valid=false;return;}
        const auto bin=snowContactBinArea(w->bulk.area,cfg.subdivisions,c.site.u,c.site.v);
        if(!bin||c.coveredAreaCm2>bin){valid=false;return;}
        if(!w->input.active||!c.normalLoadMilliN)return;
        auto& sum=loads[c.site];
        sum.force=std::min(snowContactMaxForceMilliN,sum.force+c.normalLoadMilliN);
        sum.area=std::min(bin,sum.area+c.coveredAreaCm2);
    });
    if(!valid)return {};
    for(const auto& [site,load]:loads){
        auto& w=columns.at(site.column.packed());
        auto it=tracks.find(site);
        SnowContactIndent indent=it==tracks.end()?SnowContactIndent{}:it->second;
        const auto bin=snowContactBinArea(w.bulk.area,cfg.subdivisions,site.u,site.v);
        const auto loss=compactSnowContact(w.bulk,indent,bin,load.force,load.area,cfg);
        if(loss)++out.compactedBins;
        if(indent.depthRaw||indent.rateCarry)tracks.insert_or_assign(site,indent);
        else tracks.erase(site);
    }
    for(auto& [site,indent]:tracks){
        const auto& w=columns.at(site.column.packed());
        if(w.input.active){
            indent.depthRaw=std::min(indent.depthRaw,snowContactLocalLimit(w.bulk,cfg));
            if(!loads.contains(site)||!snowContactLocalLimit(w.bulk,cfg))indent.rateCarry=0;
        }
        if(indent.depthRaw||indent.rateCarry){
            if(out.next.tracks.size()>=snowContactMaxTracks)return {};
            out.next.tracks.push_back({site,indent});
        }
    }
    for(const auto& [packed,w]:columns){
        const auto e=Entity::fromPacked(packed);
        if(topology==SnowContactTopology::Plane){
            // Preserve a fractional *geometric* loss below the Q16 depth
            // quantum, never invent a second SWE/volume mass ledger.
            const uint64_t rounded=w.bulk.bulk/w.bulk.area+(w.bulk.bulk%w.bulk.area!=0);
            const uint64_t residual=rounded*w.bulk.area-w.bulk.bulk;
            if(residual)out.next.remainders.push_back({e,residual});
        }
        if(w.input.active&&w.bulk.bulk!=w.input.bulk.bulk)
            out.columns.push_back({e,w.bulk.area,w.bulk.bulk,w.input.bulk.bulk});
    }
    if(!validSnowContactState(out.next))return {};
    return out;
}

inline uint32_t snowTrackDepthRaw(const SnowContactState& s,SnowContactSite site)noexcept{
    const auto it=std::lower_bound(s.tracks.begin(),s.tracks.end(),site,
        [](const SnowContactTrack& t,const SnowContactSite& k){return t.site<k;});
    return it!=s.tracks.end()&&it->site==site?it->indent.depthRaw:0;
}
} // namespace aiverse::physis
