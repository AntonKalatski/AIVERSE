#pragma once
// PHYSIS unequal-area snow columns. Area is quantized cm^2; both water and
// bulk volume use cm^2 * Q47.16 metres (1 unit = 1/(10000*65536) m^3).
// Water volume is the sole conserved snow mass ledger on this topology.
// The planar SWE kernel and its legacy ECS schema are unchanged.
#include "PhysisSnowpack.h"
#include <limits>
#include <cstddef>

namespace aiverse::physis {
constexpr uint64_t snowMaxAreaCm2=100000000000ull;
constexpr uint64_t snowMaxTotalAreaCm2=1000000000000ull;
constexpr std::size_t snowMaxAreaColumns=4096;
constexpr uint64_t snowWaterCapacity(uint64_t area) noexcept {
    return area*uint64_t(q16(snowpackMaxSWE));
}

// Exact portable floor(a*b/d), with 0<=b<=d and d>0. The fallback keeps
// the remainder reduced at each bit; no compiler-dependent wide integer.
inline uint64_t snowVolumeProportion(uint64_t a,uint64_t b,uint64_t d) noexcept {
    if(!a||!b||!d)return 0;
    if(b>=d)return a;
    if(a<=std::numeric_limits<uint64_t>::max()/b)return a*b/d;
    const uint64_t q=a/d,r=a%d;
    uint64_t rem=0,fraction=0;
    for(int bit=63;bit>=0;--bit){
        unsigned carry=0;
        if(rem>=d-rem){rem-=d-rem;++carry;}else rem+=rem;
        if((b>>bit)&1u){
            if(rem>=d-r){rem-=d-r;++carry;}else rem+=r;
        }
        fraction=fraction*2+carry;
    }
    return q*b+fraction;
}

// Precondition: validated bounds/config. Avoid overflow of water*1000.
inline uint64_t snowBulkAtDensity(uint64_t water,uint32_t permille) noexcept {
    return (water/permille)*1000+((water%permille)*1000+permille-1)/permille;
}
struct AreaSnowColumn {
    uint64_t areaCm2=0,water=0,bulk=0;
    int64_t snowfallCarry=0,meltCarry=0,compactCarry=0,driftCarry=0;
    uint64_t accepted=0,rejected=0,melted=0;
    bool operator==(const AreaSnowColumn&) const = default;
};
inline Real areaSnowDensity(const AreaSnowColumn& c) noexcept {
    return fromQ16(int64_t(snowVolumeProportion(kQ16One,c.water,c.bulk)));
}
inline Real areaSnowDepth(uint64_t units,uint64_t area) noexcept {
    // Round up at the read-only Q16 column boundary; sub-quantum volumes
    // are still retained exactly in the authoritative volume ledger.
    return area?fromQ16(int64_t(units/area+(units%area!=0))):Real{};
}
inline bool validAreaSnowColumn(const AreaSnowColumn& a,const SnowpackConfig& c) noexcept {
    if(!validSnowpackConfig(c)||!a.areaCm2||a.areaCm2>snowMaxAreaCm2)return false;
    const uint64_t cap=snowWaterCapacity(a.areaCm2);
    const int64_t den=snowRateDenominator(c);
    const auto carry=[&](int64_t v){return v>=0&&v<den;};
    return a.water<=cap&&a.bulk>=snowBulkAtDensity(a.water,c.packedDensityPermille)&&
        a.bulk<=snowBulkAtDensity(a.water,c.freshDensityPermille)&&
        a.accepted<=cap&&a.rejected<=cap&&a.melted<=cap&&
        carry(a.snowfallCarry)&&carry(a.meltCarry)&&carry(a.compactCarry)&&carry(a.driftCarry);
}
inline bool makeAreaSnowColumn(uint64_t area,SnowColumn initial,
                               const SnowpackConfig& c,AreaSnowColumn& out) noexcept {
    if(!validSnowpackConfig(c)||!area||area>snowMaxAreaCm2||!validSnowColumn(initial,c))return false;
    AreaSnowColumn next;
    next.areaCm2=area;next.water=area*uint64_t(q16(initial.swe));
    next.bulk=area*uint64_t(q16(initial.depth));
    const auto maxBulk=snowBulkAtDensity(next.water,c.freshDensityPermille);
    if(next.bulk>maxBulk)next.bulk=maxBulk;
    const auto minBulk=snowBulkAtDensity(next.water,c.packedDensityPermille);
    if(next.bulk<minBulk)next.bulk=minBulk;
    out=next;return true;
}
inline void normalizeAreaSnowBulk(AreaSnowColumn& a,const SnowpackConfig& c) noexcept {
    const auto lo=snowBulkAtDensity(a.water,c.packedDensityPermille);
    const auto hi=snowBulkAtDensity(a.water,c.freshDensityPermille);
    if(a.bulk<lo)a.bulk=lo;
    if(a.bulk>hi)a.bulk=hi;
}
inline uint64_t areaSnowRate(uint64_t area,uint32_t mmPerHour,Real factor,
                              int64_t& carry,const SnowpackConfig& c) noexcept {
    return area*uint64_t(q16(snowRate(mmPerHour,factor,carry,c)));
}

// Same rate/temperature/density policies as the planar model, but apply
// local changes in exact water and bulk volume. Even less than one raw SWE
// quantum of incoming snow can melt; there is no discarded division remainder.
inline uint64_t advanceAreaSnowColumn(AreaSnowColumn& a,SnowpackInput input,
                                      const SnowpackConfig& c) noexcept {
    const auto one=Real::fromInt(1);
    const auto potential=areaSnowRate(a.areaCm2,c.snowfallMmPerHour,
        fxClamp(input.snowfall,Real{},one),a.snowfallCarry,c);
    const uint64_t room=snowWaterCapacity(a.areaCm2)-a.water;
    a.accepted=potential<room?potential:room;a.rejected=potential-a.accepted;
    a.water+=a.accepted;a.bulk+=snowBulkAtDensity(a.accepted,c.freshDensityPermille);
    const auto warm=fxClamp(input.aboveFreezing,Real{},Real::fromInt(80));
    if(a.water&&warm>Real{}){
        const auto demand=areaSnowRate(a.areaCm2,c.meltMmPerHourPerC,warm,a.meltCarry,c);
        a.melted=demand<a.water?demand:a.water;
        a.bulk-=snowVolumeProportion(a.bulk,a.melted,a.water);
        a.water-=a.melted;
    }else{a.melted=0;a.meltCarry=0;}
    const auto minBulk=snowBulkAtDensity(a.water,c.packedDensityPermille);
    if(a.water&&a.bulk>minBulk){
        const auto demand=areaSnowRate(a.areaCm2,c.compactMmPerHour,one,a.compactCarry,c);
        const auto available=a.bulk-minBulk;
        a.bulk-=demand<available?demand:available;
    }else a.compactCarry=0;
    normalizeAreaSnowBulk(a,c);
    if(!a.water||warm>Real{}){
        a.driftCarry=0;if(!a.water)a.meltCarry=0;
        return 0;
    }
    const auto start=Real::fromInt(c.windStartMps),full=Real::fromInt(c.windFullMps);
    const auto wind=snowUnitRatio(fxClamp(input.windSpeed,Real{},full)-start,full-start);
    const auto fresh=Real::fromRatio(c.freshDensityPermille,1000);
    const auto packed=Real::fromRatio(c.packedDensityPermille,1000);
    const auto mobility=snowUnitRatio(packed-areaSnowDensity(a),packed-fresh);
    if(wind==Real{}||mobility==Real{}){a.driftCarry=0;return 0;}
    const auto request=areaSnowRate(a.areaCm2,c.driftMmPerHour,wind*mobility,a.driftCarry,c);
    return request<a.water?request:a.water;
}
struct AreaSnowTransfer {uint64_t water=0,bulk=0;};
inline AreaSnowTransfer planAreaSnowTransfer(const AreaSnowColumn& frozen,
                                             const AreaSnowColumn& destination,
                                             uint64_t request) noexcept {
    const auto room=snowWaterCapacity(destination.areaCm2)-destination.water;
    auto volume=request<frozen.water?request:frozen.water;
    if(volume>room)volume=room;
    return {volume,snowVolumeProportion(frozen.bulk,volume,frozen.water)};
}
inline void applyAreaSnowTransfer(AreaSnowColumn& donor,AreaSnowColumn& receiver,
                                  AreaSnowTransfer t) noexcept {
    donor.water-=t.water;receiver.water+=t.water;
    donor.bulk-=t.bulk;receiver.bulk+=t.bulk;
}
} // namespace aiverse::physis
