#pragma once
#include "../data/Json.h"

namespace aiverse::game {
// Shared conservative admission for the packager and the simulation.
// Null and explicitly empty collections are absence. Unknown nonempty or
// malformed declarations retain the feature instead of silently pruning it.
inline bool hasScriptDeclaration(const Json& value) {
    return !value.isNull() && (!(value.isArray()||value.isObject())||value.size()!=0);
}
inline bool userScriptReference(const Json& data,int depth=0) {
    if(depth>Json::kMaxParseDepth)return true;
    if(data.isString())return data.str()=="script";
    if(data.isObject()){
        for(const auto& [key,value]:data.members()){
            if((key=="scripts"||key=="viewScripts"||key=="$scriptSources"||
                key=="commands"||key=="nativeModules"||key=="fn"||key=="scriptFn")
               &&hasScriptDeclaration(value))return true;
            if(userScriptReference(value,depth+1))return true;
        }
    }else if(data.isArray()){
        for(const auto& item:data.items())if(userScriptReference(item,depth+1))return true;
    }
    return false;
}
inline bool userScriptsModuleUsed(const Json& data) {
    return !data.isObject()||userScriptReference(data);
}
}
