// Real captures of runtime building functional modules. Runs the shared
// headless sandbox (Simulation + BuildingWorldRuntime + SpatialWorld + nav),
// and at selected fixed ticks renders the static runtime shell plus the
// AUTHORITATIVE leaf collider boxes of every door/gate/window/roof module
// (BuildingDualLeafOwner::leafBounds at the committed permille) with the
// headless Renderer3D path (CPU gfx device by default). Nothing is posed by hand.
//
// usage: aiverse_building_modules_capture <engine-root> <out-dir> [backend]
#include "engine/buildings/BuildingModuleRuntime.h"
#include "engine/buildings/RuntimeBuildingModel.h"
#include "engine/render/CameraPng.h"
#include "engine/render/HeadlessModelFrame.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::building;
using namespace aiverse::lib::systems;
namespace fs=std::filesystem;

static std::string readText(const fs::path& path){
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("missing "+path.filename().string());
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}

static StyledStructure compose(const BuildingWorldRuntime& rt){
    const auto* generated=rt.generatedResult(1);
    const auto* style=rt.sceneStyle(1);
    if(!generated||!style)throw std::runtime_error("scene not defined");
    StyledStructure out=generated->building; // runtime variant: no static leaves/panels
    auto& mesh=out.mesh;
    const int plate=style->structure.plate>=0?style->structure.plate:style->shell;
    const int glass=style->window.glass>=0?style->window.glass:plate;
    buildingStyleDetail::Mesher mesher(mesh.materials.size());
    for(const auto& pose:rt.committedPoses(1)){
        if(pose.physicalPermille==1000&&pose.kind!=BuildingFeatureKind::Window&&
           pose.kind!=BuildingFeatureKind::SlidingRoof)continue; // retracted into the wall
        const auto leaves=BuildingDualLeafOwner::leafBounds(pose.bounds,pose.physicalPermille,pose.kind);
        const int material=pose.kind==BuildingFeatureKind::Window?glass:plate;
        for(const auto& b:{leaves.first,leaves.second}){
            const auto f=[](Real v){return float(v.toDouble());};
            if(pose.kind==BuildingFeatureKind::Window){
                // thin glazed sash in the middle of the conservative slab
                const float dx=f(b.max.x)-f(b.min.x),dz=f(b.max.z)-f(b.min.z);
                const bool alongX=f(pose.bounds.max.x)-f(pose.bounds.min.x)>=f(pose.bounds.max.z)-f(pose.bounds.min.z);
                if(alongX){const float c=(f(b.min.z)+f(b.max.z))*0.5f;
                    mesher.box(material,f(b.min.x),f(b.min.y),c-0.06f,f(b.max.x),f(b.max.y),c+0.06f);}
                else{const float c=(f(b.min.x)+f(b.max.x))*0.5f;
                    mesher.box(material,c-0.06f,f(b.min.y),f(b.min.z),c+0.06f,f(b.max.y),f(b.max.z));}
                (void)dx;(void)dz;
            }else mesher.box(material,f(b.min.x),f(b.min.y),f(b.min.z),f(b.max.x),f(b.max.y),f(b.max.z));
        }
    }
    const auto base=uint32_t(mesh.vertices.size());
    mesh.vertices.insert(mesh.vertices.end(),mesher.v.begin(),mesher.v.end());
    for(size_t m=0;m<mesher.perMaterial.size();++m){
        if(mesher.perMaterial[m].empty())continue;
        StyledPart part;part.material=int(m);
        for(uint32_t i:mesher.perMaterial[m])part.indices.push_back(base+i);
        mesh.parts.push_back(std::move(part));
    }
    return out;
}

int main(int argc,char** argv){
    try{
        if(argc<3){std::fprintf(stderr,"usage: %s <engine-root> <out-dir> [backend]\n",argv[0]);return 2;}
        const fs::path root=argv[1],outDir=argv[2];
        const std::string backend=argc>3?argv[3]:"cpu"; // Renderer3D on the CPU gfx device (portable headless path)
        if(!render::headlessModelBackendAvailable(backend)){std::fprintf(stderr,"backend %s unavailable\n",backend.c_str());return 3;}
        fs::create_directories(outDir);
        BuildingModuleSandboxOptions o;
        o.styleJson=readText(root/"engine/assets/building-styles/scifi.json");
        o.recipe=readFunctionalBuildingRecipe(Json::parse(readText(root/"engine/assets/building-recipes/functional-modules.json")));
        o.ticks=120;
        o.script={
            {1,"entrance/0/0",BuildingModuleAction::Open,40},   // large gate, 25 ticks
            {1,"entrance/1/0",BuildingModuleAction::Open,100},  // door, 10 ticks
            {1,"window/2/0",BuildingModuleAction::Toggle,50},   // window sash, 20 ticks
            {1,"roof/3",BuildingModuleAction::Open,50},         // roof, 20 ticks
            {100,"entrance/1/0",BuildingModuleAction::Close,250},
        };
        auto run=moduleSandboxDetail::start(o);
        const std::vector<uint32_t> shots{0,14,30,50,70,90,110,120};
        Json summary=Json::array();
        // v0: front + left (gate, door, window), v1: front + right, v2: high view onto the roof.
        const std::vector<std::pair<float,float>> views{{-2.32f,0.35f},{2.12f,0.35f},{0.55f,0.9f}};
        for(uint32_t t=0;t<=o.ticks;++t){
            if(std::find(shots.begin(),shots.end(),t)!=shots.end()){
                const auto shell=compose(*run.game->runtime);
                auto model=runtimeBuildingModel(shell,"building-modules-t"+std::to_string(t));
                Json row=Json::object(),mods=Json::array();
                row.set("tick",Json::number(int64_t(t)));
                for(const auto& m:run.game->runtime->moduleStates(1))mods.push(buildingModuleStateJson(m));
                row.set("modules",std::move(mods));
                for(size_t v=0;v<views.size();++v){
                    const auto pixels=render::renderHeadlessModelFrame(*model,backend,960,640,views[v].first,views[v].second);
                    const auto name="building-modules-t"+std::to_string(t)+"-v"+std::to_string(v)+".png";
                    if(!render::cameraWritePngRgba8((outDir/name).string(),960,640,pixels))
                        throw std::runtime_error("png write failed");
                    row.set("image"+std::to_string(v),Json::string(name));
                }
                summary.push(std::move(row));
                std::printf("captured tick %u\n",t);
            }
            if(t==o.ticks)break;
            moduleSandboxDetail::drive(run,o,t,nullptr);
            run.sim->step();
            if(!run.game->runtime->ready())throw std::runtime_error("runtime faulted: "+run.game->runtime->lastError());
        }
        std::ofstream(outDir/"building-modules-captures.json")<<summary.dump(2)<<"\n";
        run.game->runtime->shutdown();
        std::puts("building modules capture: PASS");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"building modules capture FAIL: %s\n",e.what());
        return 1;
    }
}
