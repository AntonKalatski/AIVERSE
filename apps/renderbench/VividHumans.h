// VIVID digital humans in renderbench recipes ("vivid"): presentation only, no simulation state.
// Kinds:
//   "imported" - a MetaHuman (or other ARKit-blendshape) glTF/GLB export from a LOCAL package (never in the
//                repository): render::loadModel, vivid::adaptMetaHuman (roles, hidden eye shells, ARKit
//                coverage), the companion mh_materials.json (applyMetaHumanMaterialSpec), VIVID skin / eye /
//                hair BRDFs (applyHumanAppearance with the recipe "look" values), buildMetaHumanRig /
//                applyMetaHumanRig (half/twist joints, jaw and eyes from the ARKit channels), facial
//                channels -> the mesh's ARKit morph targets (MorphBinding over namedMorphRoutes).
//                Missing or unreadable package: the entry's "fallback" (procedural) is used and logged.
//   "bust" / "figure" - VIVID's procedural reference (HumanCreatorWorkbench + applyHumanCreatorEdit, the
//                human_edit transaction; buildPreview), CpuActorStream facial morphs, draped groom cards.
// Per frame, as a pure function of the bench clock (frame-stepped captures reproduce):
//   body   - walkers: MotionWeave's shared walk generator (humanWalkPreviewClip: stance feet baked with
//            two-bone IK) blended with the preview idle (humanPreviewClip) along a closed path with stops;
//            standing figures: the idle; busts: humanBustIdleClip
//   face   - humanIdleFace (blinks, saccades, optional emotion / viseme cycle) -> FaceController
// Streaming: with "cell": "<streaming cell id>" the humans follow that cell of BenchStreaming.h:
// CPU assets are built on a worker when the cell starts loading, uploaded on the owner thread, drawn
// while it is resident and released after the GPU fence of the last frame that drew them once it is
// unloaded. Without streaming (or AIVERSE_STREAMING=off) they are built at load.
// Recipe:
//   "vivid": {"groomQuality": "low|medium|high", "cardHalfWidthMeters": 0.006, "cell": "hall-range", "humans": [{
//      "id": "...", "kind": "imported" | "bust" | "figure", "seed": 1, "expressions": true, "expressionPeriod": 24,
//      imported: "package": "<.glb/.gltf, absolute or relative to the scene>", "materials": "<mh_materials.json>",
//                "look": {HumanAppearance values}, "yawOffsetDegrees": 0, "fallback": {procedural entry}
//      bust:     "edit": {human_edit}, "head": [x,y,z] or "base": [x,y,z] plinth top, "headHeight": 0.235 m
//      figure:   "edit", "outfit": {"top":[r,g,b],"bottom":[..],"shoes":[..]}
//      placement (figure / imported): "standOn": [x,y,z] feet, or "floorY" + "path": {"points": [[x,z],...]
//                closed loop, "speed": 1.2 m/s, "offset": s, "cycleSeconds": 1.1,
//                "stops": [{"at": 0..1, "seconds": 4, "lookYawDegrees": a}]}
//      "yawDegrees": a (model +Z turned to a)
//      "speech": {"text", "voice" (VOCE preset), "seed", "start", "period", "wav"}: lips follow a synthesized line
#pragma once
#ifdef AIVERSE_BENCH_VIVID
#include "engine/audio/speech/Speech.h"
#include "engine/character/vivid/CpuActorStream.h"
#include "engine/character/vivid/HumanCreatorWorkbench.h"
#include "engine/character/vivid/HumanIdleFace.h"
#include "engine/character/vivid/HumanHairFringe.h"
#include "engine/character/vivid/HumanMouth.h"
#include <cctype>
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/character/vivid/MetaHumanAdapter.h"
#include "engine/character/vivid/MorphBinding.h"
#include "engine/character/vivid/HumanAppearance.h"
#include "engine/character/vivid/HumanImport.h"
#include <filesystem>
#include <fstream>
#include <map>
#endif
#include "engine/data/Json.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/ModelUploadSlices.h"
#include "FrameStalls.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <set>
#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::bench {
struct VividHumans {
#ifndef AIVERSE_BENCH_VIVID
    Json audit=Json::array();
    std::string cell;
    int publications=0,releases=0;
    uint64_t streamDraws=0,plainDraws=0;
    void load(gfx::Device&,const Json& config,bool=false,const std::string& ={}){if(config.has("vivid"))throw std::runtime_error("recipe \"vivid\" needs renderbench built with AIVERSE::vivid_human");}
    void sync(gfx::Device&,bool,bool){}
    double prepareMs=0;
    bool ready() const {return true;}
    float readiness() const {return 1;}
    void draw(render::Renderer3D&,float){}
    void release(gfx::Device&){}
#else
    static constexpr float kTau=6.28318530718f;
    struct Stop {float at=0,seconds=0,lookYaw=0;bool look=false;};
    // One loaded package, shared by every human that uses it (per-human materials and poses).
    struct Package {
        std::string path;
        std::unique_ptr<render::Model> model;      // pristine materials; upload once
        vivid::MetaHumanReport report;
        vivid::MetaHumanRig rig;
        vivid::MorphBinding morphs;
        Json spec;                                 // mh_materials.json (or null)
        vivid::HumanAppearance specLook;           // roles and eye optics from the spec
        int cardFringes=0;                         // blended soft-edge twins of the alpha-tested cards
        int mouthVertices=0;                       // teeth / gums / tongue with baked cavity occlusion
        int specMatches=0,groomsAttached=0,cardsMasked=0,bodyHidden=0,cardsOriented=0,weightsRepaired=0;
        vivid::HumanRigFollow follow;              // outfit / face rigs follow the body rig every frame
        std::vector<int> roots;                    // semantic roots: the path carries their travel
        float unitScale=1;                         // model units -> metres
        bool baked=false;                          // offline package step ran (manifest.json + appearance.json)
        bool uploaded=false;
        render::ModelUploadSlices slices;          // owner: texture upload spread over frames before uploadModel
    };
    struct Human {
        std::string id;
        bool figure=false,imported=false,walker=false;
        // procedural
        vivid::HumanPreviewAsset asset;
        std::unique_ptr<vivid::CpuActorStream> stream;
        std::vector<render::ModelVertex> base;     // bind vertices for the facial stream (until publish)
        // imported
        std::shared_ptr<Package> package;
        std::vector<render::Material> materials;   // this human's VIVID look over the package materials
        vivid::HumanAppearance look;
        // common
        vivid::FaceController face{0.06f};
        vivid::HumanIdleFaceSettings idle;
        // "speech": a line synthesized at load (VOCE); its phoneme-timed mouth keys drive the face
        std::vector<audio::speech::VisemeKey> speechKeys;
        float speechStart=0,speechPeriod=0,speechSeconds=0;
        render::AnimClip bodyIdle,walk;
        render::Pose pose,bind;
        std::vector<render::mat4> motion,facePose;
        render::mat4 model;                        // model space -> local placement (scale, feet on y = 0)
        float scale=1,walkUnitsPerMeter=1,lastTime=-1;
        std::vector<int> roots;
        std::vector<render::float3> path;std::vector<float> along;
        float floorY=0,speed=1.2f,offset=0,lapLength=0;std::vector<Stop> stops;
        float strideMeters=1.3f;                   // walk clip travel per cycle: the clip phase follows the distance walked
        // Captured walk: planted-foot weights of the reference rig's legs; the stance lock holds those feet
        // in world space while the path turns (render::BvhWalkStanceLock, MotionWeave's two-bone IK).
        std::array<std::vector<float>,2> stance;float stanceKey=0;
        std::array<render::BvhWalkLeg,2> walkLegs;
        render::BvhWalkStanceLock stanceLock;
        std::string sceneRoot;
        render::float3 head{0,0,0},standOn{0,0,0};float yaw=0;
        const render::Model& drawModel() const {return imported?*package->model:*asset.head;}
    };
    using Prepared=std::vector<std::unique_ptr<Human>>;
    std::vector<std::unique_ptr<Human>> humans;
    struct Retired {std::vector<std::unique_ptr<Human>> humans;uint64_t fence=0;int polls=0;};
    std::vector<Retired> retired;
    std::future<Prepared> job;
    // Worker-side progress of prepare() for a loading screen, in weighted units: per package 10 (glTF + image
    // decode 5, adapt + spec + cards + mouth 2, rig + morphs 1, CPU upload half 2), per prepared human 1.
    struct PrepareProgress {std::atomic<int> done{0},total{0};};
    static constexpr int kPackageUnits=10;
    std::shared_ptr<PrepareProgress> prepProgress;
    Json spec;
    std::string cell,root;                // streaming cell the humans follow ("" = always resident), scene folder
    int publications=0,releases=0;
    uint64_t streamDraws=0,plainDraws=0;
    // Procedural heads' CpuActorStream vertex override: OFF by default. On Linux GL (llvmpipe) a head drawn
    // with the override renders nothing (with it off the same head renders); Metal is unverified here.
    // AIVERSE_VIVID_FACE_STREAM=1 turns it on (blink/smile/brow morphs of the procedural heads).
    static bool faceStreamEnabled(){const char* e=std::getenv("AIVERSE_VIVID_FACE_STREAM");return e&&std::string(e)=="1";}
    bool faceStream=faceStreamEnabled();
    // Streamed publication (sync): humans prepared on the worker wait here and are published one per
    // frame; an imported package's textures go up in slices of uploadBudgetBytes first.
    Prepared pending;
    bool firstWave=true;
    uint64_t uploadBudgetBytes=uint64_t(8)<<20;
    FrameStalls* stalls=nullptr;
    gfx::Device* device=nullptr;
    render::Renderer3D* renderer=nullptr;    // set: pipelines warmed asynchronously before a human is first drawn
    std::chrono::steady_clock::time_point warmSince{};   // warm-up start of the human waiting to be published
    std::chrono::steady_clock::time_point prepareStart{};
    double prepareMs=0;                      // worker preparation (package load + looks), request .. ready
    Json audit=Json::array();

