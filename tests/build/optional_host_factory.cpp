#include "engine/game/GameCore.h"
#include <iostream>
#include <stdexcept>
#include <string_view>

using aiverse::Json;
using aiverse::game::GameCore;

static bool rejected(const Json& rules,const Json& map,std::string_view expected) {
    try {
        (void)GameCore::makeHostSystems(rules,map);
        return false;
    } catch(const std::runtime_error& e) {
        return std::string_view(e.what()).find(expected)!=std::string_view::npos;
    }
}

int main(){
    const auto empty=Json::object();
    const auto actor=Json::parse(R"({"colliders":[],"spawns":[]})");
    const auto voxel=Json::parse(R"({"voxelGame":{}})");
    if(GameCore::makeHostSystems(empty,empty))return 1;
    if(!rejected(empty,actor,"actor-systems"))return 2;
    if(!rejected(voxel,empty,"voxel-systems"))return 3;
    // The enabled factory historically selects world-space maps first.
    if(!rejected(voxel,actor,"actor-systems"))return 4;
    std::cout<<"PASS packaged host factory rejects omitted hosts without falling back to grid\n";
}
