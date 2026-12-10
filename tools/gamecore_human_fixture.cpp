// Prepare a disposable human-only acceptance map without changing number
// literals, rules, or scripts. Use the actual engine JSON dialect.
#include "engine/data/Json.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using aiverse::Json;
namespace fs=std::filesystem;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void write(const fs::path& path,const Json& value){
    std::ofstream out(path,std::ios::binary);
    out<<value.dump(2)<<'\n';
    require(bool(out),"fixture write failed");
}
bool hasParent(const fs::path& path){
    for(const auto& part:path)if(part=="..")return true;
    return false;
}
size_t makeFixture(const fs::path& src,const fs::path& dest){
    require(!fs::exists(dest),"fixture destination already exists");
    auto manifest=Json::parseFile((src/"game.json").string());
    require(manifest["maps"].isArray()&&manifest["maps"].size()>0&&manifest["maps"][0].isObject(),"expected explicit map list");
    auto row=manifest["maps"][0];
    const fs::path relative=row.getStr("file");
    require(!relative.empty()&&!relative.is_absolute()&&!hasParent(relative),"invalid map path");
    auto map=Json::parseFile((src/relative).string());
    require(map["players"].isArray()&&map["players"].size()>0,"fixture requires explicit seats");
    for(const auto& player:map["players"].items()){
        require(player.isObject(),"invalid seat");
        require(player["waves"].isNull()||(player["waves"].isArray()&&player["waves"].size()==0),"fixture requires normal seats");
    }
    for(const char* key:{"colliders","spawns","generate"})
        require(map[key].isNull(),"fixture must be a non-generated grid map");
    for(const auto& body:map["world"]["bodies"].items())
        require(body["generate"].isNull(),"fixture must not generate a map body");
    for(auto& player:map.member("players").itemsMut())
        player.set("controller",Json::string("human"));
    const auto fixture=relative.parent_path()/(relative.stem().string()+"-gamecore-human-only"+relative.extension().string());
    require(!fs::exists(src/fixture),"fixture path already used");
    fs::copy(src,dest,fs::copy_options::recursive);
    write(dest/fixture,map);
    row.set("file",Json::string(fixture.generic_string()));
    row.set("id",Json::string("gamecore-human-only"));
    row.set("title",Json::string("GameCore human-only acceptance"));
    const size_t index=manifest["maps"].size();
    manifest.member("maps").push(std::move(row));
    write(dest/"game.json",manifest);
    return index;
}
}
int main(int argc,char** argv){
    try{
        require(argc==3,"usage: gamecore-fixture-tool SOURCE DEST");
        std::cout<<makeFixture(argv[1],argv[2])<<'\n';
        return 0;
    }catch(const std::exception& e){std::cerr<<"fixture: "<<e.what()<<'\n';return 1;}
}
