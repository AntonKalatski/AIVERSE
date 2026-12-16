#pragma once
#include "engine/data/ProjectKeys.h"
#include "engine/data/Json.h"
#include "engine/game/UserScriptEvidence.h"

namespace aiverse::build {
// Any non-null block requires the real module, including malformed data:
// let the full parser report the original error rather than prune it.
// The direct-control simulation is separate from shared input math.
// Match lifecycle is authored in rules, with optional map-level overrides.
inline bool raidModuleUsed(const Json& rules) {
    return !rules.isObject()||!rules["raid"].isNull();
}
inline bool raidMapModuleUsed(const Json& map) {
    if(raidModuleUsed(map)||!map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    return false;
}
// Traffic fleets require the grid vehicle host. Keep it conservatively
// for any authored traffic or race rules, including malformed blocks.
inline bool drivingModuleUsed(const Json& rules) {
    return !rules.isObject()||!rules["driving"].isNull()||
           !rules["traffic"].isNull()||!rules["race"].isNull();
}
inline bool drivingMapModuleUsed(const Json& map) {
    if(drivingModuleUsed(map)||map.has("race")||!map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    return false;
}
inline bool directControlModuleUsed(const Json& rules) {
    return !rules.isObject()||!project_keys::control(rules).isNull();
}
inline bool progressionModuleUsed(const Json& rules) {
    return !rules["progression"].isNull();
}
// An authored, explicit non-computer seat list is the only safe proof
// available to the packager. Generated and implicit seats remain eligible.
inline bool builtinComputerModuleUsed(const Json& map) {
    if(!map.isObject()||!map["players"].isArray()||map["players"].size()==0||
       !map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    for(const auto& seat:map["players"].items()){
        const auto controller=seat["controller"].str();
        if(controller!="human"&&controller!="empty")return true;
    }
    return false;
}
// Match GameCore::worldSpaceMap. Incomplete/malformed actor map markers
// and generated maps conservatively keep the host for full validation.
inline bool actorSystemsModuleUsed(const Json& map) {
    if(!map.isObject()||!map["colliders"].isNull()||!map["spawns"].isNull()||
       !map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    return false;
}
// Match the GameCore host selector, conservatively retain malformed
// non-null blocks for the full parser instead of treating them as absence.
inline bool voxelSystemsModuleUsed(const Json& rules) {
    return !rules.isObject()||!rules["voxelGame"].isNull();
}
// The road view draws only a map "roadNetwork" (rules "roadNetwork" is the
// unrelated grid road of building games). Generated maps keep it conservatively.
inline bool roadsMapModuleUsed(const Json& map) {
    if(!map.isObject()||!map["roadNetwork"].isNull()||!map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    return false;
}
// The 2D view draws types with a "sprite" block (top level or in "view")
// and map "tiles" layers; generated maps may produce tiles.
inline bool view2DModuleUsed(const Json& rules) {
    if(!rules.isObject()||(!rules["types"].isNull()&&!rules["types"].isObject()))return true;
    for(const auto& [id,type]:rules["types"].members())
        if(!type["sprite"].isNull()||!type["view"]["sprite"].isNull())return true;
    return false;
}
inline bool view2DMapModuleUsed(const Json& map) {
    if(!map.isObject()||!map["tiles"].isNull()||!map["generate"].isNull())return true;
    for(const auto& body:map["world"]["bodies"].items())
        if(!body["generate"].isNull())return true;
    return false;
}
}
