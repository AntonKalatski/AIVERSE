// Building functional modules: runtime open/close/toggle with speed for
// doors, gates, operable windows and the sliding roof. Runs the REAL owners
// (Simulation, BuildingWorldRuntime, BuildingDualLeafOwner, SpatialWorld,
// regional nav::Mesh) through the shared headless sandbox. Genre-neutral.
#include "engine/buildings/BuildingModuleRuntime.h"
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::building;
using namespace aiverse::lib::systems;

#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)

static std::string readText(const std::string& path){
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("missing "+path);
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
static std::string root=".";
static FunctionalBuildingRecipe recipe(){
    return readFunctionalBuildingRecipe(Json::parse(readText(root+"/engine/assets/building-recipes/functional-modules.json")));
}
static BuildingModuleSandboxOptions baseOptions(){
    BuildingModuleSandboxOptions o;
    o.styleJson=readText(root+"/engine/assets/building-styles/scifi.json");
    o.recipe=recipe();
    return o;
}
static const BuildingModuleState& find(const std::vector<BuildingModuleState>& all,const std::string& id){
    for(const auto& m:all)if(m.socketId==id)return m;
    throw std::runtime_error("missing module "+id);
}
static size_t indexOf(const std::vector<BuildingModuleState>& all,const std::string& id){
    for(size_t i=0;i<all.size();++i)if(all[i].socketId==id)return i;
    throw std::runtime_error("missing module "+id);
}

static void graphOperableWindow(){
    auto r=recipe();
    RuntimeBuildingGenerator generator;
    CHECK(generator.registerStyleJson(readText(root+"/engine/assets/building-styles/scifi.json")));
    const auto style=generator.styleIds().front();
    const auto built=generator.generateRecipe(style,r);
    CHECK(built);
    const auto& graph=built.structureGraph;
    bool window=false;
    for(const auto& s:graph.sockets)if(s.kind==BuildingFeatureKind::Window){window=true;CHECK(s.operable&&buildingOperableSocket(s));}
    CHECK(window);
    size_t sash=0,pane=0;
    for(const auto& solid:graph.solids){
        if(solid.featureIndex!=2)continue;
        sash+=solid.part==BuildingGraphPart::DoorLeaf;
        pane+=solid.part==BuildingGraphPart::WindowPane;
    }
    CHECK(sash>0&&pane>0);
    // Non-operable windows stay static glazing with no moving leaf.
    r.features[2].operable=false;
    const auto fixedWindow=generator.generateRecipe(style,r);
    CHECK(fixedWindow);
    for(const auto& solid:fixedWindow.structureGraph.solids)
        CHECK(!(solid.featureIndex==2&&solid.part==BuildingGraphPart::DoorLeaf));
    std::vector<BuildingAperturePose> poses;
    CHECK(buildingAuthoredAperturePoses(fixedWindow,{},0,poses));
    CHECK(poses.size()==3);
    // The flag is window-only.
    auto bad=recipe();bad.features[1].operable=true;
    CHECK(!generator.generateRecipe(style,bad));
    // Window leaf geometry: halves split horizontally, rise together.
    const world::Bounds b{{0_fx,1_fx,0_fx},{2_fx,2_fx,Real::fromRatio(9,25)}};
    const auto closed=BuildingDualLeafOwner::leafBounds(b,0,BuildingFeatureKind::Window);
    const auto half=BuildingDualLeafOwner::leafBounds(b,500,BuildingFeatureKind::Window);
    CHECK(closed.first.max.x==1_fx&&closed.second.min.x==1_fx);
    CHECK(half.first.min.y==Real::fromRatio(3,2)&&half.second.max.y==Real::fromRatio(5,2));
    CHECK(half.first.min.x==0_fx&&half.second.max.x==2_fx);
    std::puts("operable window graph + leaf geometry: PASS");
}

static void presentationWindow(){
    auto r=recipe();
    RuntimeBuildingGenerator generator;
    CHECK(generator.registerStyleJson(readText(root+"/engine/assets/building-styles/scifi.json")));
    const auto id=generator.styleIds().front();
    const auto built=generator.generateRecipe(id,r);
    std::vector<BuildingAperturePose> poses;
    CHECK(buildingAuthoredAperturePoses(built,{},0,poses));
    CHECK(poses.size()==4);
    BuildingAperturePresentation view;
    CHECK(view.initialize(poses,*generator.style(id)));
    auto raised=poses;
    for(auto& p:raised)if(p.kind==BuildingFeatureKind::Window){p.physicalPermille=1000;p.open=true;}
    CHECK(view.acceptPhysicalStep(raised,1,1));
    const auto frame=view.interpolate(1000);
    CHECK(frame.valid&&frame.leaves.size()==8);
    for(const auto& leaf:frame.leaves){
        const auto pose=std::find_if(poses.begin(),poses.end(),[&](const auto& p){return p.socketId==leaf.socketId;});
        if(pose->kind!=BuildingFeatureKind::Window){CHECK(leaf.worldPosition.y==pose->bounds.min.y);continue;}
        CHECK(leaf.worldPosition.y==pose->bounds.max.y); // raised by the sash height
    }
    std::puts("operable window presentation: PASS");
}

static void runtimeModules(){
    auto o=baseOptions();
    o.ticks=80;
    o.defaultStepPermille=100;
    o.script={
        {1,"entrance/1/0",BuildingModuleAction::Open,0},     // door, default 10 ticks
        {1,"entrance/0/0",BuildingModuleAction::Toggle,250}, // gate, 4 ticks (queued after the door)
        {2,"window/2/0",BuildingModuleAction::Open,50},      // window, 20 ticks
        {3,"roof/3",BuildingModuleAction::Toggle,200},       // roof, 5 ticks
        {50,"entrance/1/0",BuildingModuleAction::Toggle,125},// door closes, 8 ticks
    };
    const auto r=runBuildingModuleSandbox(o);
    if(!r.ok)std::cerr<<"sandbox: "<<r.error<<"\n";
    CHECK(r.ok&&r.rejected.empty());
    CHECK(r.initial.size()==4);
    for(const auto& m:r.initial)CHECK(m.physicalPermille==0&&!m.open&&!m.moving&&!m.traversable);
    const auto door=indexOf(r.initial,"entrance/1/0");
    const auto window=indexOf(r.initial,"window/2/0");
    CHECK(find(r.initial,"window/2/0").kind==BuildingFeatureKind::Window);
    // Closed apertures block the real SpatialWorld and native navigation.
    CHECK(!r.samples.front().passable[door]&&!r.samples.front().passable[window]);
    bool doorWasBlockedOnNav=false,doorNavigable=false,sawMovingSpeed=false;
    uint32_t doorOpenedAt=0,windowOpenedAt=0,doorClosedAt=0;
    for(const auto& s:r.samples){
        const auto& d=s.modules[door];
        const auto& w=s.modules[window];
        if(s.navigable[door]==0)doorWasBlockedOnNav=true;
        if(d.open&&!doorOpenedAt)doorOpenedAt=s.tick;
        if(w.open&&!windowOpenedAt)windowOpenedAt=s.tick;
        if(doorOpenedAt&&!d.moving&&d.physicalPermille==0&&!doorClosedAt&&s.tick>50)doorClosedAt=s.tick;
        if(d.traversable){CHECK(s.passable[door]);if(s.navigable[door]==1)doorNavigable=true;}
        if(w.moving){CHECK(w.stepPermille==50);sawMovingSpeed=true;}
        CHECK(d.open==(d.physicalPermille==1000));
    }
    CHECK(doorWasBlockedOnNav&&doorNavigable&&sawMovingSpeed);
    CHECK(doorOpenedAt>=10&&doorOpenedAt<=13);
    CHECK(windowOpenedAt>doorOpenedAt);
    CHECK(doorClosedAt>=58&&doorClosedAt<=70);
    const auto& last=r.samples.back().modules;
    CHECK(last[door].physicalPermille==0&&!r.samples.back().passable[door]);
    CHECK(find(last,"entrance/0/0").open&&find(last,"roof/3").open&&last[window].open);
    CHECK(r.samples.back().passable[window]);
    // Events: every module started and reached its endpoint exactly once.
    auto count=[&](const std::string& id,BuildingModuleEventKind k){
        size_t n=0;for(const auto& e:r.events)n+=e.socketId==id&&e.kind==k;return n;
    };
    for(const auto* id:{"entrance/0/0","entrance/1/0","window/2/0","roof/3"}){
        CHECK(count(id,BuildingModuleEventKind::StartedOpening)==1);
        CHECK(count(id,BuildingModuleEventKind::Opened)==1);
    }
    CHECK(count("entrance/1/0",BuildingModuleEventKind::StartedClosing)==1);
    CHECK(count("entrance/1/0",BuildingModuleEventKind::Closed)==1);
    CHECK(r.replayChecked&&r.replayMatches&&r.restoreMatches);
    std::puts("runtime modules open/close/toggle/speed + collision + nav + replay: PASS");
}

static void obstructionStalls(){
    auto o=baseOptions();
    o.ticks=60;
    o.script={{1,"entrance/1/0",BuildingModuleAction::Open,250},
              {10,"entrance/1/0",BuildingModuleAction::Close,250}};
    o.blockers={{"entrance/1/0",8,30}};
    const auto r=runBuildingModuleSandbox(o);
    if(!r.ok)std::cerr<<"sandbox: "<<r.error<<"\n";
    CHECK(r.ok);
    size_t stalls=0,closed=0;uint32_t closedTick=0;
    for(const auto& e:r.events){
        if(e.socketId!="entrance/1/0")continue;
        if(e.kind==BuildingModuleEventKind::Stalled){stalls++;CHECK(e.tick<=31);}
        if(e.kind==BuildingModuleEventKind::Closed){closed++;closedTick=e.tick;}
    }
    CHECK(stalls>0&&closed==1&&closedTick>30);
    std::puts("swept obstruction stalls closing until the body leaves: PASS");
}

static void commandEnvelope(){
    auto o=baseOptions();
    auto run=moduleSandboxDetail::start(o);
    auto& rt=*run.game->runtime;
    const auto actor=run.game->operatorEntity;
    CHECK(!rt.makeModuleCommand(1,"entrance/1/0",actor,1,BuildingModuleAction::Open,251));
    CHECK(!rt.makeModuleCommand(1,"missing",actor,1,BuildingModuleAction::Open));
    const auto toggle=rt.makeModuleCommand(1,"entrance/1/0",actor,1,BuildingModuleAction::Toggle,40);
    CHECK(toggle&&toggle->param==kBuildingModuleToggleParam&&toggle->args.size()==4&&toggle->args[3]==40);
    const auto legacy=rt.makeCommand(1,"entrance/1/0",actor,1,true);
    CHECK(legacy&&legacy->param==1&&legacy->args.size()==3);
    CHECK(buildingModuleStepForDuration(1500,20)==34);
    CHECK(buildingModuleStepForDuration(0,20)==250);
    // Disk save/load in the middle of a motion (lockstep checkpoint v2).
    auto c=*toggle;c.tick=run.sim->tick();c.seq=1;run.sim->inject(c);
    for(int i=0;i<5;++i)run.sim->step();
    const auto moving=rt.moduleState(1,"entrance/1/0");
    CHECK(moving&&moving->moving&&moving->targetOpen&&moving->stepPermille==40);
    const auto* record=buildingEcsSceneState(run.sim->world(),1);
    CHECK(record&&record->leaves.size()==4);
    const std::string bytes=run.sim->serialize();
    CHECK(!bytes.empty());
    for(int i=0;i<30;++i)run.sim->step();
    const auto expected=run.sim->checksum();
    CHECK(rt.moduleState(1,"entrance/1/0")->open);
    CHECK(run.sim->deserialize(bytes));
    CHECK(rt.ready());
    const auto restored=rt.moduleState(1,"entrance/1/0");
    CHECK(restored&&restored->moving&&restored->stepPermille==40&&
          restored->physicalPermille==moving->physicalPermille);
    for(int i=0;i<30;++i)run.sim->step();
    CHECK(run.sim->checksum()==expected);
    CHECK(rt.shutdown());
    // v1 canonical records (no direction/speed) still load.
    BuildingEcsSceneCollection v1;v1.namespaceFingerprint=7;
    BuildingEcsWorldState scene;scene.sceneId=3;scene.leaves.push_back({"entrance/0/0",500,2,false,false});
    v1.scenes.emplace(3,scene);v1.contentHashes.emplace(3,9);
    std::string raw;{Archive w(&raw);w.formatVersion=1;io(w,v1);CHECK(w.ok());}
    BuildingEcsSceneCollection back;{Archive rd(raw);rd.formatVersion=1;io(rd,back);CHECK(rd.ok());}
    CHECK(back.scenes.at(3).leaves.at(0).physicalPermille==500&&!back.scenes.at(3).leaves.at(0).targetOpen);
    std::puts("command envelope, speed conversion, disk save/load mid-motion, v1 records: PASS");
}

int main(int argc,char** argv){
    try{
        if(argc>1)root=argv[1];
        graphOperableWindow();
        presentationWindow();
        runtimeModules();
        obstructionStalls();
        commandEnvelope();
        std::puts("building functional modules: PASS");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"building functional modules FAIL: %s\n",e.what());
        return 1;
    }
}
