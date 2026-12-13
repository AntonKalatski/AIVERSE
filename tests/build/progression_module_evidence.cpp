#include "tools/aiversebuild/SimModuleEvidence.h"
#include <iostream>
using aiverse::Json;
using aiverse::build::progressionModuleUsed;
int main(){
    for(const char* json:{"{}",R"({"progression":null})",R"({"topDown":{}})"})
        if(progressionModuleUsed(Json::parse(json)))return 1;
    for(const char* json:{R"({"progression":{}})",R"({"progression":{"enabled":false}})",
                         R"({"progression":false})",R"({"progression":[]})"})
        if(!progressionModuleUsed(Json::parse(json)))return 2;
    const auto map=Json::parse(R"({"rules":{"progression":{}}})");
    if(!progressionModuleUsed(map["rules"]))return 3;
    using aiverse::build::builtinComputerModuleUsed;
    for(const char* json:{"{}",R"({"players":[]})",R"({"players":[{}]})",
                          R"({"players":[{"controller":"computer"}]})",
                          R"({"players":[{"controller":"unknown"}]})",
                          R"({"players":[{"controller":"human"}],"generate":{}})",
                          R"({"players":[{"controller":"human"}],"world":{"bodies":[{"generate":{}}]}})"})
        if(!builtinComputerModuleUsed(Json::parse(json)))return 4;
    if(builtinComputerModuleUsed(Json::parse(R"({"players":[{"controller":"human"},{"controller":"empty"}]})")))return 5;
    using aiverse::build::actorSystemsModuleUsed;
    for(const char* json:{"{}",R"({"players":[{"controller":"human"}],"tiles":[]})"})
        if(actorSystemsModuleUsed(Json::parse(json)))return 6;
    for(const char* json:{"null",R"({"colliders":[],"spawns":[]})",R"({"spawns":[]})",
                          R"({"colliders":false})",R"({"generate":{}})",
                          R"({"world":{"bodies":[{"generate":{}}]}})"})
        if(!actorSystemsModuleUsed(Json::parse(json)))return 7;
    using aiverse::build::voxelSystemsModuleUsed;
    for(const char* json:{"{}",R"({"voxelGame":null})",R"({"progression":{}})"})
        if(voxelSystemsModuleUsed(Json::parse(json)))return 8;
    for(const char* json:{"null",R"({"voxelGame":{}})",R"({"voxelGame":{"enabled":false}})",
                          R"({"voxelGame":false})",R"({"voxelGame":[]})"})
        if(!voxelSystemsModuleUsed(Json::parse(json)))return 9;
    using aiverse::build::directControlModuleUsed;
    for(const char* json:{"{}",R"({"topDown":null})",R"({"progression":{}})"})
        if(directControlModuleUsed(Json::parse(json)))return 10;
    for(const char* json:{"null",R"({"topDown":{}})",R"({"topDown":false})",R"({"topDown":[]})"})
        if(!directControlModuleUsed(Json::parse(json)))return 11;
    using aiverse::game::userScriptsModuleUsed;
    for(const char* json:{"{}",R"({"scripts":[],"viewScripts":[],"commands":{},"$scriptSources":{}})",R"({"waves":[{"tick":1}],"triggers":[{"actions":[{"type":"win"}]}]})"})
        if(userScriptsModuleUsed(Json::parse(json)))return 12;
    for(const char* json:{"null",R"({"scripts":["scripts/main.lua"]})",R"({"scripts":false})",
                         R"({"viewScripts":["scripts/ui.lua"]})",R"({"$scriptSources":{"scripts/std/victory.lua":"..."}})",
                         R"({"commands":{"use":{"native":"n"}}})",R"({"nativeModules":["n"]})",
                         R"({"rules":{"abilities":[{"effects":[{"type":"script"}]}]}})",
                         R"({"triggers":[{"actions":[{"type":"script","fn":"event"}]}]})",
                         R"({"raid":{"points":[{"fn":"veto"}]}})"})
        if(!userScriptsModuleUsed(Json::parse(json)))return 13;
    using aiverse::build::raidModuleUsed;
    using aiverse::build::raidMapModuleUsed;
    for(const char* json:{"{}",R"({"raid":null,"items":[]})",R"({"inventory":{}})"})
        if(raidModuleUsed(Json::parse(json))||raidMapModuleUsed(Json::parse(json)))return 14;
    for(const char* json:{"null",R"({"raid":{}})",R"({"raid":false})",R"({"raid":[]})"})
        if(!raidModuleUsed(Json::parse(json))||!raidMapModuleUsed(Json::parse(json)))return 15;
    for(const char* json:{R"({"generate":{}})",R"({"world":{"bodies":[{"generate":{}}]}})"})
        if(!raidMapModuleUsed(Json::parse(json)))return 16;
    using aiverse::build::drivingModuleUsed;
    using aiverse::build::drivingMapModuleUsed;
    for(const char* json:{"{}",R"({"driving":null})",R"({"roadNetwork":{},"decks":[],"surfaces":[]})",R"({"vehicles":{},"vehicleTypes":{}})"})
        if(drivingModuleUsed(Json::parse(json))||drivingMapModuleUsed(Json::parse(json)))return 17;
    for(const char* json:{"null",R"({"driving":{}})",R"({"driving":false})",R"({"traffic":{}})",R"({"race":{}})"})
        if(!drivingModuleUsed(Json::parse(json))||!drivingMapModuleUsed(Json::parse(json)))return 18;
    for(const char* json:{R"({"race":null})",R"({"generate":{}})",R"({"world":{"bodies":[{"generate":{}}]}})"})
        if(!drivingMapModuleUsed(Json::parse(json)))return 19;
    using aiverse::build::roadsMapModuleUsed;
    for(const char* json:{"{}",R"({"rules":{"roadNetwork":{}}})",R"({"roadNetwork":null,"tiles":{}})"})
        if(roadsMapModuleUsed(Json::parse(json)))return 20;
    for(const char* json:{"null",R"({"roadNetwork":{}})",R"({"roadNetwork":[]})",R"({"generate":{}})",
                          R"({"world":{"bodies":[{"generate":{}}]}})"})
        if(!roadsMapModuleUsed(Json::parse(json)))return 21;
    using aiverse::build::view2DModuleUsed;
    using aiverse::build::view2DMapModuleUsed;
    for(const char* json:{"{}",R"({"types":{"tank":{"view":{"model":"tank.glb"}}}})",R"({"types":{"a":{"sprite":null}}})"})
        if(view2DModuleUsed(Json::parse(json)))return 22;
    for(const char* json:{"null",R"({"types":[]})",R"({"types":{"a":{"sprite":{"sheet":"a.png"}}}})",
                          R"({"types":{"a":{"view":{"sprite":{}}}}})",R"({"types":{"a":{"sprite":false}}})"})
        if(!view2DModuleUsed(Json::parse(json)))return 23;
    for(const char* json:{"{}",R"({"tiles":null,"roadNetwork":{}})"})
        if(view2DMapModuleUsed(Json::parse(json)))return 24;
    for(const char* json:{"null",R"({"tiles":{"tileset":"t.json"}})",R"({"tiles":[]})",R"({"generate":{}})",
                          R"({"world":{"bodies":[{"generate":{}}]}})"})
        if(!view2DMapModuleUsed(Json::parse(json)))return 25;
    std::cout<<"PASS progression, built-in computer player, actor, voxel, direct-control, user-script, raid, driving, roads and 2d-view module evidence\n";
}
