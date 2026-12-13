#pragma once
#include "ShadowVisibilityProvider.h"
#include "engine/data/Json.h"
#include <stdexcept>
#include <string_view>
#include <cmath>

namespace aiverse::render {
inline ShadowVisibilityMode parseShadowVisibilityMode(std::string_view mode){
    if(mode=="auto")return ShadowVisibilityMode::Auto;
    if(mode=="vsm")return ShadowVisibilityMode::VirtualShadowMaps;
    if(mode=="rayTraced")return ShadowVisibilityMode::RayTraced;
    if(mode=="hybrid")return ShadowVisibilityMode::Hybrid;
    if(mode=="off")return ShadowVisibilityMode::Off;
    throw std::invalid_argument("shadow mode must be auto, vsm, rayTraced, hybrid or off");
}
inline Json normalizeLocalShadowSettings(const Json& input){
    auto out=Json::parse(R"({"mode":"rayTraced","certified":false,"diagnostics":false,"faceBudget":16,"pageJobs":32})");
    if(input.isNull())return out;
    if(!input.isObject())throw std::invalid_argument("localShadows must be an object");
    for(const auto& [key,value]:input.members()){
        if(!out.has(key))throw std::invalid_argument("unknown localShadows field: "+key);
        if(key=="mode"){
            if(!value.isString())throw std::invalid_argument("localShadows mode must be text");
            (void)parseShadowVisibilityMode(value.str());
        }else if(key=="certified"||key=="diagnostics"){
            if(value.type()!=Json::Type::Bool)throw std::invalid_argument("localShadows certified must be boolean");
        }else{
            const double n=value.toDouble();
            if(!value.isNumber()||!std::isfinite(n)||n!=std::floor(n)||
               (key=="faceBudget"?(n<1||n>16):(n<0||n>32)))
                throw std::invalid_argument("localShadows budget out of range: "+key);
        }
        out.set(key,value);
    }
    return out;
}
struct LocalShadowHostPolicy {
    ShadowVisibilityMode mode=ShadowVisibilityMode::RayTraced;
    bool certified=false;
    int faceBudget=16,pageJobs=32;
    bool diagnostics=false;
    bool wantsMaps()const{return shadowModeWantsMap(mode);}
    bool admitted()const{return certified&&wantsMaps();}
};
inline LocalShadowHostPolicy localShadowHostPolicy(const Json& input){
    const auto j=normalizeLocalShadowSettings(input);
    return {parseShadowVisibilityMode(j.getStr("mode")),j.getBool("certified"),
        int(j.getInt("faceBudget")),int(j.getInt("pageJobs")),j.getBool("diagnostics")};
}
} // namespace aiverse::render
