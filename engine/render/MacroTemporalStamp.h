#pragma once
// Frame-local CPU fingerprint of actually encoded MACRO colour members.
// Not a pixel/object identity buffer, and not a GPU visibility result.
// PRISMA alone owns the persistent per-view HDR history.
#include <bit>
#include "engine/core/HashPrimitives.h"
#include <cmath>
#include <cstdint>

namespace aiverse::render::macro {
inline uint64_t temporalMix(uint64_t x) noexcept { return splitMix64Finalize(x); }
struct TemporalMemberHash {
    uint64_t value=0x6d6163726f74656dull;
    bool valid=true;
    void add(uint64_t v) noexcept {value=temporalMix(value^temporalMix(v));}
    void addFloat(float v) noexcept {
        if(!std::isfinite(v))valid=false;
        add(v==0.f?0u:std::bit_cast<uint32_t>(v));
    }
};
struct TemporalStamp {
    uint64_t sum=0,second=0,count=0,depthMembers=0;
    bool uncertain=false;
    // Actual analytical graph submissions, NOT a material opt-in or mode 3.
    // Their footprint/angle/solver fallback can change with the view even
    // when the same graph and rigid pose are unchanged. Keep current-only.
    uint64_t surfaceGraphMembers=0;
    void append(const TemporalMemberHash& member,bool depth,bool unknown=false,bool graph=false) noexcept {
        ++count;depthMembers+=depth?1u:0u;surfaceGraphMembers+=graph?1u:0u;
        sum+=temporalMix(member.value);
        second+=temporalMix(member.value^0x9e3779b97f4a7c15ull);
        uncertain|=unknown||!member.valid;
    }
    bool involved()const noexcept{return count!=0||uncertain||surfaceGraphMembers!=0;}
    bool operator==(const TemporalStamp&)const=default;
};
// Order-independent multiset fingerprint, not collision-free proof.
// Any uncertain GPU selection or local replay intentionally reseeds the
// whole canonical colour history. No extra per-grain or per-pixel state.
inline bool permitTemporalHistory(const TemporalStamp& previous,const TemporalStamp& current) noexcept {
    if(!previous.involved()&&!current.involved())return true;
    // Refuse the canonical (unlabelled) history in BOTH directions,
    // including graph -> baked after budget/LOD/material changes. A labelled
    // receiver resolve may independently map ordinary neighbours or a
    // separately certified full graph hit on the same physical ray grid.
    return !previous.surfaceGraphMembers&&!current.surfaceGraphMembers&&
        !previous.uncertain&&!current.uncertain&&previous==current;
}
} // namespace aiverse::render::macro
