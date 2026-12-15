// Authored region residency policy (W1.40): rules.regionOwnership.residency.
// One parser for the native host (ActorHost), MCP operations and Studio.
// Hosts may raise the radius further to cover their interaction reach.
#pragma once
#include "engine/data/Json.h"
#include <cstdint>
#include <string>

namespace aiverse::world {

struct RegionResidencyConfig {
    bool enabled=false;
    uint32_t radius=2;                 // regions (32 m) around an observer kept resident
    uint32_t maxTransitionsPerTick=4;  // parked regions queued per tick (wakes are never deferred)
    bool operator==(const RegionResidencyConfig&)const=default;
};

// Reads the `residency` object of rules.regionOwnership (absent = disabled).
inline RegionResidencyConfig readRegionResidencyBlock(const Json& block) {
    RegionResidencyConfig c;
    if(block.isNull())return c;
    if(!block.isObject())throw JsonError("regionOwnership.residency: expected an object");
    for(const auto& [key,value]:block.members()) {
        (void)value;
        if(key!="radius" && key!="maxTransitionsPerTick")
            throw JsonError("regionOwnership.residency: unknown key "+key);
    }
    const int64_t radius=block.getInt("radius",2);
    const int64_t budget=block.getInt("maxTransitionsPerTick",4);
    if(radius<1 || radius>64)throw JsonError("regionOwnership.residency.radius: expected 1..64 regions");
    if(budget<1 || budget>16)throw JsonError("regionOwnership.residency.maxTransitionsPerTick: expected 1..16");
    c.enabled=true;c.radius=uint32_t(radius);c.maxTransitionsPerTick=uint32_t(budget);
    return c;
}

// Reads the whole rules.regionOwnership value (absent or {} = disabled).
inline RegionResidencyConfig readRegionResidency(const Json& ownership) {
    if(ownership.isNull())return {};
    if(!ownership.isObject())throw JsonError("regionOwnership: expected an object");
    for(const auto& [key,value]:ownership.members()) {
        (void)value;
        if(key!="residency")throw JsonError("regionOwnership: unknown key "+key);
    }
    return ownership.has("residency")?readRegionResidencyBlock(ownership["residency"]):RegionResidencyConfig{};
}

// Operation form {enabled,radius,maxTransitionsPerTick}, validated.
inline RegionResidencyConfig readRegionResidencyConfig(const Json& j) {
    if(!j.isObject())throw JsonError("residency config: expected an object");
    for(const auto& [key,value]:j.members()) {
        (void)value;
        if(key!="enabled" && key!="radius" && key!="maxTransitionsPerTick")
            throw JsonError("residency config: unknown key "+key);
    }
    Json block=Json::object();
    if(j.has("radius"))block.set("radius",j["radius"]);
    if(j.has("maxTransitionsPerTick"))block.set("maxTransitionsPerTick",j["maxTransitionsPerTick"]);
    auto c=readRegionResidencyBlock(block);
    if(j.has("enabled") && j["enabled"].boolean(true)!=j["enabled"].boolean(false))
        throw JsonError("residency config: enabled must be a boolean");
    c.enabled=j.has("enabled")?j["enabled"].boolean(false):true;
    return c;
}

inline Json regionResidencyConfigJson(const RegionResidencyConfig& c) {
    Json j=Json::object();
    j.set("enabled",Json::fromBool(c.enabled));
    j.set("radius",Json::number(int64_t(c.radius)));
    j.set("maxTransitionsPerTick",Json::number(int64_t(c.maxTransitionsPerTick)));
    return j;
}

// The rules.regionOwnership value that authors `c` (residency off keeps
// plain region ownership {}).
inline Json regionOwnershipRulesJson(const RegionResidencyConfig& c) {
    Json ownership=Json::object();
    if(!c.enabled)return ownership;
    Json block=Json::object();
    block.set("radius",Json::number(int64_t(c.radius)));
    block.set("maxTransitionsPerTick",Json::number(int64_t(c.maxTransitionsPerTick)));
    ownership.set("residency",block);
    return ownership;
}

} // namespace aiverse::world
