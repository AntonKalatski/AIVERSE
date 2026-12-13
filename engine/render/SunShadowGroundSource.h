// Generic immutable mesh publication and complete-cell occupancy check.
// Camera visibility is not proof of a complete caster domain.
#pragma once
#include "SunShadowProjection.h"
#include <atomic>
#include <limits>
#include <span>

namespace aiverse::render {
inline uint64_t nextSunVsmGroundMeshGeneration()noexcept{
    static std::atomic<uint64_t> next{1};
    auto n=next.load(std::memory_order_relaxed);
    while(n!=std::numeric_limits<uint64_t>::max()){
        if(next.compare_exchange_weak(n,n+1,std::memory_order_relaxed))return n;
    }
    return 0;
}
// Unbuilt empty chunks are harmless only when they have no stale meshes.
// Every occupied chunk needs a successful current publication.
inline bool sunVsmGroundChunkComplete(bool occupied,bool dirty,bool rock,
        bool decorations,uint64_t generation)noexcept{
    if(occupied)return !dirty&&rock&&generation!=0;
    return !rock&&!decorations;
}
inline bool sunVsmGroundMemoryMatches(std::span<const uint8_t> authored,
        std::span<const uint8_t> memory,size_t count)noexcept{
    return authored.size()==count&&memory.size()==count&&
        std::equal(authored.begin(),authored.end(),memory.begin());
}
} // namespace aiverse::render
