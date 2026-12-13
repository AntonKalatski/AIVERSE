// Shared project/map and renderbench authoring for the existing far sun cascade.
#pragma once
#include "engine/data/Json.h"
#include "QualityGovernor.h"
#include <string_view>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace aiverse::render {
struct SunShadowCascadeSettings {
    float radius = 0.0f;
    int size = 4096;
    int refresh = 1;
};

// Per-key map overrides, including an explicit zero radius to disable the
// project cascade. Validate the entire configuration before touching GPU state.
inline SunShadowCascadeSettings parseSunShadowCascadeSettings(
    const Json& project, const Json& map = Json{}) {
    auto number = [&](const char* key, double fallback) {
        const Json* owner = map.has(key) ? &map : project.has(key) ? &project : nullptr;
        if (!owner) return fallback;
        const auto& value = (*owner)[key];
        const double n = value.toDouble(std::numeric_limits<double>::quiet_NaN());
        if (!value.isNumber() || !std::isfinite(n))
            throw std::runtime_error(std::string("lighting ") + key + " must be a finite number");
        return n;
    };
    const double radius = number("sunShadowCascade", 0);
    const double size = number("sunShadowCascadeSize", 4096);
    const double refresh = number("sunShadowCascadeRefresh", 1);
    if (radius < 0 || radius > 20000)
        throw std::runtime_error("lighting sunShadowCascade must be 0..20000 m");
    if (size != 2048 && size != 4096 && size != 8192)
        throw std::runtime_error("lighting sunShadowCascadeSize must be 2048, 4096 or 8192");
    if (refresh < 1 || refresh > 16 || std::floor(refresh) != refresh)
        throw std::runtime_error("lighting sunShadowCascadeRefresh must be an integer in 1..16 frames");
    return {float(radius), int(size), int(refresh)};
}
// Authoring describes intent, never a caster completeness certificate.
// Auto chooses the lower-memory combined reference path; a host must still
// prove its complete source and the actual device must admit the request.
enum class SunVsmMode { Off, Auto, Combined, Split };
struct SunVsmSettings {
    SunVsmMode mode=SunVsmMode::Off;
    int pageJobs=kSunVsmMaxPageJobs;
    bool enabled()const{return mode!=SunVsmMode::Off;}
    bool split()const{return mode==SunVsmMode::Split;}
};
inline const char* sunVsmModeName(SunVsmMode mode){
    switch(mode){
        case SunVsmMode::Auto:return "auto";
        case SunVsmMode::Combined:return "combined";
        case SunVsmMode::Split:return "split";
        default:return "off";
    }
}
inline bool validSunVsmMode(std::string_view mode){
    return mode=="off"||mode=="auto"||mode=="combined"||mode=="split";
}
inline bool validSunVsmPageJobs(double jobs){
    return std::isfinite(jobs)&&jobs>=0&&jobs<=kSunVsmMaxPageJobs&&std::floor(jobs)==jobs;
}
inline SunVsmSettings parseSunVsmSettings(const Json& project,const Json& map=Json{}){
    SunVsmSettings out;
    auto owner=[&](const char* key)->const Json*{
        return map.has(key)?&map:project.has(key)?&project:nullptr;
    };
    if(const auto* o=owner("sunVsmMode")){
        const auto& v=(*o)["sunVsmMode"];
        const auto mode=v.str();
        if(!v.isString()||!validSunVsmMode(mode))
            throw std::runtime_error("lighting sunVsmMode must be off, auto, combined or split");
        out.mode=mode=="auto"?SunVsmMode::Auto:mode=="combined"?SunVsmMode::Combined:
            mode=="split"?SunVsmMode::Split:SunVsmMode::Off;
    }
    if(const auto* o=owner("sunVsmPageJobs")){
        const auto& v=(*o)["sunVsmPageJobs"];
        const auto jobs=v.toDouble(std::numeric_limits<double>::quiet_NaN());
        if(!v.isNumber()||!validSunVsmPageJobs(jobs))
            throw std::runtime_error("lighting sunVsmPageJobs must be an integer in 0..32");
        out.pageJobs=int(jobs);
    }
    return out;
}
} // namespace aiverse::render
