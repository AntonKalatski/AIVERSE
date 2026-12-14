#pragma once
// PHYSIS pressure-driven compaction, topology neutral. All arithmetic
// integer, all volume in cm^2 * Q47.16 metres, no renderer or ECS dependency.
// The caller owns SWE; this kernel changes only geometric bulk volume.
#include "PhysisAreaSnowpack.h"
#include <algorithm>
#include <cstdint>

namespace aiverse::physis {
struct SnowContactConfig {
    uint32_t subdivisions=64; // sparse bins per side of a climate cell
    uint32_t yieldPa=5000,fullPa=120000;
    uint32_t indentationMmPerSecond=150,maxIndentationMm=250;
    uint32_t fillPermille=1000;
    uint32_t tickRate=60;
    bool operator==(const SnowContactConfig&)const=default;
};
constexpr uint64_t snowContactMaxForceMilliN=1000000000000ull;
constexpr uint32_t snowContactMaxSamples=4096,snowContactMaxTracks=32768;
constexpr uint32_t snowContactMaxColumns=4096;
inline bool validSnowContactConfig(const SnowContactConfig& c)noexcept{
    return c.subdivisions>=2&&c.subdivisions<=1024&&
        c.yieldPa<c.fullPa&&c.fullPa<=10000000&&
        c.indentationMmPerSecond<=10000&&c.maxIndentationMm<=2000&&
        c.fillPermille<=1000&&c.tickRate>=1&&c.tickRate<=1000;
}
inline uint64_t snowContactBinArea(uint64_t parentArea,uint32_t subdivisions,
                                   uint32_t u,uint32_t v)noexcept{
    if(subdivisions<2||subdivisions>1024||u>=subdivisions||v>=subdivisions||
       parentArea>snowMaxAreaCm2)return 0;
    const uint64_t count=uint64_t(subdivisions)*subdivisions;
    // Partition a rounded reference area exactly. Planetary sub-bin area
    // uses this uniform parametric approximation, not a second sphere area.
    return parentArea/count+(uint64_t(v)*subdivisions+u<parentArea%count);
}
struct SnowContactIndent {
    uint32_t depthRaw=0; // derived local shape memory, not additional mass
    uint32_t rateCarry=0;
    bool operator==(const SnowContactIndent&)const=default;
};
struct SnowContactBulk {
    uint64_t area=0,bulk=0,minimum=0; // water-equivalent volume unchanged
};
inline uint32_t snowContactMaxIndent(const SnowContactConfig& c)noexcept{
    return uint32_t(uint64_t(c.maxIndentationMm)*kQ16One/1000);
}
inline bool validSnowContactIndent(SnowContactIndent v,const SnowContactConfig& c)noexcept{
    return validSnowContactConfig(c)&&v.depthRaw<=snowContactMaxIndent(c)&&
           v.rateCarry<uint64_t(1000)*c.tickRate;
}
inline uint32_t snowContactLocalLimit(const SnowContactBulk& b,const SnowContactConfig& c)noexcept{
    if(!b.area||b.bulk<=b.minimum)return 0;
    return uint32_t(std::min<uint64_t>(snowContactMaxIndent(c),(b.bulk-b.minimum)/b.area));
}
inline void recoverSnowContactIndent(SnowContactIndent& track,const SnowContactBulk& b,
                                     uint32_t freshDepthRaw,const SnowContactConfig& c)noexcept{
    const auto fill=uint64_t(freshDepthRaw)*c.fillPermille/1000;
    track.depthRaw=uint32_t(fill>=track.depthRaw?0:track.depthRaw-fill);
    track.depthRaw=std::min(track.depthRaw,snowContactLocalLimit(b,c));
    if(!snowContactLocalLimit(b,c))track.rateCarry=0;
}
// Samples sharing one fine bin are combined by the caller before this
// function: sum loads, cap summed footprint area at bin area. This is a
// bounded uniform-pressure approximation for overlapping contacts.
// The physical compaction loss is the *new* mean bin indentation times
// its area, limited by available bulk. Local relief is a shape memory;
// reducing/clearing it later never restores or destroys water volume.
inline uint64_t compactSnowContact(SnowContactBulk& b,SnowContactIndent& track,
        uint64_t binArea,uint64_t loadMilliN,uint64_t coveredArea,
        const SnowContactConfig& c)noexcept{
    if(!validSnowContactConfig(c)||!validSnowContactIndent(track,c)||
       !b.area||b.area>snowMaxAreaCm2||b.minimum>b.bulk||
       b.bulk>b.area*uint64_t(200)*kQ16One||
       !binArea||binArea>b.area||!coveredArea||coveredArea>binArea||
       loadMilliN>snowContactMaxForceMilliN)return 0;
    // 1 mN / 1 cm^2 = 10 Pa.
    const uint64_t pressure=loadMilliN*10/coveredArea;
    const auto limit=snowContactLocalLimit(b,c);
    track.depthRaw=std::min(track.depthRaw,limit);
    if(pressure<=c.yieldPa||track.depthRaw>=limit){track.rateCarry=0;return 0;}
    const uint64_t pressureRaw=pressure>=c.fullPa?kQ16One:
        (pressure-c.yieldPa)*kQ16One/(c.fullPa-c.yieldPa);
    const auto factor=snowVolumeProportion(pressureRaw,coveredArea,binArea);
    const uint64_t den=uint64_t(1000)*c.tickRate;
    const uint64_t numerator=uint64_t(c.indentationMmPerSecond)*factor+track.rateCarry;
    const uint64_t requested=numerator/den;
    const uint64_t delta=std::min({requested,uint64_t(limit-track.depthRaw),
                                   (b.bulk-b.minimum)/binArea});
    track.rateCarry=delta<requested?0:uint32_t(numerator%den);
    track.depthRaw+=uint32_t(delta);
    const uint64_t loss=delta*binArea;
    b.bulk-=loss;return loss;
}
} // namespace aiverse::physis
