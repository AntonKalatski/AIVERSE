#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aiverse::render::strata {

inline constexpr uint32_t kMetalIcbMaxRoster=16;
inline constexpr uint32_t kMetalIcbInvalidItem=UINT32_MAX;

// A bounded immutable per-pass reservation mask. Ordinary batching may
// never begin at or cross a reserved item; the individual route owns it.
struct MetalIcbReservations {
    uint32_t mask=0;
    bool reserve(uint32_t item){
        if(item>=kMetalIcbMaxRoster)return false;
        const uint32_t bit=uint32_t(1)<<item;
        if(mask&bit)return false;
        mask|=bit;return true;
    }
    bool contains(uint32_t item)const{
        return item<kMetalIcbMaxRoster&&(mask&(uint32_t(1)<<item));
    }
    bool canGroup(uint32_t first,uint32_t candidate)const{
        return !contains(first)&&!contains(candidate);
    }
};

// Borrowed identities, never retained by these pure admission predicates.
struct MetalIcbRosterEntry {
    const void* source=nullptr;
    const float* world=nullptr;
};
struct MetalIcbRequestKey {
    uint32_t item=kMetalIcbInvalidItem;
    const void* probe=nullptr;
    uint32_t token=0;
};

// Exact renderer-space transform bytes are part of the selection receipt.
// A coincident original draw cannot be uniquely identified by this tier.
template<class EntryAt>
uint32_t uniqueMetalIcbItem(std::size_t count,const void* source,
    const float (&world)[16],EntryAt entryAt){
    if(!source||!count||count>kMetalIcbMaxRoster)return kMetalIcbInvalidItem;
    for(float v:world)if(!std::isfinite(v))return kMetalIcbInvalidItem;
    uint32_t match=kMetalIcbInvalidItem;
    for(uint32_t i=0;i<count;++i){
        const MetalIcbRosterEntry entry=entryAt(i);
        if(entry.source!=source||!entry.world||std::memcmp(world,entry.world,sizeof(world)))continue;
        if(match!=kMetalIcbInvalidItem)return kMetalIcbInvalidItem;
        match=i;
    }
    return match;
}

// One original item, one probe, one stable instance token per request.
// Existing entries belong to this same bounded roster and frame.
template<class KeyAt>
bool canQueueMetalIcbKey(std::size_t rosterSize,std::size_t queued,
    MetalIcbRequestKey key,KeyAt keyAt){
    if(!rosterSize||rosterSize>kMetalIcbMaxRoster||queued>=rosterSize||
       key.item>=rosterSize||!key.probe||!key.token)return false;
    for(std::size_t i=0;i<queued;++i){
        const MetalIcbRequestKey old=keyAt(i);
        if(old.item==key.item||old.probe==key.probe||old.token==key.token)return false;
    }
    return true;
}

} // namespace aiverse::render::strata
