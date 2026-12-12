#include "tools/aiversebuild/WebShaderWarmup.h"
#include <iostream>
using aiverse::Json;
using aiverse::build::webShaderWarmupCmakeVars;
using aiverse::build::webShaderWarmupMode;
static Json web(const std::string& value){
    return Json::parse("{\"packaging\":{\"targets\":{\"web\":{\"shaderWarmup\":"+value+"}}}}");
}
static bool rejects(const Json& game,const std::string& override){
    try{(void)webShaderWarmupMode(game,override);}
    catch(const std::runtime_error&){return true;}
    return false;
}
int main(){
    // No setting, or a setting for another target: the default (after-first-frame since 4.1.0, #427).
    for(const char* json:{"{}",R"({"packaging":{"targets":{"linux":{"shaderWarmup":"visible"}}}})"}){
        if(webShaderWarmupMode(Json::parse(json),"")!="after-first-frame")return 1;
    }
    if(std::string(aiverse::build::kWebShaderWarmupDefault)!="after-first-frame")return 9;
    if(webShaderWarmupCmakeVars(Json::parse("{}"),"")!=" -DAIVERSE_WEB_SHADER_WARMUP=after-first-frame")return 10;
    for(const char* mode:{"all","visible","after-first-frame"}){
        if(webShaderWarmupMode(web(std::string("\"")+mode+"\""),"")!=mode)return 2;
        // --shader-warmup wins over game.json.
        if(webShaderWarmupMode(web("\"all\""),mode)!=mode)return 3;
        if(webShaderWarmupMode(Json::parse("{}"),mode)!=mode)return 4;
    }
    if(webShaderWarmupCmakeVars(web("\"visible\""),"")!=" -DAIVERSE_WEB_SHADER_WARMUP=visible")return 5;
    if(webShaderWarmupCmakeVars(Json::parse("{}"),"after-first-frame")
       !=" -DAIVERSE_WEB_SHADER_WARMUP=after-first-frame")return 6;
    for(const char* value:{"null","true","1","[]","{}","\"\"","\"none\"","\"All\"","\"first-frame\""}){
        if(!rejects(web(value),""))return 7;
    }
    for(const char* override:{"none","VISIBLE","all "}){
        if(!rejects(Json::parse("{}"),override))return 8;
    }
    std::cout<<"PASS Web shader warmup packaging settings\n";
}
