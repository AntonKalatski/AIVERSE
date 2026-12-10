// Validate a recorded authored lift trip through the existing native glTF
// loader and animation sampler. The recording is presentation-only.
// Optional CPU thumbnails are captured through the shared headless tool;
// never interpret them as Renderer3D/Metal acceptance.
#include "engine/render/Model.h"
#include "engine/render/Animation.h"
#include "engine/data/Json.h"
#ifdef AIVERSE_BIM_REPLAY_CAPTURE
#include "engine/render/CameraPng.h"
#include "engine/render/HeadlessModelFrame.h"
#endif
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
namespace fs=std::filesystem;
static void check(bool accepted,const char* why){if(!accepted)throw std::runtime_error(why);}
static std::string read(const fs::path& path,size_t limit){
    const auto size=fs::file_size(path);
    check(size>0&&size<=limit,"Replay input exceeds size budget");
    std::string bytes(size,'\0');
    std::ifstream in(path,std::ios::binary);
    check(bool(in.read(bytes.data(),bytes.size())),"Replay input read failed");
    check(in.peek()==std::char_traits<char>::eof(),"Replay input changed during read");
    return bytes;
}
static float3 point(const Json& p){
    check(p.isArray()&&p.size()==3,"Invalid replay point");
    float v[3]{};
    for(size_t i=0;i<3;++i){
        const auto d=p[i].toDouble();
        check(p[i].isNumber()&&std::isfinite(d)&&std::abs(d)<=100000.,"Invalid replay coordinate");
        v[i]=float(d);
    }
    return {v[0],v[1],v[2]};
}
static bool near(float3 a,float3 b){
    return std::abs(a.x-b.x)<=1e-4f&&std::abs(a.y-b.y)<=1e-4f&&std::abs(a.z-b.z)<=1e-4f;
}
static Pose at(const Model& model,size_t i){
    Pose pose;bindPose(model,pose);
    // Exact 20 Hz sample times, identical float representation to glTF keys.
    sampleClip(model.clips.front(),float(double(i)/20.),pose);return pose;
}
int main(int argc,char** argv){
    try{
        check(argc==3||argc==4,"Usage: aiverse_bim_lift_replay_check <recording.glb> <trace.json> [new-capture-dir]");
#ifndef AIVERSE_BIM_REPLAY_CAPTURE
        check(argc==3,"CPU capture not built; enable AIVERSE_BUILD_TOOLS");
#endif
        const auto trace=Json::parse(read(argv[2],16u*1024u*1024u));
        check(trace.getStr("format")=="hospital-native-lift-trace"&&
              trace.getInt("schema")==1&&trace.getBool("synthetic")&&trace.getInt("tickRate")==20,
              "Invalid synthetic trace header");
        const auto& frames=trace["frames"];
        check(frames.isArray()&&frames.size()>=2&&frames.size()<=500,"Replay frame budget");
        const auto glb=read(argv[1],32u*1024u*1024u);
        check(glb.size()>=28&&glb.compare(0,4,"glTF")==0,"Expected a binary glTF recording");
        std::vector<std::string> warnings;
        auto model=loadGltf("lift-trip.glb",glb,[](const std::string&,std::string&){return false;},&warnings);
        check(model&&warnings.empty()&&model->clips.size()==1&&model->nodes.size()==19&&
              model->skins.empty(),"Unexpected native replay model");
        const auto& clip=model->clips.front();
        check(std::abs(clip.duration-float(double(frames.size()-1)/20.))<1e-4f,
              "Native clip duration differs from tick trace");
        std::map<std::string,size_t> byName;
        for(size_t i=0;i<model->nodes.size();++i){
            const auto& node=model->nodes[i];
            check(node.parent<0&&node.mesh>=0&&byName.emplace(node.name,i).second,
                  "Unexpected replay node hierarchy or identity");
        }
        check(byName.contains("synthetic-equipment-marker")&&byName.contains("synthetic-landing-0")&&
              byName.contains("synthetic-landing-1"),"Missing synthetic marker or floor");
        const auto marker=byName.at("synthetic-equipment-marker");
        std::set<int> animated;
        for(const auto& ch:clip.channels)
            check(ch.path==AnimChannel::Translation&&ch.interp==AnimChannel::Step&&
                  ch.comps==3&&ch.times.size()==frames.size()&&ch.values.size()==frames.size()*3&&
                  ch.node>=0&&size_t(ch.node)<model->nodes.size()&&animated.insert(ch.node).second,
                  "Unexpected native clip channel");
        check(animated.contains(int(marker)),"Missing animated equipment marker");
        const auto offset=at(*model,0)[marker].t-point(frames[size_t(0)]["actorM"]);
        bool rode=false,finished=false;size_t rideFrame=0;
        const auto startTick=frames[size_t(0)].getInt("tick",-1);
        check(startTick>=0,"Invalid native start tick");
        for(size_t i=0;i<frames.size();++i){
            const auto& frame=frames[i];
            check(frame.getInt("tick",-1)==startTick+int64_t(i),"Native ticks not consecutive");
            const auto pose=at(*model,i);
            const auto& nodes=frame["nodes"];
            check(nodes.isArray()&&nodes.size()==16,"Invalid authored node inventory");
            std::set<std::string> seen;
            for(const auto& row:nodes.items()){
                const auto id=row.getStr("id");
                const auto found=byName.find(id);
                check(found!=byName.end()&&found->second!=marker&&id!="synthetic-landing-0"&&
                      id!="synthetic-landing-1"&&seen.insert(id).second,"Invalid authored node ID");
                check(near(pose[found->second].t,point(row["translationM"])),
                      "Native animation pose differs from committed lift trace");
            }
            check(near(pose[marker].t,point(frame["actorM"])+offset),
                  "Native animation marker differs from committed ECS trace");
            if(frame.getBool("riding")){rode=true;rideFrame=i;}
            if(i+1==frames.size())finished=frame.getInt("agentPhase")==7&&
                !frame.getBool("riding")&&frame.getInt("queuedTrips")==0;
        }
        check(rode&&finished,"Trace does not end with completed rider trip");
#ifdef AIVERSE_BIM_REPLAY_CAPTURE
        if(argc==4){
            const fs::path dir=argv[3];
            check(fs::create_directory(dir),"Capture directory must be new");
            // CPU thumbnail path only. Recompute bounds from native sampled
            // node transforms; no geometry or motion reconstructed from trace.
            for(const auto& [label,i]:std::vector<std::pair<std::string,size_t>>{
                    {"start",0},{"ride",rideFrame},{"arrived",frames.size()-1}}){
                const auto pose=at(*model,i);
                for(size_t n=0;n<pose.size();++n)model->nodes[n].t=pose[n].t;
                model->markGeometryChanged();model->finalize();
                const auto pixels=renderHeadlessModelFrame(*model,"cpu",960,720,0.65f,.32f);
                check(cameraWritePngRgba8((dir/(label+".png")).string(),960,720,pixels),"CPU thumbnail write failed");
            }
        }
#endif
        std::cout<<"Native glTF replay parity PASS: "<<frames.size()<<" ticks, "<<model->nodes.size()<<" nodes\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"Native replay check failed: "<<e.what()<<"\n";return 1;}
}
