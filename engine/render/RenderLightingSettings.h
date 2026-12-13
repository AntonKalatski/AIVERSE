#pragma once
#include "../data/Json.h"
#include "HybridAoScenePolicy.h"
#include "VirtualShadowHostSettings.h"
#include <cmath>
#include <stdexcept>
namespace aiverse::render {
// A nested, opt-in block. Defaults do not assert world coverage or
// numerical/material correctness. An author must explicitly certify the
// presented scene domain and all custom opaque providers when applicable.
inline Json renderHybridAoSettings(const Json& input) {
    Json result=Json::parse(R"({"mode":"off","alpha":"opaque","certified":false,"customSourcesCertified":false,"divisor":4,"samples":2,"maxVisits":128,"triangles":65536,"nodes":65536,"instances":2048,"geometryMiB":64,"scratchMiB":32,"targetMiB":64,"poseMiB":16,"traceMegaWork":128,"buildMegaWork":64,"maxPrimitives":1024,"radius":2,"bias":0.01,"epsilon":0.001,"boundsPadding":0.005,"distanceError":0.005,"barycentricGuard":0.00001,"parallelGuard":0.000001,"strength":1,"temporal":false,"historyMiB":16,"historyMegaWork":8,"historyFrames":16,"historyWeight":0.85,"secondaryViews":false,"secondaryMaxViews":2,"regionalWorld":false,"regionHalfExtent":32,"regionHalfHeight":8,"planetaryWorld":false,"reactiveTemporal":false,"deformedTemporal":false,"nativeValidation":false,"nativeAssist":false,"nativeAssistAdaptive":true,"nativeValidationGeometryMiB":128,"nativeValidationScratchMiB":32,"nativeValidationBuildMegaWork":64,"nativeValidationMegaWork":8})");
    if(input.isNull())return result;
    if(!input.isObject())throw std::invalid_argument("hybridAo must be an object");
    for(const auto& [key,v]:input.members()){
        if(!result.has(key))throw std::invalid_argument("Unknown hybridAo field: "+key);
        if(key=="mode"||key=="alpha"){
            const auto s=v.str();
            if(!v.isString()||(key=="mode"?(s!="off"&&s!="auto"&&s!="software"):
                (s!="opaque"&&s!="cutout"&&s!="transmission")))
                throw std::invalid_argument("Invalid hybridAo mode: "+key);
        }else if(key=="certified"||key=="customSourcesCertified"||key=="temporal"||key=="secondaryViews"||key=="regionalWorld"||key=="planetaryWorld"||key=="reactiveTemporal"||key=="deformedTemporal"||key=="nativeValidation"||key=="nativeAssist"||key=="nativeAssistAdaptive"){
            if(v.type()!=Json::Type::Bool)throw std::invalid_argument("hybridAo certificate must be boolean: "+key);
        }else{
            if(!v.isNumber()||!std::isfinite(v.toDouble()))throw std::invalid_argument("Invalid hybridAo number: "+key);
            const auto n=v.toDouble();
            if(key=="divisor"||key=="samples"||key=="maxVisits"||key=="triangles"||
               key=="nodes"||key=="instances"||key=="geometryMiB"||key=="scratchMiB"||
               key=="targetMiB"||key=="poseMiB"||key=="traceMegaWork"||key=="buildMegaWork"||key=="maxPrimitives"||key=="historyMiB"||key=="historyMegaWork"||key=="historyFrames"||key=="secondaryMaxViews"||key=="regionHalfExtent"||key=="regionHalfHeight"||key=="nativeValidationGeometryMiB"||key=="nativeValidationScratchMiB"||key=="nativeValidationBuildMegaWork"||key=="nativeValidationMegaWork"){
                if(n<0||n>4000000||n!=std::floor(n))throw std::invalid_argument("Invalid hybridAo integer: "+key);
            }else if(n<0||n>256)throw std::invalid_argument("Invalid hybridAo scalar: "+key);
        }
        result.set(key,v);
    }
    return result;
}
inline hybrid::SceneAoPolicy sceneAoPolicy(const Json& input) {
    const auto j=renderHybridAoSettings(input);
    hybrid::SceneAoPolicy p{};
    const auto mode=j.getStr("mode"),alpha=j.getStr("alpha");
    p.mode=mode=="auto"?hybrid::SceneAoMode::Auto:mode=="software"?hybrid::SceneAoMode::Software:hybrid::SceneAoMode::Off;
    p.alpha=alpha=="cutout"?hybrid::SceneAoAlpha::Cutout:alpha=="transmission"?hybrid::SceneAoAlpha::Transmission:hybrid::SceneAoAlpha::Opaque;
    p.certified=j.getBool("certified");p.customSourcesCertified=j.getBool("customSourcesCertified");
    p.temporal=j.getBool("temporal");p.secondaryViews=j.getBool("secondaryViews");
    p.regionalWorld=j.getBool("regionalWorld");p.planetaryWorld=j.getBool("planetaryWorld");
    p.reactiveTemporal=j.getBool("reactiveTemporal");p.deformedTemporal=j.getBool("deformedTemporal");
    p.nativeValidation=j.getBool("nativeValidation");p.nativeAssist=j.getBool("nativeAssist");
    p.nativeAssistAdaptive=j.getBool("nativeAssistAdaptive");
#define AIVERSE_AO_UINT(name) p.name=uint32_t(j[#name].toDouble())
    AIVERSE_AO_UINT(divisor);AIVERSE_AO_UINT(samples);AIVERSE_AO_UINT(maxVisits);
    AIVERSE_AO_UINT(triangles);AIVERSE_AO_UINT(nodes);AIVERSE_AO_UINT(instances);
    AIVERSE_AO_UINT(geometryMiB);AIVERSE_AO_UINT(scratchMiB);AIVERSE_AO_UINT(targetMiB);AIVERSE_AO_UINT(poseMiB);
    AIVERSE_AO_UINT(traceMegaWork);AIVERSE_AO_UINT(buildMegaWork);AIVERSE_AO_UINT(maxPrimitives);
    AIVERSE_AO_UINT(historyMiB);AIVERSE_AO_UINT(historyMegaWork);AIVERSE_AO_UINT(historyFrames);AIVERSE_AO_UINT(secondaryMaxViews);AIVERSE_AO_UINT(regionHalfExtent);AIVERSE_AO_UINT(regionHalfHeight);
    AIVERSE_AO_UINT(nativeValidationGeometryMiB);AIVERSE_AO_UINT(nativeValidationScratchMiB);
    AIVERSE_AO_UINT(nativeValidationBuildMegaWork);AIVERSE_AO_UINT(nativeValidationMegaWork);
#undef AIVERSE_AO_UINT
#define AIVERSE_AO_FLOAT(name) p.name=float(j[#name].toDouble())
    AIVERSE_AO_FLOAT(radius);AIVERSE_AO_FLOAT(bias);AIVERSE_AO_FLOAT(epsilon);AIVERSE_AO_FLOAT(boundsPadding);
    AIVERSE_AO_FLOAT(distanceError);AIVERSE_AO_FLOAT(barycentricGuard);AIVERSE_AO_FLOAT(parallelGuard);AIVERSE_AO_FLOAT(strength);AIVERSE_AO_FLOAT(historyWeight);
#undef AIVERSE_AO_FLOAT
    if(!p.valid())throw std::invalid_argument("hybridAo value out of range or incompatible limits");
    return p;
}
// Versioned presentation settings, shared by native hosts and authoring tools.
// No gameplay authority, GPU handles, or game-specific serialization.
inline Json renderLightingSettings(const Json& input) {
    Json result=Json::parse(R"({"version":1,"indirect":"off","direct":"legacy","quality":"high","probes":8,"layers":4,"spacing":4,"samples":32,"distance":32,"cpuBudgetMs":2})");
    result.set("hybridAo",renderHybridAoSettings({}));
    result.set("localShadows",normalizeLocalShadowSettings({}));
    if(input.isNull())return result;
    if(!input.isObject())throw std::invalid_argument("renderLighting must be an object");
    for(const auto& [key,value]:input.members()) {
        if(!result.has(key))throw std::invalid_argument("Unknown renderLighting field: "+key);
        if(key=="localShadows"){result.set(key,normalizeLocalShadowSettings(value));continue;}
        if(key=="hybridAo") {
            (void)sceneAoPolicy(value);result.set(key,renderHybridAoSettings(value));continue;
        }
        if(key=="indirect" || key=="direct" || key=="quality") {
            if(!value.isString())throw std::invalid_argument("Lighting mode must be text");
            const auto mode=value.str();
            const bool valid=key=="indirect"?(mode=="off"||mode=="cpu"||mode=="auto"||mode=="gpu"):
                key=="direct"?(mode=="legacy"||mode=="luma"):(mode=="balanced"||mode=="high"||mode=="ultra"||mode=="exact");
            if(!valid)throw std::invalid_argument("Unsupported lighting mode: "+key);
        } else {
            if(!value.isNumber()||!std::isfinite(value.toDouble()))throw std::invalid_argument("Lighting value must be finite");
            const double n=value.toDouble();
            bool valid=false;
            if(key=="version")valid=n==1;
            else if(key=="probes")valid=n>=4&&n<=16&&n==std::floor(n);
            else if(key=="layers")valid=n>=2&&n<=8&&n==std::floor(n);
            else if(key=="samples")valid=n>=8&&n<=64&&n==std::floor(n);
            else if(key=="spacing")valid=n>=.25&&n<=64;
            else if(key=="distance")valid=n>=1&&n<=256;
            else if(key=="cpuBudgetMs")valid=n>=.1&&n<=20;
            if(!valid)throw std::invalid_argument("Lighting value out of range: "+key);
        }
        result.set(key,value);
    }
    return result;
}
// All authoring entry points use the same validated nested patch. A partial
// hybridAo edit preserves the other authored bounds, budgets and declarations.
// Explicit null restores the default (off); it never enables a certificate.
inline Json patchRenderLightingSettings(const Json& current,const Json& patch) {
    if(!patch.isObject()||patch.size()==0)
        throw std::invalid_argument("Nonempty lighting settings patch required");
    auto next=renderLightingSettings(current);
    for(const auto& [key,value]:patch.members()){
        if((key=="hybridAo"||key=="localShadows")&&value.isObject()){
            auto ao=next[key];
            for(const auto& [field,fieldValue]:value.members())ao.set(field,fieldValue);
            next.set(key,ao);
        }else next.set(key,value);
    }
    return renderLightingSettings(next);
}
}
