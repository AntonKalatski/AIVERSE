#pragma once
// Read-only PHYSIS -> MACRO optical adapter. No mass, geometry or clock.
#include "MacroSnowDepthCoating.h"
#include "../physis/Physis.h"

namespace aiverse::render::macro {
inline bool snowCoatingFromSurface(const physis::SnowSurfaceSample& snow,
                                   SnowCoatingPolicy policy,CoatingProfile& out)noexcept{
    if(snow.waterEquivalent<Real{}||snow.waterEquivalent>physis::snowpackMaxSWE||
       snow.depth<snow.waterEquivalent||snow.depth>Real::fromInt(200)||
       (snow.waterEquivalent==Real{}&&snow.depth!=Real{})||
       snow.layerTick>snow.climateTick)return false;
    return snowCoatingFromDepth(float(snow.depth.toDouble()),policy,out);
}
// Always pass immutable authored base; complete melt restores it exactly.
inline bool applySnowpackCoating(const MaterialProfile& base,
                                const physis::SnowSurfaceSample& snow,
                                SnowCoatingPolicy policy,MaterialProfile& out)noexcept{
    CoatingProfile coat;
    if(!snowCoatingFromSurface(snow,policy,coat))return false;
    return applySnowDepthCoating(base,float(snow.depth.toDouble()),policy,out);
}
} // namespace aiverse::render::macro
