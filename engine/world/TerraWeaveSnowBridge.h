#pragma once
// Explicit host composition: TerraWeave supplies the REAL substrate height
// (including edits); PHYSIS supplies the committed snow column. Do not write
// snow depth into Terra's persistent soil/heightfield or infer it from SWE.
// Planar adapter only. Planet hosts require body/face-aware sampling and up.
#include "TerraWeave.h"
#include "../physis/Physis.h"

namespace aiverse::terraweave {
struct SnowTerrainSurface {
    Real substrateHeight{},snowTopHeight{}; // absolute metres in planar Y
    physis::SnowSurfaceSample snow{};
};

inline bool composeSnowTerrainSurface(int32_t substrateHeightCm,
                                      const physis::SnowSurfaceSample& snow,
                                      SnowTerrainSurface& out) noexcept {
    if(snow.waterEquivalent<Real{}||snow.waterEquivalent>physis::snowpackMaxSWE||
       snow.depth<snow.waterEquivalent||snow.depth>Real::fromInt(200)||
       (snow.waterEquivalent==Real{}&&snow.depth!=Real{})||
       snow.density<Real{}||snow.density>Real::fromInt(1)||
       snow.layerTick>snow.climateTick)return false;
    const auto base=Real::fromRatio(substrateHeightCm,100);
    out={base,base+snow.depth,snow};
    return true;
}

// The native host passes the sampled authoritative TerraWeave substrate.
// Bounds and cm -> Fixed conversion are explicit, including negative cells.
inline bool sampleSnowTerrainSurface(const World& world,int64_t xCm,int64_t zCm,
                                    int32_t substrateHeightCm,SnowTerrainSurface& out) {
    if(xCm < -kWorldLimitCm||xCm > kWorldLimitCm||
       zCm < -kWorldLimitCm||zCm > kWorldLimitCm)return false;
    physis::SnowSurfaceSample snow;
    if(!physis::snowSurfaceAt(world,{Real::fromRatio(xCm,100),Real{},Real::fromRatio(zCm,100)},snow))
        return false;
    return composeSnowTerrainSurface(substrateHeightCm,snow,out);
}
} // namespace aiverse::terraweave
