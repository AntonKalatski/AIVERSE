#pragma once
// Read-only spherical terrain consumer. It samples the existing canonical
// substrate and the PHYSIS snow column; does not write Surface corners,
// replace terrain/colliders or imply a smooth mesh across snow cell edges.
#include "PhysisPlanetSnowBridge.h"

namespace aiverse::terraweave {
struct PlanetSnowTerrainSample {
    physis::PlanetSnowSurfaceSample snow{};
    Vec3 substrate{},up{},snowTop{};
};
// groundedPoint is a canonical simulation-space ground point, not orbit
// coordinates. The host resolves the snow entity; no global XZ lookup.
inline bool samplePlanetSnowTerrain(const World& world,const game::Surface& surface,
                                    Entity snowEntity,Vec3 groundedPoint,
                                    PlanetSnowTerrainSample& out) {
    physis::PlanetSnowSurfaceSample sample;
    if(!physis::samplePlanetSnowpack(world,surface,snowEntity,sample))return false;
    const auto anchor=game::Surface::anchor(sample.site.body);
    const auto limit=Real::fromInt(game::Surface::kBodySpacing/2);
    if(groundedPoint.x<anchor.x-limit||groundedPoint.x>=anchor.x+limit||
       groundedPoint.y< -limit||groundedPoint.y>limit||
       groundedPoint.z< -limit||groundedPoint.z>limit||
       !game::Surface::onSphere(groundedPoint)||surface.bodyAt(groundedPoint)!=sample.site.body||
       (groundedPoint-anchor).lengthSq()<=Real{}||
       surface.cellAt(groundedPoint)!=sample.site.cell||
       fxAbs(surface.altitude(groundedPoint)-surface.heightAt(groundedPoint))>Real::fromRatio(1,8))
        return false;
    PlanetSnowTerrainSample next;
    next.snow=std::move(sample);
    next.substrate=surface.project(groundedPoint);
    next.up=surface.up(groundedPoint);
    next.snowTop=next.substrate+next.up*next.snow.snow.depth;
    out=std::move(next);return true;
}
} // namespace aiverse::terraweave
