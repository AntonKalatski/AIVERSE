#pragma once
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/spatial/BoundedRanking.h"
#include <cstddef>

namespace aiverse::lib::mechanics {
inline constexpr size_t kMaxExtraWeaponTargets = 16;
struct RankedWeaponTarget { Entity entity = kNullEntity; Fixed distance{}; };

// Hosts validate hostility, geometry and their own target filters before
// submitting a candidate. Bounded storage; stable distance/identity ordering
// independent of the spatial query traversal order.
class NearestWeaponTargets {
public:
    explicit NearestWeaponTargets(size_t limit):ranking_(limit){}
    void consider(Entity entity, Fixed distance) {
        if(!entity.valid())return;
        ranking_.consider({entity,distance},[](const auto& a,const auto& b){
            return a.distance<b.distance||(a.distance==b.distance&&a.entity.packed()<b.entity.packed());
        },[](const auto& a,const auto& b){return a.entity==b.entity;});
    }
    const RankedWeaponTarget* begin()const{return ranking_.begin();}
    const RankedWeaponTarget* end()const{return ranking_.end();}
    size_t size()const{return ranking_.size();}
private:
    aiverse::spatial::BoundedRanking<RankedWeaponTarget,kMaxExtraWeaponTargets> ranking_;
};
} // namespace aiverse::lib::mechanics
