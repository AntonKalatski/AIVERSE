// Use engine JSON semantics for catalog projects: // comments, trailing
// commas, and exact number literals. The deliberately malformed map itself
// must remain raw invalid bytes so the runtime parser really throws.
#include "engine/data/Json.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using aiverse::Json;
namespace fs=std::filesystem;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void write(const fs::path& path,const std::string& value){
    std::ofstream out(path,std::ios::binary);
    out<<value;
    require(bool(out),"fixture write failed");
}
size_t prepare(const fs::path& source,const fs::path& dest){
    require(!fs::exists(dest),"fixture destination already exists");
    auto manifest=Json::parseFile((source/"game.json").string());
    const auto& maps=manifest["maps"];
    require(maps.isArray()&&maps.size()>0&&maps[0].isObject()&&!maps[0].getStr("file").empty(),
            "fixture requires a valid first map entry");
    const std::string broken="maps/exception-contract-broken.json";
    require(!fs::exists(source/broken),"fixture path already exists");
    for(const auto& map:maps.items())require(map.getStr("file")!=broken,"fixture map already listed");
    const size_t index=maps.size();
    auto row=Json::object();
    row.set("file",Json::string(broken));
    row.set("title",Json::string("Invalid JSON acceptance fixture"));
    manifest.member("maps").push(std::move(row));
    fs::copy(source,dest,fs::copy_options::recursive);
    fs::create_directories((dest/broken).parent_path());
    write(dest/broken,"{ broken");
    write(dest/"game.json",manifest.dump(2)+"\n");
    return index;
}
}
int main(int argc,char** argv){
    try{
        require(argc==3,"usage: exception-fixture-tool SOURCE DEST");
        std::cout<<prepare(argv[1],argv[2])<<'\n';
        return 0;
    }catch(const std::exception& e){std::cerr<<"fixture: "<<e.what()<<'\n';return 1;}
}