    static render::float3 v3(const Json& j,render::float3 f){return j.isArray()&&j.size()==3?render::float3{float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())}:f;}

    // Recipe parse; builds now unless the humans follow a streaming cell (`streamed`).
    void load(gfx::Device& d,const Json& config,bool streamed=false,const std::string& sceneRoot={}) {
        if(!config.has("vivid"))return;
        device=&d;
        spec=config["vivid"];root=sceneRoot;
        cell=spec.getStr("cell");
        if(!streamed)cell.clear();
        if(cell.empty()){publish(d,prepare(spec,root));++publications;firstWave=false;}
    }
    // CPU half (worker-safe): packages, authoring transactions, procedural assets, clips, paths.
    static Prepared prepare(const Json& v,const std::string& sceneRoot,PrepareProgress* progress=nullptr) {
        Prepared out;
        auto tick=[progress](int n){if(progress)progress->done+=n;};
        std::map<std::string,std::shared_ptr<Package>> packages;
        {   // Distinct MetaHuman packages load in parallel (each is seconds of glTF / texture decode); a package
            // that fails here is loaded again below, where its error is reported as before.
            namespace fs=std::filesystem;
            auto resolve=[&](const std::string& p){if(p.empty())return p;const fs::path x(p);return x.is_absolute()?p:(fs::path(sceneRoot)/x).string();};
            std::map<std::string,std::future<std::shared_ptr<Package>>> loads;
            std::set<std::string> files;
            for(const auto& e:v["humans"].items())if(e.getStr("kind")=="imported"&&!resolve(e.getStr("package")).empty())files.insert(resolve(e.getStr("package")));
            if(progress)progress->total=int(files.size())*kPackageUnits+int(v["humans"].size());
            for(const auto& e:v["humans"].items()) {
                if(e.getStr("kind")!="imported")continue;
                const std::string file=resolve(e.getStr("package"));
                if(file.empty()||loads.count(file))continue;
                loads.emplace(file,std::async(std::launch::async,[file,mat=resolve(e.getStr("materials")),progress]()->std::shared_ptr<Package>{
                    try{return loadPackage(file,mat,progress);}catch(const std::exception&){return nullptr;}}));
            }
            for(auto& [file,f]:loads)if(auto pkg=f.get())packages[file]=std::move(pkg);
        }
        for(const auto& e:v["humans"].items()) {
            const std::string id=e.getStr("id");
            if(e.getStr("kind")=="imported") {
                try {out.push_back(prepareImported(v,e,sceneRoot,packages));tick(1);continue;}
                catch(const std::exception& ex) {
                    std::fprintf(stderr,"VIVID %s: imported package unavailable (%s)%s\n",id.c_str(),ex.what(),
                                 e.has("fallback")?" -> procedural fallback":" -> skipped");
                    if(!e.has("fallback"))continue;
                    Json f=e["fallback"];f.set("id",Json::string(id));
                    out.push_back(prepareProcedural(v,f));tick(1);
                    continue;
                }
            }
            out.push_back(prepareProcedural(v,e));tick(1);
        }
        if(progress)progress->done=progress->total.load();
        return out;
    }
    static void commonSetup(Human& h,const Json& e) {
        h.idle.seed=std::uint32_t(e.getInt("seed",1));h.idle.expressions=e.getBool("expressions",false);
        h.idle.expressionPeriod=float(e["expressionPeriod"].toDouble(24));
        // Alive idle (natural blinks, micro-saccades, lid rest, small brow / mouth drift) unless switched off;
        // "expressionIntensity" / "subtleExpressions" keep the emotion cycle mild.
        h.idle.microMotion=float(e["microMotion"].toDouble(1));h.idle.lidRest=float(e["lidRest"].toDouble(0.12));
        h.idle.expressionIntensity=float(e["expressionIntensity"].toDouble(0.85));h.idle.subtle=e.getBool("subtleExpressions",false);
        if(!h.idle.valid())throw std::runtime_error("vivid "+h.id+": invalid expression settings");
        if(e.has("speech"))setupSpeech(h,e["speech"]);
        h.walker=e.has("path");
        h.yaw=float(e["yawDegrees"].toDouble(0))*kTau/360;
        h.standOn=v3(e["standOn"],{0,0,0});
        h.floorY=float(e["floorY"].toDouble(h.standOn.y));
    }
    // "speech": {"text": "...", "voice": "female", "seed": 3, "start": 1.0, "period": 8, "wav": "line.wav"}: the line
    // is planned once; the face reads its mouth keys as a pure function of the bench clock (frame-stepped captures
    // reproduce). "wav" writes the synthesized audio (22.05 kHz mono) for videos made from the captured frames.
    static void setupSpeech(Human& h,const Json& sp) {
        namespace vs=audio::speech;
        vs::Voice voice;
        if(!vs::voicePreset(sp.getStr("voice","male"),voice))throw std::runtime_error("vivid "+h.id+": unknown speech voice");
        if(sp.has("seed"))voice=vs::varied(voice,std::uint32_t(sp.getInt("seed",1)));
        const std::string text=sp.getStr("text");
        if(text.empty())throw std::runtime_error("vivid "+h.id+": speech needs \"text\"");
        h.speechStart=float(sp["start"].toDouble(0.5));h.speechPeriod=float(sp["period"].toDouble(0));
        if(sp.has("wav")) {
            const auto a=vs::synthesize(text,voice);
            h.speechKeys=a.visemes;h.speechSeconds=a.utterance.seconds;
            const auto pcm=vs::toPcm16(a.pcm);
            std::ofstream f(sp.getStr("wav"),std::ios::binary);
            auto u32=[&](std::uint32_t v){f.write(reinterpret_cast<const char*>(&v),4);};
            auto u16=[&](std::uint16_t v){f.write(reinterpret_cast<const char*>(&v),2);};
            const auto bytes=std::uint32_t(pcm.size()*2);
            f.write("RIFF",4);u32(36+bytes);f.write("WAVEfmt ",8);u32(16);u16(1);u16(1);
            u32(std::uint32_t(a.sampleRate));u32(std::uint32_t(a.sampleRate*2));u16(2);u16(16);f.write("data",4);u32(bytes);
            f.write(reinterpret_cast<const char*>(pcm.data()),std::streamsize(bytes));
        } else {
            const auto u=vs::plan(text,voice);
            h.speechKeys=vs::visemeKeys(u);h.speechSeconds=u.seconds;
        }
    }
    static void speak(Human& h,float time) {
        if(h.speechKeys.empty())return;
        float t=time-h.speechStart;
        if(h.speechPeriod>0&&t>=0)t=std::fmod(t,std::max(h.speechPeriod,h.speechSeconds));
        const auto w=audio::speech::sampleVisemes(h.speechKeys,t);
        h.face.setVisemeWeights({w[0],w[1],w[2],w[3],w[4],w[5]});
    }
    // Walk clip from MotionWeave's generator at this human's path speed (model units / s).
    static void setupWalk(Human& h,const render::Model& m,const Json& e) {
        const auto& p=e["path"];
        h.speed=float(p["speed"].toDouble(1.2));h.offset=float(p["offset"].toDouble(0));
        if(!(h.speed>0.2f&&h.speed<3))throw std::runtime_error("vivid "+h.id+": path speed 0.2..3 m/s");
        buildPath(h,p);
        render::WalkCycleSettings walk;walk.duration=float(p["cycleSeconds"].toDouble(1.1));
        walk.hipSwing=float(p["hipSwing"].toDouble(0.38));walk.armSwing=float(p["armSwing"].toDouble(0.42));
        walk.rootSpeed=h.speed*h.walkUnitsPerMeter;
        // Captured walk (BVH, e.g. CMU mocap; path "mocap": file, absolute or relative to the scene folder):
        // retargeted, looped, root travel per cycle = stride. Falls back to the generator if it is missing
        // or the rig cannot take it, and says so.
        const std::string mocap=p.getStr("mocap");
        if(!mocap.empty()) {
            try {
                namespace fs=std::filesystem;
                const fs::path file=fs::path(mocap).is_absolute()?fs::path(mocap):fs::path(h.sceneRoot)/mocap;
                std::ifstream in(file,std::ios::binary);
                if(!in)throw std::runtime_error("no file "+file.string());
                const auto motion=render::parseBvhMotion(std::string(std::istreambuf_iterator<char>(in),{}));
                render::BvhWalkCycleOptions options;options.name="mocap:"+file.filename().string();
                const auto walkClip=vivid::humanMocapWalk(m,motion,options);
                h.walk=walkClip.clip;h.strideMeters=walkClip.strideLength/h.walkUnitsPerMeter;
                h.stance=walkClip.stance;h.stanceKey=walkClip.keyTime;h.walkLegs=walkClip.legs;h.stanceLock.reset();
                // "matchMocapSpeed": walk the path at the capture's own pace (cadence as recorded), bounded.
                if(p.getBool("matchMocapSpeed",false))h.speed=std::clamp(h.strideMeters/h.walk.duration,0.9f,1.45f);
                std::fprintf(stderr,"VIVID %s: mocap walk %s: frames %d..%d (%d gait cycles), loop %.3f s, stride %.3f m (natural %.2f m/s, path %.2f m/s), "
                             "%d bones, rigs %d retargeted + %d copied + %d followed, planted-ankle drift %.1f mm, trunk %+.1f deg, gaze %+.1f deg (cycle %+.1f..%+.1f)\n",
                             h.id.c_str(),file.filename().string().c_str(),walkClip.firstFrame,walkClip.lastFrame,walkClip.cycles,double(h.walk.duration),
                             double(h.strideMeters),double(h.strideMeters/h.walk.duration),double(h.speed),walkClip.mappedBones,
                             walkClip.completeRigs,walkClip.copiedRigs,walkClip.partialRigs,double(walkClip.maxStanceSlide/h.walkUnitsPerMeter*1000),
                             double(walkClip.trunkLeanCorrection),double(walkClip.gazeCorrection),double(walkClip.gazePitchMin),double(walkClip.gazePitchMax));
                return;
            } catch(const std::exception& ex) {
                std::fprintf(stderr,"VIVID %s: mocap walk unavailable (%s); MotionWeave generator walk\n",h.id.c_str(),ex.what());
            }
        }
        h.walk=vivid::humanWalkPreviewClip(m,walk);
        h.strideMeters=h.speed*h.walk.duration;
    }
    static std::vector<int> semanticRoots(const render::Model& m) {
        std::vector<int> roots;
        for(std::size_t n=0;n<m.nodes.size();++n){const auto s=vivid::humanBoneSemantic(m.nodes[n].name);if(s=="root"||s.rfind("root.",0)==0)roots.push_back(int(n));}
        return roots;
    }
    static std::shared_ptr<Package> loadPackage(const std::string& file,const std::string& materialsFile,PrepareProgress* progress=nullptr) {
        auto tick=[progress](int n){if(progress)progress->done+=n;};
        namespace fs=std::filesystem;
        if(!fs::is_regular_file(file))throw std::runtime_error("no file "+file);
        auto pkg=std::make_shared<Package>();
        pkg->path=file;
        using TClock=std::chrono::steady_clock;const auto tLoad=TClock::now();
        auto msSince=[](TClock::time_point t){return std::chrono::duration<double,std::milli>(TClock::now()-t).count();};
        const std::string dir=fs::path(file).parent_path().string()+"/";
        std::vector<std::string> warnings;
        pkg->model=render::loadModel(fs::path(file).filename().string(),[dir](const std::string& key,std::string& out){
            std::ifstream in(fs::path(key).is_absolute()?fs::path(key):fs::path(dir)/key,std::ios::binary);
            if(!in)return false;out.assign(std::istreambuf_iterator<char>(in),{});return true;},&warnings);
        if(!pkg->model||pkg->model->vertices.empty())throw std::runtime_error("import failed: "+(warnings.empty()?std::string("no geometry"):warnings.back()));
        auto& m=*pkg->model;
        const double importMs=msSince(tLoad);const auto tAdapt=TClock::now();
        tick(5);
        pkg->report=vivid::adaptMetaHuman(m);
        if(!materialsFile.empty()&&fs::is_regular_file(materialsFile))pkg->spec=Json::parseFile(materialsFile);
        // Baked package (tools/vivid-dna-import/package_metahuman.cjs: Studio's baker over the companion
        // source maps): the HumanImportManifest + appearance roles are the shared Studio data; coverage
        // fringe/core, cloth colours, iris, teeth and groom binding are already in the model.
        const fs::path manifestFile=fs::path(file).parent_path()/"manifest.json";
        if(fs::is_regular_file(manifestFile)) {
            const auto manifest=vivid::HumanImportManifest::fromJson(Json::parseFile(manifestFile.string()));
            manifest.validate();
            if(fs::path(manifest.modelPath).filename()==fs::path(file).filename()&&!manifest.appearancePath.empty()) {
                const auto roles=vivid::HumanAppearance::fromJson(Json::parseFile((fs::path(file).parent_path()/manifest.appearancePath).string()));
                for(const auto& [k,role]:roles.materials)pkg->specLook.materials[k]=role;
                pkg->baked=true;
            }
        }
        // Companion spec once per package: roles / eye optics into specLook; on raw (unbaked) GLBs also
        // the cloth region masks into new images of the shared model (needs the CPU pixels: before upload).
        pkg->specMatches=vivid::applyMetaHumanMaterialSpec(m,pkg->spec,pkg->specLook,pkg->baked);
        pkg->groomsAttached=vivid::bindMetaHumanGrooms(m);    // unskinned cards follow the head (no-op when baked)
        // Raw GLBs: stable alpha-tested cards. Baked packages already pair a MASK core with a BLEND fringe.
        if(!pkg->baked)pkg->cardsMasked=vivid::maskMetaHumanCards(m);
        pkg->weightsRepaired=vivid::repairMetaHumanSkinWeights(m); // noisy exported skin weights tear garments in motion
        pkg->bodyHidden=vivid::cullMetaHumanBodyUnderClothing(m); // body skin under garments cannot poke through
        pkg->cardsOriented=vivid::orientMetaHumanCardTangents(m); // strand tangents for the anisotropic hair lobes
        prepareCardFringes(*pkg);
        {   // Teeth glow through parted lips without the mouth's own occlusion: bake it (HumanMouth.h).
            vivid::HumanMouthSettings mouth;mouth.unitsPerMeter=m.boundsMax.y-m.boundsMin.y>20?100.f:1.f;
            if(pkg->baked)mouth.ivory={1,1,1};   // the source teeth/gum colour map is in the package
            pkg->mouthVertices=vivid::occludeHumanMouth(m,[&](const render::Material& mat){
                std::string l=mat.name;for(auto& c:l)c=char(std::tolower((unsigned char)c));
                return l.find("teeth")!=std::string::npos;},mouth);
        }
        const double adaptMs=msSince(tAdapt);const auto tRig=TClock::now();
        tick(2);
        pkg->rig=vivid::buildMetaHumanRig(m);                 // reads CPU morph deltas: before upload
        pkg->follow=vivid::HumanRigFollow::build(m);
        pkg->morphs=vivid::MorphBinding::compile(m,vivid::namedMorphRoutes(m));
        pkg->roots=semanticRoots(m);
        const float height=m.boundsMax.y-m.boundsMin.y;
        pkg->unitScale=height>20?0.01f:1.0f;                   // centimetre exports
        const double rigMs=msSince(tRig);const auto tPrep=TClock::now();
        tick(1);
        render::prepareModelUpload(m);                          // CPU half of the upload, on the worker
        tick(2);
        std::fprintf(stderr,"VIVID package timing %s: import (glTF + image decode) %.0f ms, adapt / spec / cards / mouth %.0f ms, rig / morphs %.0f ms, upload prep %.0f ms, %zu images\n",
                     fs::path(file).parent_path().filename().string().c_str(),importMs,adaptMs,rigMs,msSince(tPrep),m.images.size());
        std::fprintf(stderr,"VIVID package %s%s: MetaHuman %s, ARKit %zu/52, %zu morph routes, %d hidden, %d card fringes, %d mouth vertices, %zu nodes, height %.2f m\n",
                     file.c_str(),pkg->baked?" (baked)":" (raw)",pkg->report.detected?"yes":"no",pkg->report.channelsFound.size(),pkg->morphs.routes(),
                     int(pkg->report.hiddenMaterials.size()),pkg->cardFringes,pkg->mouthVertices,m.nodes.size(),double(height*pkg->unitScale));
        return pkg;
    }
    // Hair / brow / beard / lash cards (adapter + spec roles): texture facts into the package look, then a
    // blended soft-edge twin per card primitive (HumanHairFringe.h), armed per look in prepareImported.
    static void prepareCardFringes(Package& pkg) {
        auto& m=*pkg.model;
        std::map<std::string,std::string> roles(pkg.report.materialRoles.begin(),pkg.report.materialRoles.end());
        for(const auto& [k,role]:pkg.specLook.materials)roles[k]=role;
        const auto role=[&](const std::string& name){const auto it=roles.find(name);return it==roles.end()?std::string():it->second;};
        for(const auto& mat:m.materials) {
            const auto r=role(mat.name);
            if(r!="hair"&&r!="brows"&&r!="beard"&&r!="lashes")continue;
            const auto t=vivid::inspectHumanCardTexture(m,mat);
            if(r!="lashes"&&t.attributeAtlas)pkg.specLook.values["hair.attributeAtlas"]=1;
            if(r=="lashes"&&t.known&&t.opaque)pkg.specLook.values["lashes.procedural"]=1;
        }
        if(pkg.baked)return;   // fringe/core split and lash coverage come from the package step (Studio's)
        // Lash cards drawn sorted-blended (some exports) become stable alpha-tested cores like the other cards.
        for(auto& mat:m.materials)if(role(mat.name)=="lashes"&&mat.alpha==render::AlphaMode::Blend){mat.alpha=render::AlphaMode::Mask;mat.alphaCutoff=.45f;mat.transparent=false;}
        pkg.cardFringes=vivid::addHumanHairFringes(m,[&](const render::Material& mat){const auto r=role(mat.name);return r=="hair"||r=="brows"||r=="beard"||r=="lashes";});
    }
    static std::unique_ptr<Human> prepareImported(const Json& v,const Json& e,const std::string& sceneRoot,
                                                  std::map<std::string,std::shared_ptr<Package>>& packages) {
        namespace fs=std::filesystem;
        (void)v;
        auto h=std::make_unique<Human>();
        h->id=e.getStr("id");h->imported=true;h->figure=true;
        auto resolve=[&](const std::string& p){if(p.empty())return p;const fs::path x(p);return x.is_absolute()?p:(fs::path(sceneRoot)/x).string();};
        const std::string file=resolve(e.getStr("package"));
        if(file.empty())throw std::runtime_error("no package path");
        auto& pkg=packages[file];
        if(!pkg)pkg=loadPackage(file,resolve(e.getStr("materials")));
        h->package=pkg;
        h->sceneRoot=sceneRoot;
        commonSetup(*h,e);
        const auto& m=*pkg->model;
        // This human's look: adapter roles + companion spec roles, then the recipe values; VIVID BRDFs.
        render::Model work;work.materials=m.materials;   // the look only touches materials (no texture bake)
        Json look=pkg->report.look();
        for(const auto& [k,role]:pkg->specLook.materials)look.member("materials").set(k,Json::string(role));
        for(const auto& [k,val]:pkg->specLook.values)look.member("values").set(k,Json::number(double(val),6));
        Json base=look;
        if(e["look"].isObject())for(const auto& [k,val]:e["look"].members())look.member("values").set(k,val);
        try{h->look=vivid::HumanAppearance::fromJson(look);}
        catch(const std::exception& ex){   // a bad recipe value never costs the character
            std::fprintf(stderr,"VIVID %s: recipe look ignored (%s)\n",h->id.c_str(),ex.what());
            h->look=vivid::HumanAppearance::fromJson(base);
        }
        vivid::applyHumanAppearance(work,h->look);
        (void)vivid::hideMetaHumanMaterials(work,pkg->report);
        (void)vivid::syncHumanHairFringes(work.materials);   // soft card edges follow this human's look
        h->materials=std::move(work.materials);
        render::bindPose(m,h->bind);
        h->roots=pkg->roots;
        h->scale=pkg->unitScale;h->walkUnitsPerMeter=1/h->scale;
        const float yawOffset=float(e["yawOffsetDegrees"].toDouble(0))*kTau/360;
        h->model=render::mat4::rotateY(yawOffset)*render::mat4::scale({h->scale,h->scale,h->scale})*
                 render::mat4::translate({0,-m.boundsMin.y,0});
        h->bodyIdle=vivid::humanPreviewClip(m,h->walker?0:3,false);
        if(h->walker)setupWalk(*h,m,e);
        return h;
    }
    static std::unique_ptr<Human> prepareProcedural(const Json& v,const Json& e) {
        const std::string q=v.getStr("groomQuality","medium");
        const auto quality=q=="low"?vivid::GroomQuality::Low:q=="high"?vivid::GroomQuality::High:vivid::GroomQuality::Medium;
        auto h=std::make_unique<Human>();
        h->id=e.getStr("id");h->figure=e.getStr("kind","bust")=="figure";
        vivid::HumanCreatorWorkbench creator;
        try{(void)vivid::applyHumanCreatorEdit(creator,e["edit"].isNull()?Json::object():e["edit"]);}
        catch(const std::exception& ex){throw std::runtime_error("vivid "+h->id+": "+ex.what());}
        vivid::HumanFigureOutfit outfit;
        outfit.top=v3(e["outfit"]["top"],outfit.top);outfit.bottom=v3(e["outfit"]["bottom"],outfit.bottom);
        outfit.shoes=v3(e["outfit"]["shoes"],outfit.shoes);
        h->asset=creator.buildPreview(quality,h->figure?&outfit:nullptr,vivid::HumanMaterialQuality::High);
        auto& m=*h->asset.head;
        commonSetup(*h,e);
        render::bindPose(m,h->bind);
        const float headHeight=1.8f*creator.dna().anatomy.headScale;
        if(h->figure) {
            const float stature=m.boundsMax.y-m.boundsMin.y;
            h->scale=creator.dna().anatomy.heightMeters/stature;
            h->walkUnitsPerMeter=1/h->scale;
            h->bodyIdle=vivid::humanPreviewClip(m,0,true);
            h->roots={m.findNode("root")};
            h->model=render::mat4::scale({h->scale,h->scale,h->scale})*render::mat4::translate({0,-m.boundsMin.y,0});
            if(h->walker)setupWalk(*h,m,e);
        } else {
            h->walker=false;
            h->scale=float(e["headHeight"].toDouble(0.235))/headHeight;
            h->head=v3(e["head"],{0,0,0});
            if(e.has("base")) {   // stand the bust on a plinth: the reference torso ends 1.84 + 0.75 * height/1.74 heads below
                const auto& an=creator.dna().anatomy;
                h->head=v3(e["base"],{0,0,0})+render::float3{0,(1.84f+0.75f*an.heightMeters/1.74f)*an.headScale*h->scale,0};
            }
            h->bodyIdle=vivid::humanBustIdleClip(m,h->asset.rig.head,h->idle.seed);
            h->model=render::mat4::translate(h->head)*render::mat4::rotateY(h->yaw)*render::mat4::scale({h->scale,h->scale,h->scale});
        }
        // Groom in real units for this head size, draped over the scalp (static cards).
        vivid::GroomShape shape;shape.unitsPerMeter=1/h->scale;shape.drape=true;
        shape.cardHalfWidthMeters=float(v["cardHalfWidthMeters"].toDouble(0.006));
        h->asset.groom.generate(creator.dna(),quality,shape);
        h->asset.hair=h->asset.groom.makeCardModel(creator.dna(),vivid::HumanMaterialQuality::High);
        if(!h->asset.hair)throw std::runtime_error("vivid "+h->id+": groom cards failed");
        // CPU half of the uploads here on the worker (LOD chain, batches), not in publish on the owner thread.
        // The head keeps it for publish when the facial stream is on: the stream's base vertices must be
        // the exact uploaded vertex order, which publish captures before uploadModel prepares the head.
        if(h->asset.hair)render::prepareModelUpload(*h->asset.hair);
        if(!faceStreamEnabled())render::prepareModelUpload(m);
        h->base=m.vertices;
        return h;
    }
    // Owner-thread half: GPU uploads (each package once), CPU facial morph stream for procedural heads.
    void publish(gfx::Device& d,Prepared prepared) {
        const bool firstAudit=firstWave;
        for(auto& h:prepared) {
            Json a=Json::object();
            a.set("id",Json::string(h->id));
            if(h->imported) {
                auto& pkg=*h->package;
                if(!pkg.uploaded) {
                    if(!render::uploadModel(d,*pkg.model))throw std::runtime_error("vivid "+h->id+": package upload failed: "+d.lastError());
                    pkg.uploaded=true;
                }
                a.set("kind",Json::string("imported"));a.set("package",Json::string(pkg.path));
                a.set("metaHuman",Json::fromBool(pkg.report.detected));
                a.set("arkitChannels",Json::number(int64_t(pkg.report.channelsFound.size())));
                a.set("morphRoutes",Json::number(int64_t(pkg.morphs.routes())));
                a.set("hiddenMaterials",Json::number(int64_t(pkg.report.hiddenMaterials.size())));
                a.set("materialSpec",Json::fromBool(pkg.spec.isObject()));a.set("specMaterials",Json::number(int64_t(pkg.specMatches)));
                a.set("groomsAttached",Json::number(int64_t(pkg.groomsAttached)));a.set("cardsMasked",Json::number(int64_t(pkg.cardsMasked)));
                a.set("bodyTrianglesHidden",Json::number(int64_t(pkg.bodyHidden)));
                a.set("cardsOriented",Json::number(int64_t(pkg.cardsOriented)));
                a.set("skinWeightPrimitivesRepaired",Json::number(int64_t(pkg.weightsRepaired)));
                a.set("followerRigs",Json::number(int64_t(pkg.follow.followers)));a.set("followedJoints",Json::number(int64_t(pkg.follow.joints)));
            } else {
                auto& m=*h->asset.head;
                if(!render::uploadModel(d,m,true))throw std::runtime_error("vivid "+h->id+": head upload failed: "+d.lastError());
                // The CPU facial stream is optional (off unless AIVERSE_VIVID_FACE_STREAM=1) and needs a dedicated
                // vertex buffer; a backend that pools geometry (Vulkan) refuses the override. Never fail the scene
                // for it: the head is drawn without facial morphs and the reason is logged.
                if(faceStream) {
                    h->stream=std::make_unique<vivid::CpuActorStream>();
                    if(!h->stream->initialize(d,m,h->asset.facialShapes,h->base)) {
                        std::fprintf(stderr,"vivid %s: facial stream off: %s\n",h->id.c_str(),h->stream->lastError().c_str());
                        h->stream.reset();
                    }
                }
                h->base.clear();h->base.shrink_to_fit();
                if(h->asset.hair&&!render::uploadModel(d,*h->asset.hair))throw std::runtime_error("vivid "+h->id+": groom upload failed");
                a.set("kind",Json::string(h->figure?"figure":"bust"));
                a.set("facialTargets",Json::number(int64_t(h->asset.facialShapes.targets())));
                a.set("hairTriangles",Json::number(int64_t(h->asset.groom.triangleCount())));
            }
            a.set("walker",Json::fromBool(h->walker));
            a.set("scale",Json::number(double(h->scale)));
            if(!cell.empty())a.set("cell",Json::string(cell));
            if(h->walker){a.set("lapMeters",Json::number(double(h->lapLength)));a.set("walkClipChannels",Json::number(int64_t(h->walk.channels.size())));}
            if(firstAudit) {
                audit.push(a);
                std::fprintf(stderr,"VIVID %s: %s%s%s\n",h->id.c_str(),a.dump().c_str(),cell.empty()?"":", cell ",cell.c_str());
            }
            humans.push_back(std::move(h));
        }
    }
    // Streamed humans are prepared and published (a loading screen calls sync(d, true, false) until this holds).
    bool ready() const {return cell.empty()||(!job.valid()&&pending.empty()&&!humans.empty());}
    // 0..1 for a loading screen: 75 % worker preparation (package units, humans), 25 % publication on the owner
    // thread (texture slices, pipeline compiles, one human per frame).
    float readiness() const {
        if(cell.empty())return 1;
        const size_t total=std::max<size_t>(1,spec["humans"].size());
        float prep=job.valid()?0.0f:1.0f;
        if(job.valid()&&prepProgress&&prepProgress->total>0)prep=std::min(1.0f,float(prepProgress->done)/float(prepProgress->total));
        float upload=float(humans.size());
        if(!pending.empty()&&pending.front()->imported&&pending.front()->package&&!pending.front()->package->uploaded){
            uint64_t bytes=0;for(const auto& img:pending.front()->package->model->images)bytes+=render::ModelUploadSlices::imageBytes(img);
            if(bytes)upload+=.5f*std::min(1.0f,float(double(pending.front()->package->slices.uploadedBytes)/double(bytes)));
        } else if(!pending.empty())upload+=.5f;   // uploaded, pipelines compiling
        return std::min(1.0f,.75f*prep+.25f*std::min(1.0f,upload/float(total)));
    }
    // Follow the streaming cell (frame start, owner thread): `wanted` = the cell is loading or
    // resident; `block` = a settled view (stills, spawn) that must be complete on its first frame.
    void sync(gfx::Device& d,bool wanted,bool block) {
        if(cell.empty())return;
        collect(d,false);
        if(wanted) {
            if(humans.empty()&&pending.empty()&&!job.valid()){prepareStart=std::chrono::steady_clock::now();
                prepProgress=std::make_shared<PrepareProgress>();
                job=std::async(std::launch::async,[v=spec,r=root,p=prepProgress]{return prepare(v,r,p.get());});}
            if(job.valid()&&(block||job.wait_for(std::chrono::seconds(0))==std::future_status::ready)){pending=job.get();
                prepareMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-prepareStart).count();
                std::fprintf(stderr,"VIVID: %zu humans prepared on workers in %.0f ms\n",pending.size(),prepareMs);}
            while(!pending.empty()) {
                const auto t0=std::chrono::steady_clock::now();
                auto& h=pending.front();
                char note[160];
                if(h->imported&&!h->package->uploaded&&!block&&!h->package->slices.step(d,*h->package->model,uploadBudgetBytes)) {
                    std::snprintf(note,sizeof note,"%s package slice %u (%.1f MB so far)",h->id.c_str(),h->package->slices.steps,
                                  double(h->package->slices.uploadedBytes)/1048576.0);
                    if(stalls)stalls->add("vivid.upload",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count(),note);
                    break;                                   // next slice next frame
                }
                // Its programs (every pass variant) compile as asynchronous jobs before it is drawn: a first draw
                // compiled them synchronously (seconds of one frame). Blocking (stills) keeps the old path.
                if(renderer&&!block&&h->imported) {
                    if(!h->package->uploaded){if(!render::uploadModel(d,*h->package->model))throw std::runtime_error("vivid "+h->id+": upload failed");h->package->uploaded=true;}
                    // The asynchronous shader jobs advance only when polled; bounded: 10 s after the first warm of
                    // the wave every remaining human is published anyway (its remaining programs compile at first draw, as before).
                    if(renderer->hasPendingModelPipelineJobs())(void)renderer->pollPendingModelPipelineJobs();
                    if(warmSince==std::chrono::steady_clock::time_point{})warmSince=std::chrono::steady_clock::now();
                    render::Renderer3D::PipelineWarmForms forms;forms.instanced=forms.fades=forms.outline=forms.receiverPasses=false;   // a person: one skinned draw
                    const auto status=renderer->warmModelPipelinesChecked(h->drawModel(),&h->materials,forms);
                    if(status==render::Renderer3D::PipelineWarmStatus::Pending&&std::chrono::steady_clock::now()-warmSince<std::chrono::seconds(10)){
                        if(stalls)stalls->add("vivid.warm",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count(),h->id+" pipelines compiling");
                        break;
                    }
                }
                Prepared one;one.push_back(std::move(h));pending.erase(pending.begin());
                if(pending.empty())warmSince={};   // the 10 s bound covers the whole wave, not each human
                const std::string id=one.front()->id;
                publish(d,std::move(one));
                std::snprintf(note,sizeof note,"%s published",id.c_str());
                if(stalls)stalls->add("vivid.publish",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count(),note);
                if(pending.empty()){++publications;firstWave=false;}
                if(!block)break;                             // one human per frame
            }
        } else if(!humans.empty()||!pending.empty()) {
            // Not drawn from this frame on: this frame's fence covers every earlier use (pending humans
            // were never drawn; a package may hold the textures of its first slices).
            Retired r;r.fence=d.gpuSubmissionFence();r.humans=std::move(humans);humans.clear();
            for(auto& h:pending)r.humans.push_back(std::move(h));
            pending.clear();
            retired.push_back(std::move(r));++releases;
        }
    }
    void collect(gfx::Device& d,bool final) {
        const uint64_t completed=d.gpuCompletedFence();
        for(auto it=retired.begin();it!=retired.end();) {
            bool safe=it->fence&&completed>=it->fence;
            // Idle barrier only without fences or at shutdown: a pending fence keeps the humans alive.
            if(!safe&&(!it->fence||final))safe=d.waitForResourceIdle()||final;
            if(!safe){++it;continue;}
            for(auto& h:it->humans)releaseHuman(d,*h);
            it=retired.erase(it);
        }
    }
    static void releaseHuman(gfx::Device& d,Human& h) {
        if(h.stream)(void)h.stream->shutdownAfterIdle();
        if(h.asset.head)render::releaseModel(d,*h.asset.head);
        if(h.asset.hair)render::releaseModel(d,*h.asset.hair);
        if(h.package&&h.package.use_count()==1&&(h.package->uploaded||h.package->slices.uploadedImages)){
            render::releaseModel(d,*h.package->model);h.package->uploaded=false;h.package->slices={};}
        h.package.reset();
    }
    static void buildPath(Human& h,const Json& p) {
        std::vector<render::float3> pts;
        for(const auto& q:p["points"].items())pts.push_back({float(q[0].toDouble()),0,float(q[1].toDouble())});
        if(pts.size()<3)throw std::runtime_error("vivid "+h.id+": path needs >= 3 points");
        // Closed Catmull-Rom loop, sampled densely: smooth turns for the walk.
        const size_t n=pts.size();
        for(size_t i=0;i<n;++i)for(int k=0;k<32;++k) {
            const float t=float(k)/32;
            const auto& p0=pts[(i+n-1)%n];const auto& p1=pts[i];const auto& p2=pts[(i+1)%n];const auto& p3=pts[(i+2)%n];
            const float t2=t*t,t3=t2*t;
            h.path.push_back((p1*2.0f+(p2-p0)*t+(p0*2.0f-p1*5.0f+p2*4.0f-p3)*t2+(p1*3.0f-p0-p2*3.0f+p3)*t3)*0.5f);
        }
        h.along.assign(h.path.size()+1,0);
        for(size_t i=0;i<h.path.size();++i)h.along[i+1]=h.along[i]+render::length(h.path[(i+1)%h.path.size()]-h.path[i]);
        h.lapLength=h.along.back();
        for(const auto& s:p["stops"].items()) {
            Stop stop;stop.at=float(s["at"].toDouble(0));stop.seconds=float(s["seconds"].toDouble(3));
            stop.look=s.has("lookYawDegrees");stop.lookYaw=float(s["lookYawDegrees"].toDouble(0))*kTau/360;
            if(!(stop.at>=0&&stop.at<1&&stop.seconds>=0&&stop.seconds<60))throw std::runtime_error("vivid "+h.id+": invalid stop");
            h.stops.push_back(stop);
        }
        std::sort(h.stops.begin(),h.stops.end(),[](const Stop& a,const Stop& b){return a.at<b.at;});
    }
    // Position/tangent at distance s along the loop.
    static void sample(const Human& h,float s,render::float3& pos,float& heading) {
        s=std::fmod(s,h.lapLength);if(s<0)s+=h.lapLength;
        const auto it=std::upper_bound(h.along.begin(),h.along.end(),s);
        const size_t i=size_t(std::max<std::ptrdiff_t>(1,it-h.along.begin()))-1;
        const auto& a=h.path[i%h.path.size()];const auto& b=h.path[(i+1)%h.path.size()];
        const float seg=std::max(1e-6f,h.along[i+1]-h.along[i]);
        pos=a+(b-a)*((s-h.along[i])/seg);
        // Heading from a look-ahead chord: smoother than the segment direction.
        const float s2=std::fmod(s+0.35f,h.lapLength);
        const auto it2=std::upper_bound(h.along.begin(),h.along.end(),s2);
        const size_t j=size_t(std::max<std::ptrdiff_t>(1,it2-h.along.begin()))-1;
        const auto& c=h.path[j%h.path.size()];const auto& e=h.path[(j+1)%h.path.size()];
        const render::float3 ahead=c+(e-c)*((s2-h.along[j])/std::max(1e-6f,h.along[j+1]-h.along[j]));
        const auto dir=ahead-pos;heading=std::atan2(dir.x,dir.z);
    }
    // Walking schedule: the loop is cut at its stops (cyclic); each leg starts and ends at rest with
    // 0.5 s linear speed ramps, then the figure stands (idle) and turns by the stop's look yaw.
    // `distance` is along the loop, `walked` the total distance (drives the walk clip phase so stance
    // feet stay planted), `weight` the walk clip weight.
    struct Motion {float distance=0,walked=0,weight=1,look=0;};
    static Motion motionAt(const Human& h,float time) {
        constexpr float ramp=0.5f;
        Motion m;
        if(h.stops.empty()){m.walked=time*h.speed;m.distance=std::fmod(m.walked,h.lapLength);return m;}
        const size_t n=h.stops.size();
        const auto leg=[&](size_t k){
            float d=h.stops[(k+1)%n].at-h.stops[k].at;if(d<=0)d+=1;return d*h.lapLength;};
        float period=0;
        for(size_t k=0;k<n;++k)period+=h.stops[k].seconds+leg(k)/h.speed+ramp;
        const float laps=std::floor(time/period);
        float t=time-laps*period;
        float walked=laps*h.lapLength;
        for(size_t k=0;k<n;++k) {
            const Stop& s=h.stops[k];
            const float at=s.at*h.lapLength;
            if(t<s.seconds) {   // standing at stop k
                m.weight=0;m.distance=at;m.walked=walked;
                if(s.look){const float in=std::min(1.0f,t/1.2f),out=std::min(1.0f,(s.seconds-t)/1.2f);const float w=std::min(in,out);m.look=s.lookYaw*w*w*(3-2*w);}
                return m;
            }
            t-=s.seconds;
            const float D=leg(k),walkTime=D/h.speed+ramp;
            if(t<walkTime) {
                float d;
                if(t<ramp){m.weight=t/ramp;d=0.5f*h.speed*t*m.weight;}
                else if(t>walkTime-ramp){const float r=walkTime-t;m.weight=r/ramp;d=D-0.5f*h.speed*r*m.weight;}
                else{m.weight=1;d=0.5f*h.speed*ramp+h.speed*(t-ramp);}
                m.distance=std::fmod(at+d,h.lapLength);m.walked=walked+d;return m;
            }
            t-=walkTime;walked+=D;
        }
        m.weight=0;m.distance=h.stops[0].at*h.lapLength;m.walked=walked;return m;
    }
    void update(Human& h,float time) {
        const auto& m=h.drawModel();
        h.pose=h.bind;
        render::mat4 world;
        if(h.walker) {
            const auto motion=motionAt(h,time+h.offset);
            render::float3 pos;float heading;
            sample(h,motion.distance,pos,heading);
            render::sampleClip(h.bodyIdle,std::fmod(time+h.idle.seed*0.7f,h.bodyIdle.duration),h.pose);
            const float clipTime=std::fmod(motion.walked/h.strideMeters*h.walk.duration,h.walk.duration);
            if(motion.weight>0)render::sampleClip(h.walk,clipTime,h.pose,motion.weight);
            for(int r:h.roots)if(r>=0)h.pose[size_t(r)].t=h.bind[size_t(r)].t;   // the path carries the travel
            world=render::mat4::translate({pos.x,h.floorY,pos.z})*render::mat4::rotateY(heading+motion.look)*h.model;
            // Planted feet keep their world position while the path turns or the pace differs from the capture.
            if(motion.weight>0&&!h.stance[0].empty()) {
                const std::array<float,2> planted{render::bvhWalkStanceAt(h.stance,h.stanceKey,h.walk.duration,0,clipTime)*motion.weight,
                                                  render::bvhWalkStanceAt(h.stance,h.stanceKey,h.walk.duration,1,clipTime)*motion.weight};
                (void)h.stanceLock.apply(m,h.pose,world,h.walkLegs,planted);
            } else h.stanceLock.reset();
        } else if(h.figure) {
            render::sampleClip(h.bodyIdle,std::fmod(time+h.idle.seed*0.7f,h.bodyIdle.duration),h.pose);
            world=render::mat4::translate(h.standOn)*render::mat4::rotateY(h.yaw)*h.model;
        } else {
            render::sampleClip(h.bodyIdle,std::fmod(time,h.bodyIdle.duration),h.pose);
            world=h.model;
        }
        vivid::humanIdleFace(h.face,time,h.idle);
        speak(h,time);
        const float dt=time-h.lastTime;
        if(h.lastTime<0||dt<0||dt>0.5f)h.face.snap();else h.face.advance(dt);
        h.lastTime=time;
        if(h.imported) {
            // ARKit-named morph targets of the export; then the MetaHuman presentation drivers.
            (void)h.package->morphs.apply(h.face.frame(),h.pose);
            vivid::applyMetaHumanRig(h.package->rig,m,h.pose);
            // Every layer (idle, walk, morph-driven joints, correctives) is in: outfit and face rigs
            // follow the body rig, so garments never tear against it.
            if(!h.package->follow.empty())h.package->follow.apply(m,h.pose,h.facePose);
            else render::worldMatrices(m,h.pose,h.facePose);
            try{vivid::applyHumanBody(m,h.look,h.facePose);}catch(const std::exception&){}
        } else {
            render::worldMatrices(m,h.pose,h.motion);
            h.facePose.resize(h.motion.size());
            if(!h.asset.rig.compose(h.motion,h.facePose,h.face.frame()))h.facePose=h.motion;
            if(h.stream)(void)h.stream->dispatch(h.face.frame(),h.asset.facialBinding);
        }
        current=world;
    }
    render::mat4 current;
    // Conservative world box of a human: its whole path (walkers) or its stand (others), 2.2 m tall.
    static void humanBox(const Human& h,render::float3& lo,render::float3& hi) {
        if(h.walker&&!h.path.empty()) {
            lo=hi=h.path.front();
            for(const auto& p:h.path){lo={std::min(lo.x,p.x),0,std::min(lo.z,p.z)};hi={std::max(hi.x,p.x),0,std::max(hi.z,p.z)};}
            lo.y=h.floorY;hi.y=h.floorY;
        } else if(h.figure||h.imported){lo=hi=h.standOn;}
        else {lo=hi=h.head;lo.y-=1.8f;}
        lo=lo-render::float3{1.2f,0.1f,1.2f};hi=hi+render::float3{1.2f,2.2f,1.2f};
    }
    static bool boxInView(const render::mat4& vp,render::float3 lo,render::float3 hi) {
        int outside[6]={};
        for(int k=0;k<8;++k) {
            const render::float4 c=vp*render::float4{(k&1)?hi.x:lo.x,(k&2)?hi.y:lo.y,(k&4)?hi.z:lo.z,1};
            outside[0]+=c.x<-c.w;outside[1]+=c.x>c.w;outside[2]+=c.y<-c.w;outside[3]+=c.y>c.w;outside[4]+=c.w<=0;outside[5]+=c.z>c.w;
        }
        for(int o:outside)if(o==8)return false;
        return true;
    }
    uint64_t skippedOutOfView=0;
    void draw(render::Renderer3D& renderer,float seconds) {
        for(auto& hp:humans) {
            auto& h=*hp;
            // Out of the view frustum: no pose update (bones, morphs, rig follow: the largest VIVID CPU cost) and
            // no draw; the pose is a pure function of time, the planted-foot lock re-plants when it comes back.
            {render::float3 lo,hi;humanBox(h,lo,hi);
             if(!boxInView(renderer.viewProj(),lo,hi)){h.stanceLock.reset();++skippedOutOfView;continue;}}
            update(h,std::max(0.0f,seconds));
            render::ModelDraw md;md.model=&h.drawModel();md.world=current;md.nodeWorld=&h.facePose;
            if(h.imported){md.pose=&h.pose;md.materials=&h.materials;renderer.drawModel(md);continue;}
            // No override (bind face) when disabled or if this frame's dispatch failed.
            if(faceStream&&h.stream&&h.stream->attach(md))++streamDraws;else ++plainDraws;
            renderer.drawModel(md);
            if(h.asset.hair) {
                render::ModelDraw hair;hair.model=h.asset.hair.get();
                hair.world=current*vivid::humanRigidMatrix(h.facePose[size_t(h.asset.rig.head)]);
                renderer.drawModel(hair);
            }
        }
    }
    void release(gfx::Device& d) {
        if(job.valid())job.wait();
        if(!humans.empty()||!pending.empty()){Retired r;r.humans=std::move(humans);humans.clear();
            for(auto& h:pending)r.humans.push_back(std::move(h));pending.clear();retired.push_back(std::move(r));}
        if(!retired.empty())(void)d.waitForResourceIdle();
        collect(d,true);
    }
#endif
};
}
