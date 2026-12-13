#include "engine/render/SunShadowCascadeSettings.h"
#include <iostream>
#include <stdexcept>

using aiverse::Json;
using aiverse::render::parseSunShadowCascadeSettings;
static void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
int main() {
    try {
        const auto empty = parseSunShadowCascadeSettings(Json{});
        require(empty.radius == 0 && empty.size == 4096 && empty.refresh == 1, "legacy defaults");
        const auto project = Json::parse(R"({"sunShadowCascade":450,"sunShadowCascadeSize":8192,"sunShadowCascadeRefresh":4})");
        const auto original = parseSunShadowCascadeSettings(project);
        require(original.radius == 450 && original.size == 8192 && original.refresh == 4, "project values");
        const auto map = parseSunShadowCascadeSettings(project, Json::parse(R"({"sunShadowCascade":0,"sunShadowCascadeRefresh":1})"));
        require(map.radius == 0 && map.size == 8192 && map.refresh == 1, "per-key map override including explicit off");
        for (const char* invalid : {
                 R"({"sunShadowCascade":-1})",
                 R"({"sunShadowCascade":20001})",
                 R"({"sunShadowCascade":"450"})",
                 R"({"sunShadowCascadeSize":1024})",
                 R"({"sunShadowCascadeRefresh":1.5})",
                 R"({"sunShadowCascadeRefresh":17})",
                 R"({"sunShadowCascadeRefresh":null})"}) {
            bool rejected = false;
            try { (void)parseSunShadowCascadeSettings(project, Json::parse(invalid)); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, invalid);
        }
        using namespace aiverse::render;
        const auto defaults=parseSunVsmSettings(Json{});
        require(!defaults.enabled()&&defaults.pageJobs==32,"VSM stays opt-in");
        const auto vsmProject=Json::parse(R"({"sunVsmMode":"split","sunVsmPageJobs":16})");
        const auto inherited=parseSunVsmSettings(vsmProject);
        require(inherited.enabled()&&inherited.split()&&inherited.pageJobs==16,"split project");
        const auto overrideMode=parseSunVsmSettings(vsmProject,Json::parse(R"({"sunVsmMode":"off"})"));
        require(!overrideMode.enabled()&&overrideMode.pageJobs==16,"explicit map off");
        const auto overrideBudget=parseSunVsmSettings(vsmProject,Json::parse(R"({"sunVsmPageJobs":0})"));
        require(overrideBudget.split()&&overrideBudget.pageJobs==0,"explicit zero budget");
        require(!parseSunVsmSettings(Json::parse(R"({"sunVsmMode":"auto"})")).split(),"auto chooses combined");
        for(const char* invalid:{
            R"({"sunVsmMode":null})",R"({"sunVsmMode":true})",R"({"sunVsmMode":"vsm"})",
            R"({"sunVsmPageJobs":-1})",R"({"sunVsmPageJobs":33})",
            R"({"sunVsmPageJobs":8.5})",R"({"sunVsmPageJobs":"8"})",R"({"sunVsmPageJobs":null})"}){
            bool rejected=false;
            try{(void)parseSunVsmSettings(vsmProject,Json::parse(invalid));}
            catch(const std::runtime_error&){rejected=true;}
            require(rejected,invalid);
        }
        std::cout << "sun shadow cascade and VSM settings PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
