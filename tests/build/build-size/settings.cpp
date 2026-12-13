// Shipped build size settings (tools/aiversebuild/BuildSize.h, docs/build-size.md).
#include "tools/aiversebuild/BuildSize.h"
#include <iostream>
using aiverse::Json;
using namespace aiverse::build;
static bool rejectsSize(const char* json, const char* target){
    try{(void)releaseSizeOn(Json::parse(json),target,"Release");}
    catch(const std::runtime_error&){return true;}
    return false;
}
static bool rejectsAbis(const char* json){
    try{(void)androidAbis(Json::parse(json),"Release");}
    catch(const std::runtime_error&){return true;}
    return false;
}
int main(){
    const Json none=Json::parse("{}");
    // Release clients are size-optimised by default; Debug never is.
    for(const char* t:{"web","android","ios","macos","windows","linux"}){
        if(!releaseSizeOn(none,t,"Release"))return 1;
        if(releaseSizeOn(none,t,"Debug"))return 2;
    }
    if(releaseSizeCmakeVar(none,"linux","Release")!=" -DAIVERSE_RELEASE_SIZE=ON")return 3;
    if(releaseSizeCmakeVar(none,"linux","Debug")!=" -DAIVERSE_RELEASE_SIZE=OFF")return 4;
    // Shared switch, per-target override wins.
    const Json off=Json::parse(R"({"packaging":{"optimizeSize":false,"targets":{"android":{"optimizeSize":true}}}})");
    if(releaseSizeOn(off,"linux","Release")||!releaseSizeOn(off,"android","Release"))return 5;
    const Json targetOff=Json::parse(R"({"packaging":{"targets":{"web":{"optimizeSize":false}}}})");
    if(releaseSizeOn(targetOff,"web","Release")||!releaseSizeOn(targetOff,"ios","Release"))return 6;
    if(releaseSizeOn(Json::parse(R"({"packaging":{"optimizeSize":true}})"),"web","Debug"))return 7;
    for(const char* bad:{R"({"packaging":{"optimizeSize":1}})",R"({"packaging":{"optimizeSize":"yes"}})",
                         R"({"packaging":{"targets":{"linux":{"optimizeSize":[]}}}})"}){
        if(!rejectsSize(bad,"linux"))return 8;
    }
    // Android: arm64-v8a only in Release, emulator ABI in Debug, explicit list wins and keeps its order.
    if(androidAbiFilters(none,"Release")!="'arm64-v8a'")return 9;
    if(androidAbiFilters(none,"Debug")!="'arm64-v8a', 'x86_64'")return 10;
    const Json both=Json::parse(R"({"packaging":{"targets":{"android":{"abis":["x86_64","arm64-v8a","x86_64"]}}}})");
    if(androidAbiFilters(both,"Release")!="'x86_64', 'arm64-v8a'"||androidAbiFilters(both,"Debug")!="'x86_64', 'arm64-v8a'")return 11;
    for(const char* bad:{R"({"packaging":{"targets":{"android":{"abis":[]}}}})",R"({"packaging":{"targets":{"android":{"abis":"arm64-v8a"}}}})",
                         R"({"packaging":{"targets":{"android":{"abis":["arm64"]}}}})",R"({"packaging":{"targets":{"android":{"abis":[64]}}}})"}){
        if(!rejectsAbis(bad))return 12;
    }
    // game.json "graphics" -> Vulkan module under "auto" (Windows, Linux, Android only).
    const Json vkAll=Json::parse(R"({"graphics":"vulkan"})");
    const Json vkSome=Json::parse(R"({"graphics":{"windows":"vulkan","android":"gl"}})");
    if(!projectRequestsVulkan(vkAll,"linux")||!projectRequestsVulkan(vkAll,"android")||projectRequestsVulkan(vkAll,"web")||projectRequestsVulkan(vkAll,"macos"))return 13;
    if(!projectRequestsVulkan(vkSome,"windows")||projectRequestsVulkan(vkSome,"android")||projectRequestsVulkan(vkSome,"linux"))return 14;
    if(projectRequestsVulkan(none,"linux")||projectRequestsVulkan(Json::parse(R"({"graphics":"gl"})"),"linux"))return 15;
    std::cout<<"PASS shipped build size packaging settings\n";
}
