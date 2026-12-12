// Fixed-workload rendering benchmark. No simulation, adaptive quality, or asset normalization.
#pragma once
#include "engine/render/MeshOcclusionCache.h"
#include "LightCacheKey.h"
#include "GeometryInputs.h"
#include "WalkStats.h"
#include "engine/render/ModelTextureBudget.h"
#include "engine/render/ProbeEnvironment.h"
#include "engine/render/LightGridCache.h"
#include "engine/platform/Platform.h"
#include "engine/render/Prisma.h"
#include "engine/render/PrismaVolumeData.h"
#include "engine/render/SunShadowCascadeSettings.h"
#include "engine/render/SunShadowCasterPages.h"
#include "engine/render/SunShadowReceiverFeedback.h"
#include "engine/render/SunShadowSampling.h"
#include "engine/gfx/GpuTier.h"
#include "engine/render/PrismaScreenLighting.h"
#include "SceneAssets.h"
#include "engine/world/NereidManifestHost.h"
#include "DynamicGiHost.h"
#include "LumaHost.h"
#include "engine/render/LumaLightChoreography.h"
#include "AnimatedLightingGeometry.h"
#include "engine/render/StaticPointBounce.h"
#include "engine/render/RtScene.h"
#include "CameraTour.h"
#include "WalkHost.h"
#include "VividHumans.h"
#ifdef AIVERSE_BENCH_VIVID
#include "engine/character/vivid/HumanStudioLighting.h"
#endif
#include <optional>
#include <cctype>
#ifdef AIVERSE_BENCH_RANGE
#include "WalkRange.h"   // hall 6 shooting range (walk mode)
#endif
#include "LodExhibit.h"
#include "WalkBar.h"
#include "WalkTimeOfDay.h"
#include <cstdlib>
#include <cstring>
#include "WalkSwitches.h"
#include "BenchStreaming.h"
#include "FrameStalls.h"
#include "GpuPassStats.h"
#include "WalkSwitchBindings.h"
#include "StreamedStaticGeometry.h"
#include "ModelWindRigHost.h"
#include "MacroFlyCamera.h"
#include "MacroReviewHud.h"
#include <set>
#include "engine/render/GeometryScene.h"
#include "SunStudy.h"
#include <chrono>
#include <fstream>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <thread>
#include <atomic>
#include <future>
#include "engine/render/ModelUploadSlices.h"
#include "engine/render/ModelVirtualTextureStreaming.h"
#include "BenchTerra.h"
#include "BenchWebExhibits.h"
#include "WalkStart.h"
#include "RecipeCheck.h"

namespace aiverse::bench {
using namespace render;
using Clock = std::chrono::steady_clock;
inline double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double,std::milli>(b-a).count(); }
struct Options {
    std::string scene, output="benchmark.json", profile="baseline", capture;
    int warmup=90, samples=240, camera=-1;
    std::string readLightCache,writeLightCache;
    std::string tourPath; float tourStart=0;
    bool benchmarkTour=false; // sample the complete route at fixed positions without per-frame readback
    std::string gfx; // --gfx gl|vulkan: RHI backend on Windows / Linux (AIVERSE_GFX wins)
    std::string videoDir; float videoFps=30; // --video DIR: offline tour render, one PPM per frame at a fixed 1/fps step
    std::string captureSequence, captureEach; float motionYaw=0, freezeTime=-1, previewSeconds=0, motionSpeed=0.018f;
    bool nereidRangeCulling=true;
    bool nereidRangeBatching=true;
    bool nereidCaptureTransferDisabled=false,nereidCaptureDemandDisabled=false;
    bool nereidCaptureOnly=false; // diagnostic: keep opaque capture, skip translucent NEREID
    std::string nereidGovernorValidation; // test-only fixed tier schedule: fade|dual
    bool macroReview=false; // --macro-review: metric free-flight, presentation only
    bool walk=false; // --walk: first-person walking in a window until Esc (presentation only)
    // --walk overrides (web: the same names as URL parameters, main.cpp): --start "x,y,z[,yawDeg[,pitchDeg]]"
    // replaces walk.start / yawDegrees / pitchDegrees, --tier 0..2 the first graphics tier, and --capture FILE
    // with --capture-frames N saves one frame after N walking frames once dynamic GI has converged (at most
    // 4N frames), then exits: a fixed-view still for before/after comparisons without walking there.
    std::string start; int tier=-1, captureFrames=120;
    bool still=false;   // --still / ?still: no walk.bodyCam motion (steady review, like --capture)
    int textureMiB=-1;   // --texture-mib / ?texture-mib=: model texture budget (ModelTextureBudget.h; recipe textureBudgetMiB), 0 = off
    bool stats=false;   // --stats / ?stats: walk performance overlay (WalkStats.h; recipe walk.stats)
    // --walk loading screen (BenchSplash.h): --splash full|loading|off (default: full for the walk, loading with
    // --capture or the autopilot, off elsewhere); --splash-frames DIR saves the frames of the screen and its fade.
    std::string splash, splashFrames;
    // Ray tracing (any scene): --rt-scene 1 builds the TLAS, --rt-debug <view> shows it
    // (instance|distance|mask|primitive). Override the scene key "rayTracing".
    // --rt-debug reflection (rt/phantoms): the scene's rayTracedReflections effect shows, in every reflected
    // pixel, the debug colour of the TLAS row its ray hit (report rayTracing.instanceList[].debugColor); the
    // other post effects (exposure, bloom, grading, AA) are removed so the colours reach the capture.
    std::string rtScene, rtDebug;
    bool rtDebugReflection=false;
    // RT reflections on any scene: --rt-reflections off|ssr|hybrid|full rewrites the scene's PRISMA
    // effects (adds/removes screenSpaceReflections / rayTracedReflections, keeps everything else);
    // --rt-reflections-json '<effect object>' merges extra rayTracedReflections parameters.
    std::string rtReflections, rtReflectionsJson;
    static Options parse(int argc,const char* const* argv) {
        Options o;
        for(int i=1;i<argc;++i) {
            std::string k=argv[i];if(k=="--benchmark-tour"){o.benchmarkTour=true;continue;}if(k=="--walk"){o.walk=true;continue;}if(k=="--still"){o.still=true;continue;}if(k=="--stats"){o.stats=true;continue;}if(k=="--macro-review"){o.macroReview=true;continue;}if(k=="--nereid-capture-only"){o.nereidCaptureOnly=true;continue;}if(k=="--nereid-no-range-culling"){o.nereidRangeCulling=false;continue;}if(k=="--nereid-no-range-batching"){o.nereidRangeBatching=false;continue;}if(k=="--nereid-no-native-capture-transfer"){o.nereidCaptureTransferDisabled=true;continue;}if(k=="--nereid-no-capture-demand-culling"){o.nereidCaptureDemandDisabled=true;continue;}
            if(i+1>=argc)throw std::runtime_error("missing option value: "+k);
            std::string v=argv[++i];
            if(k=="--read-light-cache")o.readLightCache=v;else if(k=="--write-light-cache")o.writeLightCache=v;else if(k=="--scene")o.scene=v;else if(k=="--output")o.output=v;else if(k=="--profile")o.profile=v;
            else if(k=="--tour")o.tourPath=v;else if(k=="--tour-start")o.tourStart=std::stof(v);
            else if(k=="--capture")o.capture=v;else if(k=="--warmup")o.warmup=std::stoi(v);
            else if(k=="--preview-seconds")o.previewSeconds=std::stof(v);else if(k=="--motion-speed")o.motionSpeed=std::stof(v);
            else if(k=="--sequence")o.captureSequence=v;else if(k=="--motion-yaw")o.motionYaw=std::stof(v);else if(k=="--freeze-time")o.freezeTime=std::stof(v);
            else if(k=="--capture-each")o.captureEach=v;else if(k=="--video")o.videoDir=v;else if(k=="--video-fps")o.videoFps=std::stof(v);
            else if(k=="--splash"){if(v!="full"&&v!="loading"&&v!="off")throw std::runtime_error("--splash: full, loading or off");o.splash=v;}
            else if(k=="--splash-frames")o.splashFrames=v;
            else if(k=="--start")o.start=v;else if(k=="--texture-mib")o.textureMiB=std::stoi(v);else if(k=="--tier")o.tier=std::stoi(v);else if(k=="--capture-frames")o.captureFrames=std::stoi(v);
            else if(k=="--gfx"){if(v!="gl"&&v!="vulkan")throw std::runtime_error("--gfx: gl or vulkan");o.gfx=v;}
            else if(k=="--samples")o.samples=std::stoi(v);else if(k=="--camera")o.camera=std::stoi(v);
            else if(k=="--nereid-governor-validation")o.nereidGovernorValidation=v;
            else if(k=="--rt-scene")o.rtScene=v;else if(k=="--rt-debug")o.rtDebug=v;
            else if(k=="--rt-reflections")o.rtReflections=v;else if(k=="--rt-reflections-json")o.rtReflectionsJson=v;
            else throw std::runtime_error("unknown option: "+k);
        }
        if(o.nereidCaptureOnly&&(o.walk||o.macroReview||!o.tourPath.empty()||!o.videoDir.empty()||
            !o.captureSequence.empty()||!o.rtDebug.empty()||o.motionYaw!=0||o.previewSeconds!=0||
            !std::isfinite(o.freezeTime)||o.freezeTime<0||o.profile!="low"))
            throw std::runtime_error("--nereid-capture-only requires low profile, frozen time and a stationary camera");
        if(o.benchmarkTour&&(o.tourPath.empty()||!o.videoDir.empty()||o.previewSeconds>0))
            throw std::runtime_error("--benchmark-tour requires --tour without --video or --preview-seconds");
        if(!o.tourPath.empty())o.camera=0;
        if(!o.videoDir.empty()&&(o.tourPath.empty()||o.walk))throw std::runtime_error("--video needs --tour (and no --walk)");
        if(!std::isfinite(o.videoFps)||o.videoFps<1||o.videoFps>240)throw std::runtime_error("--video-fps must be 1..240");
        if(o.macroReview){
            if(o.walk||!o.tourPath.empty()||!o.captureSequence.empty()||!o.capture.empty()||!o.videoDir.empty())
                throw std::runtime_error("--macro-review cannot be combined with walk, tour or capture");
            if(o.camera<0)o.camera=0;
            if(o.previewSeconds==0)o.previewSeconds=3600;
            o.motionSpeed=0;
        }
        if(o.walk){if(!o.tourPath.empty()||!o.captureSequence.empty())throw std::runtime_error("--walk cannot be combined with --tour or --sequence");
            if(o.camera<0)o.camera=0;o.previewSeconds=3600;o.motionSpeed=0;}
        if(!std::isfinite(o.tourStart)||o.tourStart<0)throw std::runtime_error("invalid tour start");
        if(o.tier<-1||o.tier>2)throw std::runtime_error("--tier: 0 (Low), 1 (Medium) or 2 (High)");
        if(o.captureFrames<1||o.captureFrames>100000)throw std::runtime_error("--capture-frames: 1..100000");
        if(!o.start.empty()&&!o.walk)throw std::runtime_error("--start needs --walk");
        if(o.textureMiB< -1||o.textureMiB>65536)throw std::runtime_error("--texture-mib: 0..65536 (0 = no budget)");
        if(!o.start.empty()&&!isWalkPoseName(o.start))(void)parseWalkStart(o.start);   // report a malformed value before loading (names resolve against walk.poses)
        if(!o.tourPath.empty()&&(!o.captureSequence.empty()||o.motionYaw!=0))throw std::runtime_error("tour cannot use frame-step validation motion or sequence capture");
        if(o.scene.empty()||o.warmup<1||o.samples<(std::getenv("AIVERSE_BENCH_QUICK")?1:30)||o.samples>100000||o.warmup>10000||o.camera < -1)throw std::runtime_error("require --scene; warmup 1..10000; samples 30..100000; camera >= 0 (or omit)");
        if(o.profile!="baseline"&&o.profile!="hdr"&&o.profile!="low"&&o.profile!="full")throw std::runtime_error("profile: baseline, hdr, full or low");
        if(!std::isfinite(o.motionYaw)||!std::isfinite(o.freezeTime)||std::abs(o.motionYaw)>0.1f||o.freezeTime < -1)throw std::runtime_error("invalid validation motion/time");
        if(!o.captureSequence.empty()&&o.camera<0)throw std::runtime_error("sequence capture requires one --camera");
        render::RtDebugView rtView;
        if(o.rtDebug=="reflection"){o.rtDebugReflection=true;o.rtDebug.clear();}
        if(!o.rtDebug.empty()&&!render::parseRtDebugView(o.rtDebug,rtView))throw std::runtime_error("--rt-debug: off, instance, distance, mask, primitive or reflection");
        if(!o.rtScene.empty()&&o.rtScene!="0"&&o.rtScene!="1")throw std::runtime_error("--rt-scene: 0 or 1");
        if(!o.rtReflections.empty()&&o.rtReflections!="off"&&o.rtReflections!="ssr"&&o.rtReflections!="hybrid"&&o.rtReflections!="full")
            throw std::runtime_error("--rt-reflections: off, ssr, hybrid or full");
        if(!std::isfinite(o.previewSeconds)||o.previewSeconds<0||o.previewSeconds>3600||!std::isfinite(o.motionSpeed)||std::abs(o.motionSpeed)>1)throw std::runtime_error("invalid preview duration/speed");
        if(o.previewSeconds>0&&(!o.captureSequence.empty()||o.camera<0))throw std::runtime_error("preview requires one camera and no sequence readback");
        if(!o.nereidGovernorValidation.empty()&&
           ((o.nereidGovernorValidation!="fade"&&o.nereidGovernorValidation!="dual")||
            o.profile!="baseline"||o.camera<0||o.samples<36||o.freezeTime<0||
            o.walk||o.macroReview||!o.tourPath.empty()||o.previewSeconds>0||o.motionYaw!=0||
            !o.videoDir.empty()||o.nereidCaptureOnly||!o.rtDebug.empty()||o.rtDebugReflection))
            throw std::runtime_error("--nereid-governor-validation fade|dual requires stationary baseline camera, frozen time, >=36 samples");
        return o;
    }
};
struct Bench {
    Options options;
#ifdef __EMSCRIPTEN__
    BenchWebExhibits webExhibits;
#endif
    Json config,report=Json::object(),rows=Json::array();
    platform::HostedView content;
    Renderer3D renderer;
    SunVsmSettings sunVsm;
    bool sunVsmSubmitted=false;
    size_t sunVsmSourceInstances=0,sunVsmExpectedGeometryInstances=0;
    SunVsmWorldBounds sunVsmEnvelope{};
    std::string sunVsmReason,sunVsmSourceRefusal;
    Prisma post;
    PrismaVolumeStack prismaVolumes;   // recipe "prismaVolumes": camera-local postfx profiles (by eye position)
    PrismaScreenLighting screen;
    SceneAssets additions;
    world::NereidManifestHost water;
    double previousWaterPreviewTime=-1;
    DynamicGiHost dynamicGi;
    ModelWindRigHost modelWindRig;
    LumaHost luma;
    // Recipe "movingLights" (engine LumaLightChoreography): deterministic moving
    // Luma sources, published every frame from the frame clock (see draw()). An object or an array of
    // blocks (each with its own namespace, region, switch and streaming cell: one per room).
    std::vector<LumaLightChoreography> movingLights;
    bool forwardMovingPointLights=false;
    size_t movingLightCount() const {size_t n=0;for(const auto& m:movingLights)n+=m.count();return n;}
    static constexpr uint32_t kVividStudioNamespace=0x56495644;   // 'VIVD': Luma keys (namespace << 32) | human * 4 + light
#ifdef AIVERSE_BENCH_VIVID
    // Recipe "vivid": {"studioLighting": {preset, rotation, gain, backdrop}, "studioLightingSwitch": id}: the
    // Studio Look Lab rig (vivid::HumanStudioLighting) around every standing VIVID human, as Luma sources.
    std::optional<vivid::HumanStudioLighting> vividStudio;std::string vividStudioSwitch;
    size_t vividStudioLights() const {if(!vividStudio)return 0;size_t n=0;for(const auto& h:config["vivid"]["humans"].items())n+=h.has("path")?0:4;return n;}
#else
    size_t vividStudioLights() const {return 0;}
#endif
    size_t movingLightTotal() const {return movingLightCount()+vividStudioLights();}
    std::vector<LumaLight> movingFrame;std::vector<LumaLightChoreography::Halo> movingHalos;
    size_t movingPublished=0,movingFramesActive=0;
    AnimatedLightingGeometry animatedGeometry;
    int lightingPoseView=-1,lightingPoseFrame=-1;
    float lightingPoseSeconds=0;
    CameraTour tour; int tourShot=-1;
    render::float3 walkEye{0,0,0};
    WalkHost walk; Clock::time_point lastWalk{};
    VividHumans vivid;   // recipe "vivid": VIVID digital humans (VividHumans.h)
#ifdef AIVERSE_BENCH_RANGE
    WalkRange range;
#endif
    // --walk bottom bar (WalkBar.h): time-of-day presets (WalkTimeOfDay.h, keys 1-4) and host hooks.
    WalkBar walkBar; WalkTimeOfDay timeOfDay; Clock::time_point lastBar{};
    // Preserve the current time-of-day density separately from the camera-dependent fade.
    float enclosedCellCeiling=0, enclosedCellFade=0;
    float volumeDensity=0, volumeFadeStart=0, volumeFadeEnd=0, volumeAboveScale=1;
    VolumetricLight baseVolume; PhysicalSkySettings baseSky; render::float3 clearColor{.1f,.15f,.23f};
    // ---- HOOK (tree growth/death timeline, branch museum/trees, apps/renderbench/WalkTree.h) ----
    // The tree owner calls registerTreeAge(setAge, stages, initialAge) once (after or before init):
    // the bar then shows a "Дерево · Tree" group with an age slider 0..1 and one button per stage
    // (label, age). Without a registration nothing is shown. No tree logic or collision lives here.
    std::function<void(float)> treeAgeHook;
    void registerTreeAge(std::function<void(float)> setAge,std::vector<std::pair<std::string,float>> stages={},float initialAge=1) {
        treeAgeHook=std::move(setAge);
        auto& g=walkBar.group("tree","Дерево · Tree");g.buttons.clear();g.visible=bool(treeAgeHook);
        g.hasSlider=true;g.slider.label="";g.slider.min=0;g.slider.max=1;g.slider.value=std::clamp(initialAge,0.f,1.f);
        g.slider.change=[this](float age){if(treeAgeHook)treeAgeHook(age);};
        for(const auto& [label,age]:stages)
            g.buttons.push_back({label,0,[this,age=std::clamp(age,0.f,1.f)]{if(auto* t=walkBar.find("tree")){t->slider.value=age;}if(treeAgeHook)treeAgeHook(age);},
                                 [this,age=std::clamp(age,0.f,1.f)]{auto* t=walkBar.find("tree");return t&&std::abs(t->slider.value-age)<.005f;}});
    }
    // ---- end HOOK ----
    // Light switches (WalkSwitches.h): the static grid keeps a CPU copy for runtime relighting.
    WalkSwitches switches; StaticLightGrid lightGrid; size_t recipeLightBase=0;
    std::vector<float> baseLightIntensity; bool switchToggled=false;
    WalkSwitchBindings switchBindings;   // emissive nodes / rockers in resident and streamed models
    std::vector<mat4> mainNodeWorld;   // main model per-node override (rockers), empty: bindWorld
    void walkEvent(const platform::Event& e) {
        using platform::EventType;
        if(options.macroReview){
            using platform::Key;
            if(reviewCameras.empty())return;
            if(e.type==EventType::FocusLost){reviewFly.clear();platform::setPointerLock(false);return;}
            if(e.type==EventType::MouseDown&&e.button==0&&!platform::pointerLocked()){
                platform::setPointerLock(true);return;
            }
            if(e.type==EventType::MouseMove&&platform::pointerLocked()){
                reviewFly.mouse(e.deltaX,e.deltaY);reviewCamera=reviewFly.camera();return;
            }
            bool cut=false,speedChanged=false;
            if(e.type==EventType::MouseWheel){reviewFly.scaleSpeed(e.wheelY);speedChanged=true;}
            if(e.type==EventType::KeyDown||e.type==EventType::KeyUp){
                const bool down=e.type==EventType::KeyDown;
                reviewFly.key(e.key,down);
                if(down&&!e.repeat)switch(e.key){
                case Key::Escape:
                    reviewFly.clear();
                    if(platform::pointerLocked())platform::setPointerLock(false);
                    else {done=true;platform::requestQuit();}
                    return;
                case Key::PageUp: reviewIndex=(reviewIndex+reviewCameras.size()-1)%reviewCameras.size();cut=true;break;
                case Key::PageDown: reviewIndex=(reviewIndex+1)%reviewCameras.size();cut=true;break;
                case Key::Home: cut=true;break;
                case Key::F2: macroHud.toggle();break;
                case Key::Equal: reviewFly.scaleSpeed(2);speedChanged=true;break;
                case Key::Minus: reviewFly.scaleSpeed(-2);speedChanged=true;break;
                default:break;
                }
            }
            if(cut){
                reviewFly.reset(reviewCameras[reviewIndex]);reviewCamera=reviewFly.camera();
                macroShadowAnchored=false;macroHud.cameraCut();
                screen.reset();post.resetMotionHistory();speedChanged=true;
            }
            if(speedChanged)
                std::fprintf(stderr,"[macro-review] preset=%zu flight speed=%.6f m/s\n",reviewIndex+1,reviewFly.speed);
            return;
        }
#ifdef AIVERSE_BENCH_RANGE
        // Hall 6 range first: E at the weapon stand (or with the pistol in hand), click/R while holding.
        if(walk.enabled&&!walk.autopilot&&range.event(e))return;
#endif
        if(walk.enabled&&switches.targeted>=0&&!walk.autopilot) {
            const bool key=e.type==EventType::KeyDown&&!e.repeat&&e.key==platform::Key::E&&!walk.flying;   // E flies up in fly mode
            const bool click=e.type==EventType::MouseDown&&e.button==0&&platform::pointerLocked();
            if ((key || click) && switches.toggle(switches.targeted)) {
                switchToggled = true;
#ifdef AIVERSE_BENCH_RANGE
                const auto& sw = switches.items[size_t(switches.targeted)];
                range.play(sw.on ? "switch_on" : "switch_off", &sw.position);
#endif
                return;
            }
        }
        if(walk.enabled&&walkBar.event(e))return;
        walk.event(e);
    }
    void initSwitches() {
        switches.load(config["walk"],config["pointLights"],recipeLightBase,additions.lights.size());
        if(switches.items.empty())return;
        for(const auto& l:additions.lights)baseLightIntensity.push_back(l.intensity);
        if(!lightGrid.texels.empty()){
            const size_t records=lightGrid.indexLights(additions.lights);
            report.set("walkSwitchGridRecords",Json::number(int64_t(records)));
        }
        switchBindings.reset(switches);
        // Streamed models (BenchStreaming.h) join when published and leave when released; a
        // re-published model is a fresh copy and gets its material copies and current levels again.
        for(const auto& [key,item]:streaming.content)if(!item.geometry)switchBindings.declareStreamed(item.id,item.path);
        std::vector<WalkSwitchBindings::Target> targets{{model.get(),&mainNodeWorld,config.getStr("model"),"main"}};
        for(auto& a:additions.assets)if(!a.animated)targets.push_back({a.model.get(),&a.nodeOverride,a.path,a.id});
        for(const auto& t:targets){switchBindings.noteStartup(t);switchBindings.bind(t,switches);}
        for(auto& [key,item]:streaming.content)if(item.model)bindStreamedSwitches(item);   // already resident
        streaming.onModelPublished=[this](BenchStreaming::Content& c){bindStreamedSwitches(c);};
        streaming.onModelRetired=[this](BenchStreaming::Content& c){switchBindings.unbind(c.model.get());};
        switchBindings.finish(switches);
        const size_t clones=switchBindings.clones;
        report.set("walkSwitchMaterialCopies",Json::number(int64_t(clones)));
        report.set("walkSwitches",Json::number(int64_t(switches.items.size())));
        applySwitches(true);
    }
    // Pushes switch levels to their owners: grid records, the dynamic light list, emissive materials, rockers.
    void applySwitches(bool all) {
        std::vector<uint32_t> changed;
        for(size_t i=0;i<additions.lights.size()&&i<baseLightIntensity.size();++i) {
            const float level=WalkSwitches::shaped(switches.lightLevel(i));
            if(!all&&additions.lights[i].intensity==baseLightIntensity[i]*level)continue;
            additions.lights[i].intensity=baseLightIntensity[i]*level;
            if(!lightGrid.lightRecords.empty())lightGrid.setLightScale(i,{level,level,level},&changed);
        }
        if(!changed.empty()&&!renderer.lights.updateStaticLightGrid(lightGrid,changed))std::fprintf(stderr,"walk: static light grid update failed\n");
        switchBindings.apply(switches);
    }
    void bindStreamedSwitches(BenchStreaming::Content& c) {
        if(switches.items.empty()||!c.model)return;
        switchBindings.bind({c.model.get(),&c.nodeWorld,c.path,c.id},switches);
        report.set("walkSwitchMaterialCopies",Json::number(int64_t(switchBindings.clones)));
    }
    void updateSwitches(gfx::Device& d,double dt,const Camera& camera) {
        if(switches.items.empty())return;
        const float3 eye=camera.eye(),ahead=camera.target-eye;
        switches.pick(eye,dot(ahead,ahead)>1e-10f?normalize(ahead):float3{0,0,1});
        if(switches.targeted>=0) {
            const auto& sw=switches.items[size_t(switches.targeted)];
            walkBar.hint=std::string(walk.flying?"Клик — свет":"E / клик — свет")+(sw.label.empty()?"":" · "+sw.label)+(sw.on?" (вкл.)":" (выкл.)")+
                         "   "+(walk.flying?"Click: light":"E / click: light")+(sw.on?" (on)":" (off)");
        }
#ifdef AIVERSE_BENCH_RANGE
        else if (range.held || range.atPickupStand)
            walkBar.hint = range.held ? "E · Return pistol" : "E · Pick up pistol";
#endif
        else walkBar.hint.clear();
        if(switchToggled) {
            switchToggled=false;
            if(dynamicGi.enabled&&dynamicGi.lights.size()==additions.lights.size()) {
                std::vector<float> scales(additions.lights.size());
                for(size_t i=0;i<scales.size();++i)scales[i]=switches.lightLevel(i,true);
                if(!dynamicGi.setLightScales(d,scales))std::fprintf(stderr,"walk: dynamic GI light update rejected\n");
            }
        }
        if(switches.update(dt))applySwitches(false);
    }
    TimeOfDayState sceneTimeOfDay() const {
        TimeOfDayState s;const auto& l=renderer.lighting;
        s.sunDirection=normalize(l.sunDir);s.sunColor=l.sunColor;s.sunIntensity=l.sunIntensity;s.skyColor=l.skyColor;s.groundColor=l.groundColor;
        s.fogColor=l.fogColor;s.clearColor=clearColor;s.nightGlow=renderer.lights.nightGlow();
        s.skySunRadiance=baseSky.sunRadiance;s.skyCoverage=baseSky.coverage;s.skyHaze=baseSky.haze;
        s.volumeDensity=baseVolume.density;s.volumeTint=baseVolume.tint;s.volumeAmbient=baseVolume.ambient;
        s.gi=dynamicGi.enabled?dynamicGi.environment:GiEnvironmentLight{};
        return s;
    }
    void applyTimeOfDay(const TimeOfDayState& s) {
        auto& l=renderer.lighting;
        l.sunDir=s.sunDirection;l.sunColor=s.sunColor;l.sunIntensity=s.sunIntensity;l.skyColor=s.skyColor;l.groundColor=s.groundColor;l.fogColor=s.fogColor;
        renderer.lights.setNightGlow(s.nightGlow);clearColor=s.clearColor;
        auto sky=baseSky;sky.sunRadiance=s.skySunRadiance;sky.coverage=s.skyCoverage;sky.haze=s.skyHaze;post.setPhysicalSky(sky);
        auto volume=baseVolume;volumeDensity=volume.density=s.volumeDensity;volume.tint=s.volumeTint;volume.ambient=s.volumeAmbient;screen.setVolumetricLight(volume);
    }
    Json timeOfDayData() const {
        Json data=config["walk"]["timeOfDay"];
        if(data.type()==Json::Type::String) {
            std::string text;if(!platform::readContentFile(data.str(),text))throw std::runtime_error("walk.timeOfDay: cannot read "+data.str());
            data=Json::parse(text);
        }
        return data;
    }
    struct TourLightKey { double seconds; TimeOfDayState state; };
    std::vector<TourLightKey> tourLightKeys;
    void loadTourLighting() {
        if(tour.shots.empty() || options.walk) return;
        const auto& track=report["cameraTour"];
        if(!track.has("timeOfDayKeys")) return;
        const auto& keys=track["timeOfDayKeys"];
        if(!keys.isArray() || !keys.size()) throw std::runtime_error("tour: expected timeOfDayKeys array");
        WalkTimeOfDay lighting;
        lighting.load(timeOfDayData(),sceneTimeOfDay());
        tourLightKeys.clear();
        for(const auto& key:keys.items()) {
            const double seconds=key["seconds"].toDouble(-1);
            const auto id=key.getStr("preset");
            if(!key["seconds"].isNumber() || !std::isfinite(seconds) || seconds<0 || seconds>tour.duration ||
               (!tourLightKeys.empty() && seconds<=tourLightKeys.back().seconds))
                throw std::runtime_error("tour: expected increasing light key times within the tour");
            auto preset=std::find_if(lighting.presets.begin(),lighting.presets.end(),
                                     [&](const auto& p){return p.id==id;});
            if(preset==lighting.presets.end()) throw std::runtime_error("tour: unknown lighting preset "+id);
            tourLightKeys.push_back({seconds,preset->state});
        }
    }
    void sampleTourLighting(double seconds) {
        if(tourLightKeys.empty()) return;
        auto next=std::upper_bound(tourLightKeys.begin(),tourLightKeys.end(),seconds,
                                   [](double at,const TourLightKey& key){return at<key.seconds;});
        if(next==tourLightKeys.begin()) return applyTimeOfDay(next->state);
        const auto& previous=*(next-1);
        if(next==tourLightKeys.end()) return applyTimeOfDay(previous.state);
        const float t=float((seconds-previous.seconds)/(next->seconds-previous.seconds));
        applyTimeOfDay(TimeOfDayState::mix(previous.state,next->state,t*t*(3-2*t)));
    }
    void startTimeOfDay(gfx::Device& d,const std::string& id) {
        timeOfDay.load(timeOfDayData(),sceneTimeOfDay());
        int index=-1;for(size_t i=0;i<timeOfDay.presets.size();++i)if(timeOfDay.presets[i].id==id)index=int(i);
        if(index<0)throw std::runtime_error("AIVERSE_BENCH_TIME_OF_DAY: no walk.timeOfDay preset "+id);
        const auto& state=timeOfDay.presets[size_t(index)].state;
        timeOfDay.now=timeOfDay.from=state;timeOfDay.current=timeOfDay.target=index;timeOfDay.changed=false;
        applyTimeOfDay(state);
        if(dynamicGi.enabled&&!dynamicGi.setEnvironment(d,state.gi))std::fprintf(stderr,"time of day: dynamic GI environment rejected\n");
        renderer.rebakeReflectionProbes();
        report.set("timeOfDay",Json::string(id));
    }
    int requestedGraphicsTier=-1, appliedGraphicsTier=-1;
    void applyWalkQuality(int tier) {
        constexpr ShadowQuality shadows[]={ShadowQuality::Low,ShadowQuality::Medium,ShadowQuality::High};
        // Keep textured emission on exhibit labels at every tier.
        constexpr MaterialQuality materials[]={MaterialQuality::Medium,MaterialQuality::Medium,MaterialQuality::High};
        constexpr PrismaQuality effects[]={PrismaQuality::Low,PrismaQuality::Medium,PrismaQuality::High};
        renderer.setShadowQuality(shadows[tier]);
        renderer.setMaterialQuality(materials[tier]);
        // A linear scene is required by both the static light grid and LUMA.
        // Keep the receiver passes on Low and scale shadows and screen effects independently.
        post.setQuality(tier==0 && (luma.enabled||config.getBool("staticPointLightGrid",false))?PrismaQuality::Medium:effects[tier]);
#ifdef AIVERSE_MUSEUM_IOS
        std::ofstream(std::filesystem::path(platform::userDataDir())/"museum-quality.txt")<<tier;
#endif
        appliedGraphicsTier=tier;
        std::fprintf(stderr,"[museum] graphics tier %d, shadows %d, materials %d, post %d\n",
                     tier,int(renderer.shadowQuality()),int(renderer.materialQuality()),int(post.quality()));
    }
    void initWalkBar(gfx::Device& d) {
        auto& quality=walkBar.group("quality","Graphics");
        constexpr const char* labels[]={"Low","Medium","High"};
#ifdef __EMSCRIPTEN__
        requestedGraphicsTier=0;
#else
        requestedGraphicsTier=platform::isTouchDevice()?0:options.profile=="low"?0:2;
#endif
        // Recipe walk.graphicsTier (0..2) replaces the platform default; touch devices stay on Low unless
        // --tier / ?tier= asks explicitly.
        if(config["walk"].has("graphicsTier")){
            const double t=config["walk"]["graphicsTier"].toDouble(-1);
            if(!(t==0||t==1||t==2))throw std::runtime_error("walk.graphicsTier must be 0, 1 or 2");
            if(platform::isTouchDevice())std::fprintf(stderr,"[walk] walk.graphicsTier %d ignored on a touch device (Low); use ?tier= to force\n",int(t));
            else requestedGraphicsTier=int(t);
        }
        if(options.tier>=0)requestedGraphicsTier=options.tier;
#ifdef AIVERSE_MUSEUM_IOS
        int saved=-1;
        if(std::ifstream(std::filesystem::path(platform::userDataDir())/"museum-quality.txt")>>saved && saved>=0 && saved<=2)
            requestedGraphicsTier=saved;
#endif
        for(int tier=0;tier<3;++tier)
            quality.buttons.push_back({labels[tier],0,[this,tier]{requestedGraphicsTier=tier;},
                                       [this,tier]{return appliedGraphicsTier==tier;}});
        Json data=timeOfDayData();
        timeOfDay.load(data,sceneTimeOfDay());
        if(!timeOfDay.empty()) {
            auto& g=walkBar.group("time","");
            for(size_t i=0;i<timeOfDay.presets.size();++i) {
                const auto& p=timeOfDay.presets[i];
                const auto separator=p.label.find(" · ");
                const bool compact=platform::isTouchDevice();
                const auto label=compact && separator!=std::string::npos?p.label.substr(separator+std::string(" · ").size()):p.label;
                g.buttons.push_back({label,compact?0:p.key,[this,i]{timeOfDay.select(int(i));},[this,i]{return timeOfDay.target==int(i);}});
            }
            report.set("walkTimeOfDayPresets",Json::number(int64_t(timeOfDay.presets.size())));
        }
        walkBar.help="Клик — обзор мышью · WASD · Shift бег · Space прыжок · F полёт · 1-4 время суток · E — выключатель / оружие · T рост дерева, [ ] стадии · L уровни LOD · G стриминг · Esc — отпустить мышь / выйти\n"
                     "Click: mouse look · WASD · Shift run · Space jump · F fly · 1-4 time of day · E: switch / weapon · T: tree growth, [ ]: stages · L: LOD levels · G: streaming · Esc: release / quit";
        // scene "walk.font" (content path, e.g. a font shipped next to a packaged scene), else the engine UI
        // font of the build tree; ImGuiLayer falls back to engine/fonts/ui.ttf under the content root.
#ifdef AIVERSE_BENCH_ENGINE_ASSETS
        std::string font=AIVERSE_BENCH_ENGINE_ASSETS "/fonts/ui.ttf";
#else
        std::string font="engine/fonts/ui.ttf";
#endif
        // walk.help replaces the museum key help ("" = none); walk.controlBar false hides the bar (keys still
        // work); walk.hideBarWhenLocked shows only the crosshair while mouse-look is captured; walk.crosshair.
        if(config["walk"].has("help"))walkBar.help=config["walk"].getStr("help");
        walkBar.shown=config["walk"].getBool("controlBar",true);
        walkBar.hideWhenLocked=config["walk"].getBool("hideBarWhenLocked",false);
        walkBar.crosshair=config["walk"].getBool("crosshair",true);
        if(options.stats||config["walk"].getBool("stats",false)) {   // performance overlay: CPU sections, pacing, GPU passes
            gpuPasses.requested=true;   // per-pass GPU timeline where the device has one (Metal)
            stalls.onFrame=[this](double interval,const std::vector<std::pair<std::string,double>>& cpu){walkStats.frame(interval,cpu);};
            gpuPasses.onFrame=[this](const std::map<std::string,float>& labels){walkStats.gpuFrame(labels);};
            walkBar.overlay=[this,gpuName=d.info().name.substr(0,56)]{
                const ImGuiViewport* vp=ImGui::GetMainViewport();
                ImGui::SetNextWindowPos(ImVec2(vp->Pos.x+10,vp->Pos.y+10+platform::safeAreaInsets().top),ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(.55f);
                if(ImGui::Begin("##walkstats",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|
                                ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoInputs)) {
                    ImGui::Text("%s · profile %s",gpuName.c_str(),options.profile.c_str());
                    for(const auto& line:walkStats.lines(gpuPasses.enabled))ImGui::TextUnformatted(line.c_str());
                    ImGui::TextUnformatted(textureLine().c_str());
                }
                ImGui::End();
            };
            std::fprintf(stderr,"[walk] stats overlay on\n");
        }
        if(const auto f=config["walk"].getStr("font");!f.empty())font=f;
        if(!walkBar.init(d,font))std::fprintf(stderr,"walk: control bar unavailable (%s); keys 1-4 still work\n",d.lastError().c_str());
        if(timeOfDay.takeChange())applyTimeOfDay(timeOfDay.now);
        timeOfDay.changed=false;
    }
    // Per frame before beginScene: advance the preset blend and push values to their owners.
    void updateTimeOfDay(gfx::Device& d,double dt) {
        const bool selected=timeOfDay.takeChange();
        if(selected&&dynamicGi.enabled&&timeOfDay.target>=0) {
            auto gi=timeOfDay.presets[size_t(timeOfDay.target)].state.gi;
            if(!dynamicGi.setEnvironment(d,gi))std::fprintf(stderr,"walk: dynamic GI environment rejected\n");
        }
        const bool wasBlending=timeOfDay.blending();
        const bool changedNow=timeOfDay.update(dt);
        if(changedNow)applyTimeOfDay(timeOfDay.now);
        // New light: capture the reflection probes again once the preset blend has settled.
        if((changedNow&&wasBlending&&!timeOfDay.blending())||(selected&&!timeOfDay.blending()))renderer.rebakeReflectionProbes();
    }
    render::GeometryScene geometryScene; bool hasGeometryScene=false;
    LodExhibit lodExhibit;   // LOD gallery (recipe/museum hall data "lodExhibit")
    render::float3 tourEye{};bool haveTourEye=false;   // tour camera of the last frame (streaming observer)
    StreamedStaticGeometry streamedStatic;   // streamed "bake"/"collide" models: start-up casters + walk collision
    BenchStreaming streaming;   // recipe "streaming": cells of models / the geometryScene loaded near the camera
#ifdef AIVERSE_BENCH_TERRA
    BenchTerra terra;   // recipe "terra": TerraWeave forest + Horizon HLOD (mountains, canopy) around the scene
#endif
    render::ModelVirtualTextureStreaming vt;   // recipe "virtualTextures": streamed base colours (engine)
    std::vector<gfx::TextureHandle> mirrorMasks;   // planarMirrors[].mask textures (owned here)
    gfx::VirtualTextureArchiveVersion vtArchive;std::vector<std::string> vtMaterials;render::ModelVirtualTextureSettings vtSettings;
    std::unique_ptr<Model> model;
    std::vector<Camera> cameras,reviewCameras;
    Camera reviewCamera{};size_t reviewIndex=0;
    MacroFlyCamera reviewFly; Clock::time_point lastReview{};
    MacroReviewHud macroHud;
    float macroShadowRadius=0.f,macroShadowMinRadius=0.f,macroShadowActiveRadius=0.f;
    StaticShadowGeometry reviewShadowSurfaces;
    float3 macroShadowSubject{}; bool macroShadowSubjectSet=false;
    float3 macroShadowAnchor{}; bool macroShadowAnchored=false;
    // macroShadowGround: the altitude bands measure from this floor height, and above releaseAltitude
    // (walk eye height) the sun map returns to the whole model.
    float macroShadowGroundY=0.f,macroShadowReleaseAltitude=0.f;
    std::vector<std::string> cameraNames;
    std::map<uint64_t,size_t> tags;
    std::map<int,render::NereidWaterGovernor> waterGovernors;
    std::map<int,render::NereidWaterTransition> waterTransitions;
    render::NereidWaterSampleQueue waterGovernorPending;
    void consumeWaterGovernorSample(int camera,render::NereidWaterFrameSample sample){
        if(auto g=waterGovernors.find(camera);g!=waterGovernors.end())g->second.observe(sample);
    }
    gfx::PassDesc output;
    std::function<void(gfx::Device::CaptureFn)> readOutput;
    int width=1280,height=720,view=0,frame=0,drain=0,sequenceCaptures=0,timeOfDayView=-1,dualWarmHold=0;
    bool eachPending=false;std::vector<std::string> cameraTimeOfDay;std::string appliedTimeOfDay;
    std::optional<TimeOfDayState> startState;
    bool sequencePending=false, ownsFrame=true;
    bool platformFrameActive=false; // scoped by the actual platform frame callback
    static constexpr int kNereidCycleCaptures=36;
    Clock::time_point validationCaptureStarted{};
    int sequenceCaptureLimit()const{
        return options.nereidGovernorValidation.empty()?16:kNereidCycleCaptures;
    }
    int drawableCaptureWidth=0,drawableCaptureHeight=0; // mobile drawable may exceed internal HDR size
    int videoFrames=0; // --video: frames written
    std::vector<float> walkFrameMs; // --walk: wall-clock time between frames
    std::shared_ptr<render::ModelTextureBudgetLedger> textureLedger=std::make_shared<render::ModelTextureBudgetLedger>();   // main + additions + streamed
    WalkStats walkStats;            // --stats / walk.stats overlay
    Json lightCacheInputs;          // autoLightCache: geometry inputs of the bake being written (<cache>.inputs.json)
    GpuPassStats gpuPasses;         // AIVERSE_GPU_PASSES=1: per-encoder GPU timeline (GpuPassStats.h)
    FrameStalls stalls;             // --walk (or AIVERSE_FRAME_STALLS=1): frames > 25 ms with their owner-thread breakdown
    gfx::Device::PipelineBuildStats lastPipelineStats{};
    uint64_t tag=0;
    gfx::GpuTimingRouter::Subscriber timingSubscriber=0;
    bool done=false,failed=false,gpuSupported=true,captureRequested=false,captured=false;
    std::string error;
    Clock::time_point lastProgress=Clock::now(), previewStart;
    explicit Bench(Options o):options(std::move(o)) {
        config=Json::parseFile(options.scene);
        // Every recipe problem up front (RecipeCheck.h); the section parsers below still stop at the first error.
        {   Json ignored=Json::array();size_t errors=0;
            for(const auto& issue:checkRecipe(config,options.profile)){
                std::fprintf(stderr,"[recipe] %s %s%s%s\n",issue.error?"error":"warning",issue.path.c_str(),issue.path.empty()?"":": ",issue.message.c_str());
                if(issue.error)++errors;else ignored.push(Json::string(issue.path+": "+issue.message));
            }
            if(errors)std::fprintf(stderr,"[recipe] %zu error(s); check offline with aiverse_scene_check %s\n",errors,options.scene.c_str());
            if(ignored.size())report.set("ignoredSettings",ignored);
        }
        if(options.macroReview&&!config.has("macroMode"))throw std::runtime_error("--macro-review requires a MACRO recipe");
        if(!options.tourPath.empty()){
            auto track=Json::parseFile(options.tourPath);tour.load(track);
            if(options.tourStart>=tour.duration)throw std::runtime_error("tour start is past the end");
            options.previewSeconds=float(options.previewSeconds>0?std::min(double(options.previewSeconds),tour.duration-options.tourStart):tour.duration-options.tourStart);
            report.set("cameraTour",track);
        }
        width=int(config.getInt("width",1280));height=int(config.getInt("height",720));
        if(width<64||height<64||width>8192||height>8192)throw std::runtime_error("invalid resolution");
        content.contentRoot=std::filesystem::absolute(options.scene).parent_path().string();
        {   // Packaged Metal IR libraries (tools/metal/precompile.py --libraries-only): "engine/metal/<sha>.metallib"
            // resolves under <scene>/engine (or AIVERSE_BENCH_ENGINE_DIR), so no shader compiles from source at
            // start. Set before the device exists (its pipeline archive is read at creation).
            std::error_code ec;const char* dir=std::getenv("AIVERSE_BENCH_ENGINE_DIR");
            const auto engine=dir&&*dir?std::filesystem::path(dir):std::filesystem::path(content.contentRoot)/"engine";
            if(platform::engineAssetsDir().empty()&&std::filesystem::is_directory(engine/"metal",ec)){
                platform::setEngineAssetsDir(engine.string());
                std::fprintf(stderr,"[renderbench] packaged Metal libraries: %s\n",(engine/"metal").string().c_str());
            }
        }
        if(!options.captureSequence.empty())std::filesystem::create_directories(options.captureSequence);
        if(!options.videoDir.empty())std::filesystem::create_directories(options.videoDir);
        content.width=float(width);content.height=float(height);content.fbWidth=width;content.fbHeight=height;
    }
    static float3 v3(const Json& j) { if(!j.isArray()||j.size()!=3)throw std::runtime_error("expected xyz vector");return {float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())}; }
    static bool secondaryUv(const Json& j) {
        if(j.isObject())for(const auto& [key,value]:j.members()) {
            if(key=="texCoord"&&value.integer()!=0)return true;
            if(secondaryUv(value))return true;
        }
        if(j.isArray())for(const auto& value:j.items())if(secondaryUv(value))return true;
        return false;
    }
    // ---- Startup in steps (renderbench --walk shows the engine loading screen meanwhile) ----
    // The work of init() is split into kInitSteps steps. A step returns false while it is not finished (work
    // on a worker thread, models or textures one slice per frame) and is called again next frame, so the window
    // keeps presenting; splash::Boot (BenchSplash.h) draws the AIVERSE screen around them and fills the bar
    // from initWeight / initStepProgress. Without the screen (stills, tours, sequences, video, benchmarks)
    // init() runs the same steps back to back, as before; only the warm-up step is skipped there.
    struct InitState {
        Json warn=Json::array(),notes=Json::array(),resident;
        bool unusedSecondaryUv=false,bakePointShadows=false,collectShadows=false,started=false;
        Clock::time_point start;
        size_t nextAsset=0,primaryLightCount=0;
        std::vector<StaticPointShadow> pointShadows;
        StaticDiffuseField diffuseField;
        std::atomic<size_t> baked{0};size_t bakeTotal=1;
        render::ModelUploadSlices slices;bool uploaded=false;
        int warmPhase=0,warmFrames=0,quietFrames=0,shadersLeft=0,shadersDone=0,shadersSeen=-1;bool variantsSet=false;Clock::time_point warmStart;
        size_t warmPendingLast=~size_t(0);Clock::time_point warmProgressAt;   // stuck-job detection (no progress)
        gfx::Device::PipelineBuildStats warmStats{};
        double stepMs[16]{};int stepFrames[16]{};
        double stepBegin[16]{},stepEnd[16]{};   // wall clock, seconds since process start
        // Worker jobs last: destroyed (joined) first, while the state they write is still alive.
        std::future<std::pair<std::unique_ptr<Model>,std::vector<std::string>>> modelJob;
        std::future<std::pair<gfx::VirtualTextureArchiveVersion,std::string>> vtJob;   // "virtualTextures" archive (find or pack)
        std::future<void> bakeJob;
        std::future<StaticLightGrid> gridJob;
    };
    std::unique_ptr<InitState> initState;
    bool streamDuringStartup=false;
    bool splashShowing=false;  // the loading screen or its fade covers the frame (BenchSplash.h)
    bool splashWarmUp=false;   // the warm-up step runs (the loading screen hides it); off: frame 0 settles as before
    int interactiveDraws=0,exitAfterLoadFrames=0,walkCaptureFrames=0;
    double firstInteractiveSeconds=-1;   // process start .. first walking frame drawn (startup metric)
    bool prewarming=false;     // draw() behind the loading screen: no walking, kept out of the stall histogram
    static constexpr int kInitSteps=8;
    // Share of each step in the bar: about its wall time on the museum (Mac, first launch, splash-1 run).
    static float initWeight(int i) { static const float w[kInitSteps]={2,2,6,1,1,1,2,12};return i>=0&&i<kInitSteps?w[i]:1.f; }
    std::string initLabel(int i) const {
        static const char* names[kInitSteps]={"Загрузка сцены · Scene","Экспонаты · Exhibits","Тени · Shadows","Свет · Lighting",
            "Сетка света · Light grid","Залы и коллизии · Halls","Текстуры · Textures","Шейдеры · Shaders"};
        if(i==kInitSteps-1&&initState){
            const auto& st=*initState;
            if(st.warmPhase==0)return streaming.residentShare()<1.f||st.shadersDone+st.shadersLeft==0?"Стриминг залов · Streaming the halls":
                "Шейдеры залов · Hall shaders  "+std::to_string(st.shadersDone)+" / "+std::to_string(st.shadersDone+st.shadersLeft);
            if(st.warmPhase==1)return "Персонажи · Characters";
            if(st.warmPhase==2)return st.shadersDone+st.shadersLeft>0?"Шейдеры · Shaders  "+std::to_string(st.shadersDone)+" / "+std::to_string(st.shadersDone+st.shadersLeft):"Шейдеры · Shaders";
            return "Прогрев кадра · First frames";
        }
        if(i>=kInitSteps)return "Готово · Ready";
        return names[std::clamp(i,0,kInitSteps-1)];
    }
    // Finished share of a step that is still running (real counters: baked lights, models, uploaded bytes, cells).
    float initStepProgress(int i) const {
        if(!initState)return 0;
        const auto& st=*initState;
        switch(i){
        case 1:{const size_t n=st.resident["models"].size();return n?float(st.nextAsset)/float(n):0.f;}
        case 2:return float(st.baked.load())/float(std::max<size_t>(1,st.bakeTotal));
        case 6:{if(!model||st.uploaded)return st.uploaded?1.f:0.f;uint64_t total=0;for(const auto& img:model->images)total+=render::ModelUploadSlices::imageBytes(img);
                return total?std::min(.95f,float(double(st.slices.uploadedBytes)/double(total))):0.f;}
        case 7:{if(st.warmPhase==0)return .05f*streaming.residentShare()+.2f*std::max(streaming.settledShare(),
                    st.shadersDone+st.shadersLeft>0?float(st.shadersDone)/float(st.shadersDone+st.shadersLeft):0.f);
                if(st.warmPhase==1)return .25f+.45f*vivid.readiness();
                if(st.warmPhase==2)return .7f+.2f*(st.shadersDone+st.shadersLeft>0?float(st.shadersDone)/float(st.shadersDone+st.shadersLeft):0.f);
                return .9f+.1f*std::min(1.f,float(st.warmFrames)/12.f);}
        default:return 0;
        }
    }
    void init(gfx::Device& d) {
        for(int i=0;i<kInitSteps;++i)while(!initStep(d,i))std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    static std::filesystem::path cacheDirectory(const std::string& root) {
#ifdef AIVERSE_MUSEUM_IOS
        return std::filesystem::temp_directory_path()/"museum-cache";
#else
        return std::filesystem::path(root)/".cache";
#endif
    }
    static bool readSceneFile(const std::string& root,const std::string& path,std::string& out) {   // worker-safe (no platform state)
        auto read=[&out](const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);if(!f)return false;
            out.assign(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());return true;};
        const std::filesystem::path p(path);
        if(!p.is_absolute()&&read(std::filesystem::path(root)/p))return true;
        return read(p);
    }
    bool initStep(gfx::Device& d,int i) {
        if(done)return true;   // an earlier step failed: the rest is skipped, the host quits
        if(!initState){
            initState=std::make_unique<InitState>();
            if(options.walk) {   // high-DPI window: render every physical pixel instead of an upscaled image
                width=std::max(64,platform::framebufferWidth());height=std::max(64,platform::framebufferHeight());
                content.width=platform::windowWidth();content.height=platform::windowHeight();
                content.touch=platform::isTouchDevice();content.safe=platform::safeAreaInsets();
                content.fbWidth=width;content.fbHeight=height;content.scale=content.width>0?float(width)/content.width:1.f;
            }
            if(!options.captureSequence.empty()||!options.videoDir.empty()||!options.captureEach.empty())d.setScreenReadable(true);
            if(!options.captureEach.empty())std::filesystem::create_directories(options.captureEach);
        }
        const auto t0=Clock::now();
        if(!initState->stepFrames[i])initState->stepBegin[i]=secondsSinceProcessStart();
        bool finished=true;
        const bool hosted=i<kInitSteps-1;   // the warm-up step draws frames: no hosted view around it
        if(hosted)platform::setHostedView(&content);
        try {
            switch(i){
            case 0:finished=initScene(d);break;
            case 1:finished=initExhibits(d);break;
            case 2:finished=initShadows();break;
            case 3:initLighting(d);break;
            case 4:finished=initLightGrid();break;
            case 5:initHalls(d);break;
            case 6:finished=initUpload(d);break;
            default:finished=warmUp(d);break;
            }
        } catch(const std::exception& e) {fail(e.what());}
        if(hosted)platform::setHostedView(nullptr);
        auto& st=*initState;
        st.stepMs[i]+=ms(t0,Clock::now());++st.stepFrames[i];
        if(finished||done){
            st.stepEnd[i]=secondsSinceProcessStart();
            std::fprintf(stderr,"[init] step %d %s: %.1f ms owner time in %d frame%s, wall %.2f s (+%.2f .. +%.2f s since process start)\n",i,initLabel(i).c_str(),st.stepMs[i],st.stepFrames[i],st.stepFrames[i]==1?"":"s",
                         st.stepEnd[i]-st.stepBegin[i],st.stepBegin[i],st.stepEnd[i]);
            if(i==kInitSteps-1||done){
                Json steps=Json::array();
                for(int k=0;k<kInitSteps;++k){Json s=Json::object();s.set("label",Json::string(initLabel(k)));s.set("ownerMs",Json::number(st.stepMs[k],3));s.set("frames",Json::number(int64_t(st.stepFrames[k])));
                    s.set("wallSeconds",Json::number(st.stepEnd[k]-st.stepBegin[k],3));s.set("beginSeconds",Json::number(st.stepBegin[k],3));s.set("endSeconds",Json::number(st.stepEnd[k],3));steps.push(s);}
                report.set("initSteps",steps);
                if(!done)initState.reset();
                lastProgress=Clock::now();
            }
        }
        return finished||done;
    }
    // Step 0: cameras, renderer, PRISMA; the main model is read and decoded on a worker.
    bool initScene(gfx::Device& d) {
        auto& st=*initState;
        if(!st.started) {
            st.started=true;
            configureTextureBudget();   // before any model loads (main, additions, streamed)
            for(size_t i=0;i<config["cameras"].size();++i) {
                if(!options.macroReview&&options.camera>=0&&int(i)!=options.camera)continue;
                auto& j=config["cameras"][i];Camera c;c.target=v3(j["target"]);auto delta=v3(j["eye"])-c.target;
                c.distance=length(delta);if(c.distance<0.001f)throw std::runtime_error("degenerate camera");
                c.pitch=std::asin(delta.y/c.distance);c.yaw=std::atan2(delta.x,delta.z);
                c.fovY=float(j["fovYDegrees"].toDouble(config["fovYDegrees"].toDouble(60)))*3.14159265f/180;
                c.zNear=float(j["near"].toDouble(config["near"].toDouble(.1)));c.zFar=float(j["far"].toDouble(config["far"].toDouble(200)));
                if(!std::isfinite(c.zNear)||!std::isfinite(c.zFar)||c.zNear<=0||c.zFar<=c.zNear)
                    throw std::runtime_error("invalid camera clip range");
                if(options.macroReview)reviewCameras.push_back(c);
                if(options.camera>=0&&int(i)!=options.camera)continue;
                cameras.push_back(c);cameraNames.push_back(j.getStr("name"));
                cameraTimeOfDay.push_back(j.getStr("timeOfDay"));   // optional walk.timeOfDay preset for this view
            }
            if(cameras.empty())throw std::runtime_error("no selected cameras");
            if(options.macroReview){reviewIndex=size_t(options.camera);reviewFly.reset(reviewCameras.at(reviewIndex));
                reviewCamera=reviewFly.camera();report.set("macroReview",Json::fromBool(true));}
            if(!renderer.init(d)||!post.init(d)||(options.profile=="full"&&!screen.init(d,post)))throw std::runtime_error(d.lastError());
            post.setImageLoader([](const std::string& path,int& w,int& h,std::vector<uint8_t>& rgba){ // postfx LUT images
                std::string bytes;Image image;if(!platform::readContentFile(path,bytes)||!decodeImage(bytes,image))return false;
                w=image.width;h=image.height;rgba=std::move(image.rgba);return true;});
            const auto path=config.getStr("model");
            if(std::filesystem::path(path).extension()==".gltf") {
                std::string text;
                if(platform::readContentFile(path,text))st.unusedSecondaryUv=!secondaryUv(Json::parse(text)["materials"]);
            }
            report.set("unusedSecondaryUvVerified",Json::fromBool(st.unusedSecondaryUv));
            st.start=Clock::now();
            // Scene "virtualTextures": base colours of the named materials stream as virtual texture pages
            // (engine ModelVirtualTextureStreaming); the page archive is packed once into <scene>/.cache/vt.
            // AIVERSE_VT=0 keeps them as ordinary textures (before/after captures).
            if(const auto& vtj=config["virtualTextures"];vtj.isObject()&&options.profile!="low"&&!(std::getenv("AIVERSE_VT")&&std::string(std::getenv("AIVERSE_VT"))=="0")) {
                std::vector<render::ModelVirtualTextureSource> sources;
                for(const auto& m:vtj["materials"].items())sources.push_back({m.getStr("material"),m.getStr("image")});
                vtSettings.pageSize=int(vtj["pageSize"].toDouble(vtSettings.pageSize));
                vtSettings.gutter=int(vtj["gutter"].toDouble(vtSettings.gutter));
                vtSettings.physicalPages=int(vtj["physicalPages"].toDouble(vtSettings.physicalPages));
                vtSettings.fallbackMaxDimension=int(vtj["fallbackMaxDimension"].toDouble(vtSettings.fallbackMaxDimension));
                for(const auto& src:sources)vtMaterials.push_back(src.material);
                st.vtJob=std::async(std::launch::async,[sources,root=content.contentRoot,set=vtSettings]{
                    gfx::VirtualTextureArchiveVersion v;std::string error;
                    const auto t0=Clock::now();
                    render::prepareModelVirtualTextureArchive(cacheDirectory(root)/"vt",sources,
                        [root](const std::string& p,std::string& out){return readSceneFile(root,p,out);},set,v,error);
                    std::fprintf(stderr,"[vt] archive %s: %s (%.0f ms)\n",v.valid()?v.directory.filename().string().c_str():"-",
                                 v.valid()?"ready":error.c_str(),ms(t0,Clock::now()));
                    return std::make_pair(v,error);});
            }
            st.modelJob=std::async(std::launch::async,[path,root=content.contentRoot]{
                std::vector<std::string> warnings;
                auto m=loadModel(path,[root](const std::string& p,std::string& out){return readSceneFile(root,p,out);},&warnings);
                return std::make_pair(std::move(m),std::move(warnings));});
            return false;
        }
        if(st.modelJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
        if(st.vtJob.valid()) {
            if(st.vtJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
            vtArchive=st.vtJob.get().first;
            if(vtArchive.valid())   // streamed hall models: small fallbacks on their prepare worker
                *streaming.beforeUpload=[a=vtArchive,mats=vtMaterials,dim=vtSettings.fallbackMaxDimension](Model& m){
                    render::ModelVirtualTextureStreaming::applyFallbacks(m,a,mats,dim);};
        }
        auto loaded=st.modelJob.get();model=std::move(loaded.first);
        if(!model)throw std::runtime_error("cannot load "+config.getStr("model"));
        if(vtArchive.valid())render::ModelVirtualTextureStreaming::applyFallbacks(*model,vtArchive,vtMaterials,vtSettings.fallbackMaxDimension);
        logTextureBudget(config.getStr("model"),textureLedger->apply(*model,config.getStr("model")));   // first in the shared budget
        for(auto& w:loaded.second) {
            // Explicit benchmark cameras/lighting replace these imported nodes; keep the audit trail.
            const bool replaced=w.ends_with("cameras are ignored")||w.ends_with("cameras and lights are ignored")||w.ends_with("extension KHR_lights_punctual is ignored")||(st.unusedSecondaryUv&&w.ends_with("TEXCOORD_1 is ignored"));
            (replaced?st.notes:st.warn).push(Json::string(w));std::fprintf(stderr,"asset %s: %s\n",replaced?"note":"warning",w.c_str());
        }
        const float normalScale=float(config["mainNormalScale"].toDouble(1));
        if(!std::isfinite(normalScale)||normalScale<0||normalScale>2)throw std::runtime_error("mainNormalScale must be in 0..2");
        for(auto& material:model->materials)material.normalScale*=normalScale;
        // Opt-in MACRO scene comparison. Absent key preserves existing
        // renderbench behavior; off strips the imported profile, not the
        // canonical PBR textures or source mesh.
        if(config.has("macroMode")){
            const auto macroMode=config.getStr("macroMode");
            if(macroMode!="auto"&&macroMode!="off")
                throw std::runtime_error("macroMode requires auto|off");
            const auto authored=std::count_if(model->materials.begin(),model->materials.end(),
                [](const Material& m){return m.macro.mode!=macro::MaterialMode::Off;});
            if(!authored)throw std::runtime_error("macroMode requested but no valid authored MACRO material");
            if(config.has("reviewGround")&&(options.macroReview||config.has("macroShadowRadius"))){
                const auto& ground=config["reviewGround"];
                std::vector<std::string> materials;
                for(const auto& item:ground["materials"].items()){
                    if(!item.isString()||item.str().empty())
                        throw std::runtime_error("invalid review ground material");
                    materials.push_back(item.str());
                }
                const double clearance=ground["clearanceMetres"].toDouble(-1);
                if(materials.empty()||!std::isfinite(clearance)||clearance<0||clearance>1)
                    throw std::runtime_error("invalid review ground settings");
                StaticShadowGeometry mesh;
                appendReviewGroundGeometry(mesh,*model,materials,float(clearance));
                report.set("reviewGroundTriangles",Json::number(int64_t(mesh.triangles.size())));
                reviewFly.setTerrain(std::move(mesh),float(clearance));
                if(options.macroReview)reviewCamera=reviewFly.camera();
            }
            if(config.has("macroShadowSurfaces")){
                std::vector<std::string> surfaces;
                for(const auto& item:config["macroShadowSurfaces"].items()){
                    if(!item.isString()||item.str().empty())throw std::runtime_error("invalid macro shadow surface");
                    surfaces.push_back(item.str());
                }
                if(!surfaces.empty()){
                    appendCollisionGeometry(reviewShadowSurfaces,*model,mat4{},surfaces);
                    if(reviewShadowSurfaces.triangles.empty())throw std::runtime_error("missing macro shadow geometry");
                    reviewShadowSurfaces.build();
                }
            }
            if(options.macroReview){
                macroHud.setMaterialGroups(*model, config["reviewGrainGroups"]);
                if(!macroHud.groups.empty())renderer.inspectMacroMaterials(*model);
                if(!macroHud.snapshot(*model))
                    std::fprintf(stderr,"[macro-hud] %s\n",macroHud.reason.c_str());
#ifdef AIVERSE_BENCH_ENGINE_ASSETS
                const char* hudFont=AIVERSE_BENCH_ENGINE_ASSETS "/fonts/ui.ttf";
#else
                const char* hudFont="engine/fonts/ui.ttf";
#endif
                macroHud.init(d,hudFont);
            }
            report.set("macroAuthoredMaterials",Json::number(int64_t(authored)));
            report.set("macroMode",Json::string(macroMode));
            // beginScene resets auto admission; apply it per frame below.
            if(macroMode=="off")for(auto& material:model->materials){
                // The particle field uses the authored chart even in the
                // base PBR comparison. Keep the two endpoint masks registered.
                const auto tileU=material.macro.tileMetresU,tileV=material.macro.tileMetresV;
                material.macro=macro::MaterialProfile{};
                material.macro.tileMetresU=tileU;material.macro.tileMetresV=tileV;
                material.macroDerivedHeightTex=-1;
            }
            report.set("macroThinMaterials",Json::number(int64_t(std::count_if(
                model->materials.begin(),model->materials.end(),[](const Material& m){
                    return m.subsurface.mode==SubsurfaceMode::Thin&&m.subsurface.thinTransmission>0.f;
                }))));
        }
        additions.applyGraphs(*model,config["materialGraphs"]);
        st.bakePointShadows=(config.getBool("staticPointShadows",false)||config.has("probeGI"))&&options.profile!="low";
        if(options.profile!="low"&&(!options.readLightCache.empty()||!options.writeLightCache.empty())&&!config.getBool("staticPointLightGrid",false))throw std::runtime_error("light cache requires staticPointLightGrid");
        if(config.has("dynamicGI") && (config.has("probeGI")||config.has("staticPointBounce")))
            throw std::runtime_error("dynamicGI cannot duplicate baked probeGI/staticPointBounce sources");
        autoLightCache();   // the baked light grid of an unchanged scene comes from disk (no point-shadow bake)
        st.collectShadows=st.bakePointShadows&&options.readLightCache.empty();
        if(config.has("sunStudy")&&!st.collectShadows)throw std::runtime_error("sunStudy requires an uncached probe/shadow bake and a non-low profile");
        if(st.collectShadows || config.has("dynamicGI") || config.has("luma"))appendShadowGeometry(additions.shadowGeometry,*model);
        if(config.has("modelWindRig")){
            modelWindRig.load(*model,config["modelWindRig"]);
            report.set("windRigNodes",Json::number(int64_t(modelWindRig.nodes)));
            report.set("windRigMaterials",Json::number(int64_t(modelWindRig.materials)));
        }
        stalls.configure(options.walk);gpuPasses.configure();
        streaming.stalls=&stalls;
#ifdef AIVERSE_BENCH_VIVID
        vivid.stalls=&stalls;vivid.renderer=&renderer;
#endif
        streaming.configure(config,content.contentRoot);   // claims streamed models before the eager load
#ifdef AIVERSE_BENCH_TERRA
        if(options.profile!="low")terra.configure(config,[root=content.contentRoot](const std::string& p,std::string& out){return readSceneFile(root,p,out);});
        // Enclosed rooms (recipe interiorVolumes, deep inside: sky visibility below 0.1) hide the landscape too.
        terra.hiddenExtra=[this](render::float3 e){return renderer.lights.interiorVolumes().size()&&
            interior_volume::skyVisibility(renderer.lights.interiorVolumes(),e,{0,1,0})<0.9f;};   // any enclosed room
#endif
#ifdef AIVERSE_BENCH_VIVID
        vivid.uploadBudgetBytes=streaming.uploadBudgetBytes;
#endif
        st.resident=streaming.residentConfig(config);
        return true;
    }
    // Automatic light cache (walk / stills without --read/--write-light-cache; AIVERSE_LIGHT_CACHE=off disables):
    // <scene>/.cache/lightgrid-<key>.avgic, key = the light recipe (lightCacheKey) + name, size and whole-content
    // hash of every scene geometry file (top level and terra/, GeometryInputs.h), so a regenerated museum
    // bakes again while a copied or packaged scene (museum_package.py keeps scene/.cache) reads it. Present: read
    // (the static point-shadow / bounce bake is skipped); absent: baked as before and written atomically.
    void autoLightCache() {
        if(!options.readLightCache.empty()||!options.writeLightCache.empty()||options.profile=="low")return;
        if(!config.getBool("staticPointLightGrid",false)||config.has("sunStudy"))return;
        if(const char* e=std::getenv("AIVERSE_LIGHT_CACHE");e&&std::string(e)=="off")return;
        namespace fs=std::filesystem;
        Hasher h;h.str(std::to_string(lightCacheKey(config)));
        // Whole-content hashes (GeometryInputs.h): a same-size vertex reorder changes the key; unchanged files are
        // not read again (memo by name, size and mtime in <cache>/geometry-inputs.json).
        const auto inputs=scanGeometryInputs(content.contentRoot,cacheDirectory(content.contentRoot)/"geometry-inputs.json");
        for(const auto& in:inputs){char row[64];std::snprintf(row,sizeof row,":%llu:%016llx",(unsigned long long)in.size,(unsigned long long)in.hash);h.str(in.name+row);}
        char name[64];std::snprintf(name,sizeof name,"lightgrid-%016llx.avgic",(unsigned long long)h.value());
        const fs::path dir=cacheDirectory(content.contentRoot);
        std::error_code ec;fs::create_directories(dir,ec);
        // A cache this build cannot read (older layout, damaged file) is baked again, never fatal.
        if(fs::exists(dir/name,ec)) {
            std::string bytes;{std::ifstream f(dir/name,std::ios::binary);bytes.assign(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());}
            try{(void)decodeLightGrid(bytes,lightCacheKey(config));}
            catch(const std::exception& e){std::fprintf(stderr,"light cache: %s unreadable (%s), baking it again\n",name,e.what());fs::remove(dir/name,ec);ec.clear();}
        }
        if(fs::exists(dir/name,ec)){options.readLightCache=(dir/name).string();std::fprintf(stderr,"light cache: %s (bake skipped)\n",name);}
        else if(!ec){options.writeLightCache=(dir/name).string();std::fprintf(stderr,"light cache: %s missing, baking and writing it\n",name);
            lightCacheInputs=geometryInputsJson(inputs);
            // Why it missed: compare with the inputs of the newest earlier cache (stale baked data is never reused).
            fs::path newest;fs::file_time_type newestTime{};
            for(const auto& e:fs::directory_iterator(dir,ec)){const auto f=e.path().filename().string();
                if(f.rfind("lightgrid-",0)==0&&f.size()>12&&f.substr(f.size()-12)==".inputs.json"){const auto tm=e.last_write_time(ec);if(newest.empty()||tm>newestTime){newest=e.path();newestTime=tm;}}}
            if(!newest.empty()){
                std::ifstream f(newest);const std::string text((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
                Json baked=Json::object();try{baked=Json::parse(text);}catch(...){}
                const auto changed=changedGeometryInputs(baked,inputs);Json list=Json::array();
                for(const auto& line:changed){std::fprintf(stderr,"light cache: stale geometry %s\n",line.c_str());list.push(Json::string(line));}
                if(changed.empty())std::fprintf(stderr,"light cache: geometry unchanged since %s; the light recipe changed\n",newest.filename().string().c_str());
                else std::fprintf(stderr,"light cache: baked light for the old geometry is not reused (rebaking now; AIVERSE_LIGHT_CACHE=off skips the cache, or delete the scene's .cache directory to drop old bakes)\n");
                report.set("lightCacheChangedInputs",list);
            }
        }
        report.set("lightCacheAuto",Json::string(name));
    }
    // Step 1: the resident scene models ("models"), one per call, then the VIVID recipe and the light counts.
    bool initExhibits(gfx::Device& d) {
        auto& st=*initState;
        const bool bakeInputs=st.collectShadows || config.has("dynamicGI") || config.has("luma");
        const size_t count=st.resident["models"].size();
        if(st.nextAsset<count||count==0) {
            additions.collectCollision=options.walk;
            additions.load(d,st.resident,st.warn,st.notes,bakeInputs,st.nextAsset,1);
            ++st.nextAsset;
            if(st.nextAsset<count)return false;
        }
        streamedStatic.load(config,streaming,bakeInputs,options.walk);
        streamedStatic.appendCasters(additions.shadowGeometry);   // streamed exhibits shadow / occlude like resident ones
        vivid.load(d,config,streaming.enabled&&streaming.cells.find(config["vivid"].getStr("cell"))!=nullptr,content.contentRoot);   // follows its streaming cell when streaming is on
        st.primaryLightCount=additions.lights.size();
        recipeLightBase=st.primaryLightCount-std::min(st.primaryLightCount,config["pointLights"].size());
        if(config.has("staticPointBounce")&&!st.bakePointShadows&&options.profile!="low")throw std::runtime_error("staticPointBounce requires static point shadows");
        return true;
    }
    // Step 2: static point shadows, bounce and probe GI, baked on a worker (CPU only: shadow geometry, lights).
    bool initShadows() {
        auto& st=*initState;
        if(!st.collectShadows)return true;
        if(!st.bakeJob.valid()) {
            if(!config.getBool("staticPointLightGrid",false)||additions.lights.size()>32)throw std::runtime_error("static point shadows require a grid and at most 32 lights");
            const double requested=config["pointShadowResolution"].toDouble(128);
            if(!std::isfinite(requested)||requested<16||requested>256||std::floor(requested)!=requested)throw std::runtime_error("pointShadowResolution must be an integer in 16..256");
            const int resolution=int(requested);
            // "smooth" (default): 6x6 B-spline PCF with PCSS widening; "fast": at most the 4x4 tent PCF.
            const std::string filter=config.getStr("pointShadowFilter","smooth");
            if(filter!="smooth"&&filter!="fast")throw std::runtime_error("pointShadowFilter must be \"smooth\" or \"fast\"");
            std::vector<int> resolutions(additions.lights.size(),resolution);size_t shadowTexels=0;
            for(size_t i=0;i<resolutions.size();++i){if(i<additions.shadowResolutions.size()&&additions.shadowResolutions[i]>0)resolutions[i]=additions.shadowResolutions[i];
                shadowTexels+=size_t(6*resolutions[i]*resolutions[i]+1);}
            if(shadowTexels>4194304)throw std::runtime_error("point shadow maps exceed atlas budget: "+std::to_string(shadowTexels)+" > 4194304 texels");
            std::fprintf(stderr,"Baking static point shadows: %zu triangles, %zu lights, %d pixels per face (default), %zu texels\n",additions.shadowGeometry.triangles.size(),additions.lights.size(),resolution,shadowTexels);
            st.bakeTotal=additions.lights.size()+1+(config.has("staticPointBounce")?2:0)+(config.has("probeGI")?2:0);
            // The owner thread only draws the loading screen meanwhile: nothing else touches these.
            const bool fastFilter=filter=="fast";
            st.bakeJob=std::async(std::launch::async,[this,resolutions,shadowTexels,fastFilter]{
                auto& s=*initState;
                const auto shadowStart=Clock::now();
                additions.shadowGeometry.build();++s.baked;
                if(config.has("sunStudy"))report.set("sunStudy",studySun(additions.shadowGeometry,cameras.front(),float(width)/height,config["sunStudy"]));
                for(size_t i=0;i<additions.lights.size();++i){s.pointShadows.push_back(additions.shadowGeometry.bake(additions.lights[i].pos,additions.lights[i].radius,resolutions[i]));s.pointShadows.back().fastFilter=fastFilter;++s.baked;}
                report.set("staticPointShadowTexels",Json::number(int64_t(shadowTexels)));
                report.set("staticPointShadowBakeMs",Json::number(ms(shadowStart,Clock::now())));
                if(config.has("staticPointBounce")){
                    const auto& settings=config["staticPointBounce"];
                    const double samples=settings["samples"].toDouble(16);
                    if(!std::isfinite(samples)||samples<4||samples>32||samples!=std::floor(samples))throw std::runtime_error("bounce samples must be an integer in 4..32");
                    const auto bounceStart=Clock::now();
                    auto bounce=bakePointBounce(additions.shadowGeometry,additions.lights,int(samples),float(settings["radius"].toDouble(5)),float(settings["strength"].toDouble(1)));++s.baked;
                    s.diffuseField=bakeDiffuseField(additions.shadowGeometry,additions.lights,bounce,float(settings["spacing"].toDouble(2)));++s.baked;
                    report.set("staticDiffuseProbes",Json::number(int64_t(s.diffuseField.probes.size())));
                    report.set("staticBounceSources",Json::number(int64_t(bounce.size())));
                    report.set("staticBounceBakeMs",Json::number(ms(bounceStart,Clock::now())));
                    std::fprintf(stderr,"Static bounce: %zu surface emitters\n",bounce.size());
                }
                if(config.has("probeGI")){
                    const auto& gi=config["probeGI"];const auto bakeStart=Clock::now();
                    if(s.diffuseField.probes.empty())s.diffuseField=makeDiffuseVolume(additions.shadowGeometry,model->boundsMin,model->boundsMax,float(gi["spacing"].toDouble(3)));
                    ++s.baked;
                    double samples=gi["samples"].toDouble(32);
                    if(samples!=std::floor(samples)||samples<16||samples>128)throw std::runtime_error("probeGI samples must be 16..128");
                    double bounces=gi["bounces"].toDouble(1);
                    if(bounces!=std::floor(bounces)||bounces<1||bounces>4)throw std::runtime_error("probeGI bounces must be 1..4");
                    const auto skyBounce=gi.getStr("skyBounce","bake");
                    if(skyBounce!="bake"&&skyBounce!="runtime")throw std::runtime_error("probeGI skyBounce must be bake or runtime");
                    bakeProbeEnvironment(additions.shadowGeometry,s.diffuseField,v3(config["sunDirection"]),int(samples),float(gi["distance"].toDouble(50)),int(bounces),skyBounce=="runtime");
                    ++s.baked;
                    report.set("environmentProbeBakeMs",Json::number(ms(bakeStart,Clock::now())));
                    report.set("staticDiffuseProbes",Json::number(int64_t(s.diffuseField.probes.size())));
                }
                report.set("staticPointShadowMaps",Json::number(int64_t(s.pointShadows.size())));
            });
            return false;
        }
        if(st.bakeJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
        st.bakeJob.get();   // rethrows a bake error
        return true;
    }
    // Step 3: animated lighting geometry, moving lights, Luma and dynamic GI (GPU resources).
    void initLighting(gfx::Device& d) {
        // Without the point-shadow bake (light cache hit, no static shadows) the occlusion BVH was never built:
        // dynamic GI / Luma trace it, so build it here (the bake job builds it otherwise).
        if(!initState->collectShadows&&(config.has("dynamicGI")||config.has("luma")))additions.shadowGeometry.build();
        if(config.has("dynamicGI") || config.has("luma"))animatedGeometry.initialize(additions.shadowGeometry,additions);
        forwardMovingPointLights=config.getBool("forwardMovingPointLights",false);
        if(forwardMovingPointLights && (config.has("luma") || config.getBool("staticPointLightGrid",false)))
            throw std::runtime_error("forwardMovingPointLights requires the forward lighting path");
        if(config.has("enclosedLightCells")){
            const auto& bounds=config["enclosedLightCells"];
            enclosedCellCeiling=float(bounds["ceiling"].toDouble());
            enclosedCellFade=float(bounds["fade"].toDouble());
            if(!std::isfinite(enclosedCellCeiling)||!std::isfinite(enclosedCellFade)||enclosedCellFade<=0)
                throw std::runtime_error("enclosedLightCells requires a finite ceiling and positive fade");
        }
        movingLights.clear();
        if(config["movingLights"].isArray()){
            std::set<uint32_t> spaces;
            for(const auto& block:config["movingLights"].items()){
                movingLights.push_back(LumaLightChoreography::parse(block));
                if(!spaces.insert(movingLights.back().sourceNamespace).second)throw std::runtime_error("movingLights: every block needs its own namespace");
            }
        } else movingLights.push_back(LumaLightChoreography::parse(config["movingLights"]));
#ifdef AIVERSE_BENCH_VIVID
        if(config["vivid"].has("studioLighting")){
            vividStudio=vivid::HumanStudioLighting::fromJson(config["vivid"]["studioLighting"]);
            vividStudioSwitch=config["vivid"].getStr("studioLightingSwitch");
            for(const auto& m:movingLights)if(m.count()&&m.sourceNamespace==kVividStudioNamespace)throw std::runtime_error("movingLights namespace is reserved for vivid.studioLighting");
        }
#endif
        // Forward point lights are opt-in. The noLuma diagnostic keeps the default glow-only fallback.
        if(config.has("luma")) {
            // compose "staticGrid": the baked grid keeps the scene lights, Luma
            // shades only its dynamic sources (disjoint sets, see LumaHost.h).
            const bool composeGrid=config["luma"].getStr("compose","exclusive")=="staticGrid";
            if(!composeGrid&&(config.getBool("staticPointLightGrid",false)||config.has("staticPointBounce")||config.has("probeGI")))
                throw std::runtime_error("luma cannot duplicate baked/static direct ownership");
            luma.initialize(d,config["luma"],options.profile=="full"?static_cast<PostProcess&>(screen):static_cast<PostProcess&>(post),
                renderer.lights,additions.shadowGeometry,additions.lights,options.profile!="low");
            report.set("lumaBackend",Json::string(luma.enabled?"gpu":"legacy"));
            report.set("lumaFallback",Json::string(luma.fallback));
            report.set("lumaSources",Json::number(int64_t(luma.composeWithStaticGrid?movingLightTotal():additions.lights.size())));
            report.set("lumaCompose",Json::string(luma.composeWithStaticGrid?"staticGrid":"exclusive"));
            report.set("lumaShadowTriangles",Json::number(int64_t(luma.geometry.triangles.size())));
            report.set("movingLights",Json::number(int64_t(movingLightTotal())));
        }
        if(config.has("dynamicGI")) {
            dynamicGi.initialize(d,config["dynamicGI"],std::move(additions.shadowGeometry),additions.lights);
            report.set("dynamicGiBackend",Json::string(dynamicGi.useGpu?"gpu":"cpu"));
            report.set("dynamicGiFallback",Json::string(dynamicGi.fallback));
            report.set("dynamicGiTriangles",Json::number(int64_t(dynamicGi.scene->triangleCount())));
        }
        additions.shadowGeometry=StaticShadowGeometry{};
    }
    // Step 4: the static light grid, read from the cache or built on a worker; uploaded on the owner thread.
    bool initLightGrid() {
        auto& st=*initState;
        if(!config.getBool("staticPointLightGrid",false)||options.profile=="low")return true;
        if(!st.gridJob.valid()) {
            std::string cached;
            if(!options.readLightCache.empty()&&!platform::readContentFile(options.readLightCache,cached))throw std::runtime_error("cannot read light cache");
            st.gridJob=std::async(std::launch::async,[this,cached=std::move(cached)]{
                auto& s=*initState;
                const uint64_t lightKey=lightCacheKey(config);
                StaticLightGrid grid;
                if(!options.readLightCache.empty()){grid=decodeLightGrid(cached,lightKey);report.set("lightCacheLoaded",Json::fromBool(true));}
                else grid.build(additions.lights,float(config["staticLightCellSize"].toDouble(2)),s.pointShadows.empty()?nullptr:&s.pointShadows,s.diffuseField.probes.empty()?nullptr:&s.diffuseField);
                report.set("lightAtlasBytes",Json::number(int64_t(grid.texels.size()*sizeof(float4))));
                if(!options.writeLightCache.empty()){
                    if(std::filesystem::exists(options.writeLightCache))throw std::runtime_error("light cache output already exists");
                    auto bytes=encodeLightGrid(grid,lightKey);const std::string tmp=options.writeLightCache+".tmp";   // atomic: never a partial cache
                    {std::ofstream file(tmp,std::ios::binary);file.write(bytes.data(),std::streamsize(bytes.size()));if(!file)throw std::runtime_error("cannot write light cache");}
                    std::error_code ec;std::filesystem::rename(tmp,options.writeLightCache,ec);if(ec)throw std::runtime_error("cannot write light cache: "+ec.message());
                    std::fprintf(stderr,"light cache written: %s\n",options.writeLightCache.c_str());
                    if(lightCacheInputs.isObject()){std::ofstream inputsFile(options.writeLightCache+".inputs.json");inputsFile<<lightCacheInputs.dump()<<"\n";}   // what this bake was made from
                }
                if(config["probeGI"].getStr("quality","high")=="mobile"){
                    const auto& gi=config["probeGI"];grid.combineEnvironment(SceneAssets::vector3(gi["sun"],{}),SceneAssets::vector3(gi["sky"],{}));
                    report.set("probeEnvironmentPrecombined",Json::fromBool(true));
                }
                return grid;
            });
            return false;
        }
        if(st.gridJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
        StaticLightGrid grid=st.gridJob.get();
        if(!renderer.lights.setStaticLightGrid(grid))throw std::runtime_error("static light grid upload failed");
        if(options.walk)lightGrid=std::move(grid);   // CPU copy: light switches rewrite single records
        return true;
    }
    // Step 5: scene report, walk collision and controls, hall 6 range, static geometryScene, LOD gallery.
    void initHalls(gfx::Device& d) {
        auto& st=*initState;
        report.set("additions",additions.audit);
        report.set("streamedStaticGeometry",streamedStatic.report());
        if(config.has("interiorVolumes")){   // rooms without open sky: occluded hemisphere ambient (InteriorVolumes.h)
            if(!renderer.lights.setInteriorVolumes(interior_volume::parse(config["interiorVolumes"])))throw std::runtime_error("interiorVolumes rejected");
            report.set("interiorVolumes",Json::number(int64_t(renderer.lights.interiorVolumes().size())));
        }
        report.set("sourcePointLights",Json::number(int64_t(st.primaryLightCount)));
        report.set("totalGridLights",Json::number(int64_t(additions.lights.size())));
        report.set("assetWarnings",st.warn);report.set("importNotes",st.notes);
        report.set("vertices",Json::number(int64_t(model->vertices.size())));report.set("indices",Json::number(int64_t(model->indices.size())));
        uint64_t triangles=0;
        for(const auto& node:model->nodes)if(node.mesh>=0)for(const auto& primitive:model->meshes[size_t(node.mesh)].primitives)triangles+=primitive.indexCount/3;
        for(const auto& entry:additions.audit.items())triangles+=uint64_t(entry["triangles"].integer());
        report.set("sceneTriangles",Json::number(int64_t(triangles)));
        report.set("materials",Json::number(int64_t(model->materials.size())));report.set("textures",Json::number(int64_t(model->images.size())));
        auto bounds=[](float3 v){Json j=Json::array();j.push(Json::number(double(v.x)));j.push(Json::number(double(v.y)));j.push(Json::number(double(v.z)));return j;};
        report.set("boundsMin",bounds(model->boundsMin));report.set("boundsMax",bounds(model->boundsMax));
        if(config.has("meshOcclusion")){
            const auto result=SceneAssets::meshOcclusion(*model,config["meshOcclusion"]);
            for(const auto& [key,value]:result.members())report.set(key,value);
        }
        if(options.walk){
            StaticShadowGeometry collision;appendShadowGeometry(collision,*model);
            for(auto* extra:{&streamedStatic.collision,&additions.collisionGeometry})   // streamed / baked exhibits collide
                collision.triangles.insert(collision.triangles.end(),extra->triangles.begin(),extra->triangles.end());
            streamedStatic.collision=StaticShadowGeometry{};additions.collisionGeometry=StaticShadowGeometry{};
            Json walkSettings=config["walk"];
            if(!options.start.empty()){   // --start / ?start=: spawn at a chosen pose (screenshots, regressions)
                if(!walkSettings.isObject())walkSettings=Json::object();
                WalkPoses poses;   // recipe walk.poses: named regression poses, {"name": [x,y,z,yaw,pitch]}
                for(auto [name,value]:config["walk"]["poses"].members()){std::vector<double> nums;for(auto x:value.items())nums.push_back(x.toDouble(NAN));poses.emplace_back(name,nums);}
                const auto v=resolveWalkStart(options.start,poses);
                if(isWalkPoseName(options.start))report.set("walkPose",Json::string(options.start));
                Json p=Json::array();for(size_t i=0;i<3;++i)p.push(Json::number(v[i]));
                walkSettings.set("start",p);
                if(v.size()>3)walkSettings.set("yawDegrees",Json::number(v[3]));
                if(v.size()>4)walkSettings.set("pitchDegrees",Json::number(v[4]));
                std::fprintf(stderr,"[walk] start override %s\n",options.start.c_str());
            }
            walk.initialize(walkSettings,collision,cameras.front().fovY);
            walk.autopilot=std::getenv("AIVERSE_WALK_AUTOPILOT")!=nullptr&&!walk.waypoints.empty();
            walk.stillCamera=options.still||!options.capture.empty();
            if(walk.body.enabled)std::fprintf(stderr,"[walk] bodyCam %s\n",walk.stillCamera?"off (still / capture)":"on");
            walkEye=walk.flyEye;
            streamDuringStartup=config["walk"].getBool("streamDuringStartup",false) && !std::getenv("AIVERSE_METAL_SOURCE_CAPTURE");
            report.set("walkCollisionTriangles",Json::number(int64_t(walk.collisionTriangles)));
            walk.attach(d,config["walk"],additions);
            if(walk.tree.enabled)walkBar.extra=[this]{ImGui::Separator();walk.tree.drawControls();}; // tree timeline row
        }
#ifdef AIVERSE_BENCH_RANGE
        if(options.walk || !options.tourPath.empty() || !options.captureEach.empty()) {
            range.initialize(d,config,content.contentRoot);
            range.stalls=&stalls;range.uploadBudgetBytes=streaming.uploadBudgetBytes;
        }
#endif
        if(config.has("geometryScene")&&!streaming.streamsGeometryScene) {
            // Static GeometryScene (HLOD / STRATA opt-in from its own JSON), drawn with the main model.
            std::string text;const auto file=config.getStr("geometryScene");
            if(!platform::readContentFile(file,text))throw std::runtime_error("geometryScene: cannot read "+file);
            const auto geometryStart=Clock::now();
            const Json geometryJson=Json::parse(text);
            // AIVERSE_STRATA_COOK_REFRESH=1: rewrite a missing / stale STRATA cook (as streaming does).
            if(const char* refresh=std::getenv("AIVERSE_STRATA_COOK_REFRESH");refresh&&std::string(refresh)=="1"&&!geometryJson["strata"].getStr("cooked").empty())
                geometryScene.setStrataCookWriteDirectory((std::filesystem::path(content.contentRoot)/geometryJson["strata"].getStr("cooked")).string());
            geometryScene.setStrataContentDirectory(content.contentRoot);   // strata.streaming.diskPages
            geometryScene.load(d,geometryJson,[](const std::string& path,std::string& out){return platform::readContentFile(path,out);});
            hasGeometryScene=true;
            sunVsmExpectedGeometryInstances=geometryJson["instances"].size();
            {
                const Json strataLoad=BenchStreaming::strataLoadReport(geometryScene,0);
                BenchStreaming::printStrataLoad("geometryScene",strataLoad);
                report.set("geometrySceneStrata",strataLoad);
            }
            report.set("geometrySceneInstances",Json::number(int64_t(geometryScene.instanceCount())));
            report.set("geometrySceneLoadMs",Json::number(ms(geometryStart,Clock::now())));
        }
        lodExhibit.configure(config,report);
        if(lodExhibit.enabled){
            renderer.setModelLodReportEnabled(true);
            if(hasGeometryScene)geometryScene.setInstanceFrameReportEnabled(true);
            streaming.instanceFrameReport=true;
            walk.onKeyDown=[this](platform::Key k){if(k==platform::Key::L)lodExhibit.toggle();};
        }
    }
    // Texture budget (issue #484): one ModelTextureBudgetLedger for the main model, the additions ("models") and the
    // streamed models, applied before each model's first upload. Budget: --texture-mib / ?texture-mib= (0 = off),
    // else recipe textureBudgetMiB, else on the web an automatic one from navigator.deviceMemory.
    void configureTextureBudget() {
        int mib=0;std::string source;
        if(options.textureMiB>=0){mib=options.textureMiB;source=options.textureMiB?"option / URL":"off (option / URL)";}
        else if(config.has("textureBudgetMiB")){mib=int(config["textureBudgetMiB"].toDouble(0));source="recipe textureBudgetMiB";}
        else {
#ifdef __EMSCRIPTEN__
            const double gib=EM_ASM_DOUBLE({return (typeof navigator!=='undefined'&&navigator.deviceMemory)?navigator.deviceMemory:0;});
            const bool touch=platform::isTouchDevice();
            mib=int(render::autoTextureBudgetMiB(gib,touch));
            char s[96];std::snprintf(s,sizeof s,"auto (deviceMemory %s, %s)",gib>0?(std::to_string(int(gib))+" GiB").c_str():"unknown",touch?"touch":"desktop");source=s;
#else
            source="none (native: set textureBudgetMiB or --texture-mib)";
#endif
        }
        textureLedger->budgetBytes=uint64_t(std::max(0,mib))<<20;textureLedger->source=source;
        if(mib>0)std::fprintf(stderr,"[textures] budget %d MiB (%s)\n",mib,source.c_str());
        additions.beforeUpload=[l=textureLedger](render::Model& m,const std::string& name){logTextureBudget(name,l->apply(m,name));};
        *streaming.textureBudget=[l=textureLedger](render::Model& m,const std::string& name){logTextureBudget(name,l->apply(m,name));};
    }
    static void logTextureBudget(const std::string& name,const render::ModelTextureBudgetReport& r){
        if(r.reduced)std::fprintf(stderr,"[textures] %s: %.1f -> %.1f MiB, %zu of %zu images reduced to <= %d px\n",name.c_str(),
            double(r.estimatedBytesBefore)/1048576.0,double(r.estimatedBytesAfter)/1048576.0,r.reduced,r.images,r.maxDimension);
    }
    std::string textureLine() const {
        const auto t=textureLedger->totals();char line[200];
        std::snprintf(line,sizeof line,"textures: %.1f MiB in %zu models%s%s",double(t.used)/1048576.0,t.models.size(),
            t.budget?(", budget "+std::to_string(t.budget>>20)+" MiB ("+textureLedger->source+")").c_str():", no budget",
            t.reduced?(", "+std::to_string(t.reduced)+" images reduced to <= "+std::to_string(t.cap)+" px").c_str():"");
        return line;
    }
    Json textureBudgetReport() const {
        const auto t=textureLedger->totals();auto MiB=[](uint64_t b){return Json::number(double(b)/1048576.0,1);};
        Json o=Json::object();o.set("budgetMiB",Json::number(int64_t(t.budget>>20)));o.set("source",Json::string(textureLedger->source));
        o.set("estimatedMiBBefore",MiB(t.before));o.set("estimatedMiBAfter",MiB(t.used));o.set("maxDimension",Json::number(int64_t(t.cap)));
        o.set("images",Json::number(int64_t(t.images)));o.set("reduced",Json::number(int64_t(t.reduced)));
        o.set("compressedKept",Json::number(int64_t(t.compressedKept)));o.set("overBudget",Json::fromBool(t.overBudget));
        Json models=Json::array();
        for(const auto& m:t.models){Json x=Json::object();x.set("name",Json::string(m.name));x.set("MiBBefore",MiB(m.before));x.set("MiBAfter",MiB(m.after));
            x.set("images",Json::number(int64_t(m.images)));x.set("reduced",Json::number(int64_t(m.reduced)));x.set("cap",Json::number(int64_t(m.cap)));models.push(x);}
        o.set("models",models);
        o.set("note",Json::string("RGBA8 with mips, compressed blocks as stored; reduced before first upload, nothing resident is replaced"));
        return o;
    }
    // Step 6: the main model's textures a slice per call (walk), then its buffers and the renderer settings.
    bool initUpload(gfx::Device& d) {
        auto& st=*initState;
        if(!st.uploaded) {
            if(splashWarmUp&&!st.slices.step(d,*model,uint64_t(96)<<20))return false;   // ~96 MB of textures per frame
            if(!uploadModel(d,*model))throw std::runtime_error("model upload failed: "+d.lastError());
            st.uploaded=true;
            if(splashWarmUp)return false;   // the settings below next frame
        }
        report.set("primaryAlphaCoverageImages",Json::number(int64_t(std::count_if(model->images.begin(),model->images.end(),[](const Image& image){return image.alphaCoverageMipmaps;}))));
        report.set("loadAndUploadMs",Json::number(ms(st.start,Clock::now())));
        const auto& optim=config["modelOptimization"];
        renderer.setLodDiagnosticsEnabled(true);
        const double heroBudget = optim["rigidHeroTriangleBudget"].toDouble(0);
        if (!std::isfinite(heroBudget) || heroBudget < 0 || heroBudget > UINT32_MAX || heroBudget != std::floor(heroBudget))
            throw std::runtime_error("invalid rigidHeroTriangleBudget");
        const double heroRadius = optim["rigidHeroRadiusMetres"].toDouble(0);
        if (!std::isfinite(heroRadius) || heroRadius < 0 || heroRadius > 1e5)
            throw std::runtime_error("invalid rigidHeroRadiusMetres");
        renderer.setRigidHeroTriangleBudget(uint64_t(heroBudget),float(heroRadius));
        renderer.setModelLodEnabled(config["look"].getBool("lod",optim.getBool("lod",true)));   // look.lod/culling: draw-only
        renderer.setModelCullingEnabled(config["look"].getBool("culling",optim.getBool("culling",true)));
        renderer.setModelInstancingEnabled(optim.getBool("instancing",true));
        renderer.setFoliageDepthPrepass(optim.getBool("depthPrepass",false));
        // Compare the same native ordinary source route in both demo
        // modes. Do not silently let MACRO-off enter GPU ICB/MDI.
        if(config.has("macroMode")){
            renderer.setModelMultiDrawEnabled(optim.getBool("multiDraw",false));
            renderer.setGpuAuthoredDrawEnabled(false);
        }
        renderer.setShadowQuality(options.profile=="low"?ShadowQuality::Low:ShadowQuality::High);
        auto materialQuality=options.profile=="low"?MaterialQuality::Medium:MaterialQuality::High;
        if(config.has("materialQuality")) {
            const auto quality=config.getStr("materialQuality");
            if(quality=="low")materialQuality=MaterialQuality::Low;
            else if(quality=="medium")materialQuality=MaterialQuality::Medium;
            else if(quality=="high")materialQuality=MaterialQuality::High;
            else throw std::runtime_error("materialQuality requires low|medium|high");
        }
        renderer.setMaterialQuality(materialQuality);
        report.set("materialQuality",Json::string(materialQuality==MaterialQuality::Low?"low":materialQuality==MaterialQuality::Medium?"medium":"high"));
        renderer.setTraceEnabled(options.profile=="full");
        // AIVERSE_MODEL_SSR=0: the forward model SSR off (before/after captures; PRISMA's SSR pass is the recipe's).
        // Scene "modelReflections": false (the museum) leaves model pixels to PRISMA's G-buffer SSR: the forward
        // model SSR draws every opaque model twice (capture + shaded replay, ~8-11 ms on M3 Ultra at 1080p).
        {const char* m=std::getenv("AIVERSE_MODEL_SSR");const bool forced=m&&std::strcmp(m,"1")==0;
         renderer.setModelReflectionsEnabled(options.profile=="full"&&!(m&&std::strcmp(m,"0")==0)&&(forced||config.getBool("modelReflections",true)));}
        // Walk mode: a model shader/pipeline first needed while walking compiles asynchronously (its draws wait a
        // few frames) instead of freezing the frame for seconds on a cold Metal compile (Renderer3D).
        if(vtArchive.valid()) {
            if(vt.initialize(d,renderer,vtArchive,vtMaterials,vtSettings)){vt.setViewportWidth(width);
                std::fprintf(stderr,"[vt] streaming %zu material(s): %dx%d, %d mips, %d physical pages\n",vtMaterials.size(),
                             vtArchive.width,vtArchive.height,vtArchive.mipLevels,vtSettings.physicalPages);}
            else std::fprintf(stderr,"[vt] disabled: %s\n",vt.lastError().c_str());
        }
        renderer.setAsyncPipelineCompiles(options.walk);d.setAsyncPipelineVariants(options.walk);luma.tolerateMissedCompose=options.walk||!options.captureEach.empty();   // review stills: a missed Luma compose must not end the run
        // "planarMirrors": exact reflections on any plane (engine PlanarMirror); off in the low profile.
        {   // planar mirrors; a "mask" (wet surface: roof puddles) is loaded here, the renderer reads no files
            auto mirrors=options.profile=="low"?std::vector<PlanarMirror>{}:planar_mirror::parse(config["planarMirrors"]);
            for(auto& m:mirrors) {
                if(m.mask.empty())continue;
                std::string bytes;Image image;
                if(!readSceneFile(content.contentRoot,m.mask,bytes)||!decodeImage(bytes,image)||image.rgba.empty())
                    throw std::runtime_error("planarMirrors."+m.id+": cannot load mask "+m.mask);
                gfx::TextureDesc td;td.width=image.width;td.height=image.height;td.format=gfx::PixelFormat::RGBA8;
                td.filter=gfx::Filter::Linear;td.data=image.rgba.data();td.label="planar mirror mask";
                m.maskTexture=d.createTexture(td);
                if(!m.maskTexture.valid())throw std::runtime_error("planarMirrors."+m.id+": mask texture: "+d.lastError());
                mirrorMasks.push_back(m.maskTexture);
            }
            renderer.setPlanarMirrors(std::move(mirrors));
        }
        report.set("planarMirrors",Json::number(int64_t(renderer.planarMirrors().size())));
        // "reflectionProbes": local box-projected probes (engine ReflectionProbe) where SSR misses;
        // off in the low profile and with AIVERSE_REFLECTION_PROBES=0 (before/after captures).
        {
            const char* probesEnv=std::getenv("AIVERSE_REFLECTION_PROBES");
            const bool probesOff=options.profile=="low"||(probesEnv&&std::strcmp(probesEnv,"0")==0);
            renderer.setReflectionProbes(probesOff?std::vector<ReflectionProbe>{}:reflection_probe::parse(config["reflectionProbes"]));
            if(config["reflectionProbeBake"].has("perFrame"))renderer.setReflectionProbeBakeBudget(int(config["reflectionProbeBake"]["perFrame"].toDouble()));
            renderer.setReflectionProbeStaticOnly(config["reflectionProbeBake"].getBool("staticOnly",false));
            if(!renderer.reflectionProbeStats().error.empty())std::fprintf(stderr,"[probes] %s\n",renderer.reflectionProbeStats().error.c_str());
            report.set("reflectionProbes",Json::number(int64_t(renderer.reflectionProbes().size())));
        }
        configureRayTracing(d);
        renderer.lights.setQuality((luma.enabled&&!luma.composeWithStaticGrid)||options.profile=="low"||(additions.lights.empty()&&!forwardMovingPointLights&&!config.has("probeGI"))?LightQuality::Off:LightQuality::High);
        // "look": presentation-only overrides applied after the light-cache key (sun/sky colours,
        // fog and runtime GI radiance are not bake inputs), so caches survive look tuning.
        Json view=config;
        for(const auto& [key,value]:config["look"].members()){
            if(key=="probeGI"){Json gi=view["probeGI"];for(const auto& [k,v]:value.members()){
                    if(k!="sun"&&k!="sky"&&k!="points")throw std::runtime_error("look.probeGI accepts sun, sky, points");
                    gi.set(k,v);}
                view.set("probeGI",gi);}
            else if(key=="sunColor"||key=="sunIntensity"||key=="skyColor"||key=="groundColor"||key=="fogDensity"||key=="fogColor"||key=="screenBounce"||key=="shadowSoftness"||key=="shadowMapSize"||key=="sunDirection"||key=="sunShadowCascade"||key=="sunShadowCascadeSize"||key=="sunShadowCascadeRefresh"||key=="sunVsmMode"||key=="sunVsmPageJobs")view.set(key,value);
            else if(key=="lod"||key=="culling"||key=="waterReflections"){if(value.type()!=Json::Type::Bool)throw std::runtime_error("look "+key+" must be a boolean");}
            else throw std::runtime_error("look: unknown key "+key);
        }
        const auto& gi=view["probeGI"];
        const auto giQuality=gi.getStr("quality","high");
        if(giQuality!="off"&&giQuality!="mobile"&&giQuality!="high")throw std::runtime_error("probeGI quality must be off, mobile or high");
        renderer.lights.setIndirectQuality(giQuality=="off"?IndirectQuality::Off:giQuality=="mobile"?IndirectQuality::Mobile:IndirectQuality::High);
        if(!renderer.lights.setStaticRadiance(SceneAssets::vector3(gi["points"],{1,1,1}),SceneAssets::vector3(gi["sun"],{}),SceneAssets::vector3(gi["sky"],{})))throw std::runtime_error("invalid probeGI radiance");
        if(report.getBool("probeEnvironmentPrecombined",false))renderer.lights.setStaticRadiance(SceneAssets::vector3(gi["points"],{1,1,1}),{1,1,1},{});
        renderer.setShadowBounds(model->boundsMin,model->boundsMax);
        sunVsm=parseSunVsmSettings(config,config["look"]);
        // All ordinary resident source owners must enumerate their complete
        // finite envelope before enabling the direct reference path.
        // Never infer completeness from current camera visibility.
        // The direct draw policy is scoped per qualified frame below.
        // Asynchronously published terrain may become complete later.
        if(config.has("macroShadowRadius")){
            const auto radius=config["macroShadowRadius"].toDouble(-1);
            if(!config.has("macroMode")||!std::isfinite(radius)||radius<.5||radius>20.)
                throw std::runtime_error("macroShadowRadius requires a MACRO recipe and .5..20 metres");
            macroShadowRadius=float(radius);
            macroShadowMinRadius=float(config["macroShadowMinRadius"].toDouble(radius));
            if(!std::isfinite(macroShadowMinRadius)||macroShadowMinRadius<.2f||macroShadowMinRadius>macroShadowRadius)
                throw std::runtime_error("macroShadowMinRadius must be .2..macroShadowRadius metres");
            if(config.has("macroShadowSubject")){
                const auto& subject=config["macroShadowSubject"];
                macroShadowSubject=v3(subject);
                if(!subject[0].isNumber()||!subject[1].isNumber()||!subject[2].isNumber()||
                   !std::isfinite(macroShadowSubject.x+macroShadowSubject.y+macroShadowSubject.z))
                    throw std::runtime_error("macroShadowSubject requires a finite xyz position");
                macroShadowSubjectSet=true;
            }
            if(config.has("macroShadowGround")){
                const auto& ground=config["macroShadowGround"];
                const double y=ground["y"].toDouble(NAN),release=ground["releaseAltitude"].toDouble(0);
                if(!ground.isObject()||!std::isfinite(y)||std::abs(y)>100.||!std::isfinite(release)||release<0.||release>20.)
                    throw std::runtime_error("macroShadowGround requires y (|y| <= 100 m) and releaseAltitude 0..20 m");
                macroShadowGroundY=float(y);macroShadowReleaseAltitude=float(release);
            }
            if(config.has("macroShadowPrecision")){
                const auto& q=config["macroShadowPrecision"];
                if(!q.isObject()||!renderer.setShadowPrecision(float(q["lateralMetres"].toDouble(-1)),
                    float(q["nearMetres"].toDouble(-1)),float(q["farMetres"].toDouble(-1)),
                    float(q["biasTexels"].toDouble(-1)),float(q["maxFilterTexels"].toDouble(0))))throw std::runtime_error("invalid macroShadowPrecision");
            }
        }
        renderer.lighting.sunDir=v3(view.has("sunDirection")?view["sunDirection"]:config["sunDirection"]);   // direct sun may differ from explicit indirect settings
        renderer.lighting.sunColor=v3(view["sunColor"]);
        renderer.lighting.sunIntensity=float(view["sunIntensity"].toDouble());
        renderer.lighting.skyColor=v3(view["skyColor"]);renderer.lighting.groundColor=v3(view["groundColor"]);
        renderer.lighting.fogDensity=float(view["fogDensity"].toDouble(0));
        if(view.has("fogColor"))renderer.lighting.fogColor=v3(view["fogColor"]);
        if(view.has("shadowSoftness")){const float soft=float(view["shadowSoftness"].toDouble());
            if(!std::isfinite(soft)||soft<0||soft>2)throw std::runtime_error("look shadowSoftness must be 0..2");
            renderer.lighting.shadowSoftness=soft;}
        if(view.has("shadowMapSize")&&options.profile!="low"){const double size=view["shadowMapSize"].toDouble();
            if(size!=2048&&size!=4096&&size!=8192)throw std::runtime_error("look shadowMapSize must be 2048, 4096 or 8192");
            if(!renderer.setShadowMapSize(int(size)))throw std::runtime_error("shadow map allocation failed");}
        if(options.profile!="low"){
            auto cascade = parseSunShadowCascadeSettings(view);
            // A MACRO local sun map covers only metres around the subject. Without
            // a far cascade every receiver outside it was shaded as fully lit, so
            // supply a fallback cascade unless the look authors its own.
            const bool macroFallback=macroShadowRadius>0.f&&!view.has("sunShadowCascade");
            if(macroFallback)cascade.radius=std::max(macroShadowRadius*8.f,24.f);
            renderer.setSunShadowCascadeRefresh(cascade.refresh);
            if(!renderer.setSunShadowCascade(cascade.radius,cascade.size)){
                renderer.setSunShadowCascade(0.0f,cascade.size);
                std::fprintf(stderr,"[bench] sun shadow cascade unavailable; using near shadow map\n");
            }else if(macroFallback)report.set("macroShadowFallbackCascade",Json::number(double(cascade.radius)));
        }
        warnIgnoredSettings();
        PrismaSettings s;s.hdr=options.profile=="low"?HdrMode::Off:HdrMode::On;
        if(options.profile=="hdr"||options.profile=="full")s=parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"bloom","threshold":1.5,"intensity":0.25},{"type":"fxaa"}]})"),Json());
        if(options.profile=="full")s=parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"bloom","threshold":1.5,"intensity":0.25}]})"),Json());
        if(!options.rtReflections.empty())applyRtReflectionsMode();
        if(options.rtDebugReflection)applyRtReflectionDebug();
        if(options.profile!="low"&&config.has("postfx"))s=parsePrisma(config["postfx"],Json());
        // Screen bounce adds near-field light from visible surfaces; probe GI scenes opt in via look.screenBounce.
        screen.setDiffuseBounceEnabled(config["look"].getBool("screenBounce",!(st.bakePointShadows&&(config.has("staticPointBounce")||config.has("probeGI")))));
        if(dynamicGi.enabled)screen.setDiffuseBounceEnabled(false);
        screen.setEnabled(options.profile=="full");
        if(config.has("volumetricLight")){
            const auto& v=config["volumetricLight"];VolumetricLight light;light.enabled=v.getBool("enabled",true);
            light.density=float(v["density"].toDouble(light.density));light.anisotropy=float(v["anisotropy"].toDouble(light.anisotropy));
            light.maxDistance=float(v["maxDistance"].toDouble(light.maxDistance));light.steps=int(v["steps"].toDouble(light.steps));
            light.tint=SceneAssets::vector3(v["tint"],light.tint);
            light.ambient=SceneAssets::vector3(v["ambient"],light.ambient);
            light.ambientDensity=float(v["ambientDensity"].toDouble(0));light.ambientStart=float(v["ambientStart"].toDouble(0));
            if(!std::isfinite(light.ambientDensity)||light.ambientDensity<0||light.ambientDensity>1||!std::isfinite(light.ambientStart)||light.ambientStart<0||
               light.ambient.x<0||light.ambient.y<0||light.ambient.z<0)throw std::runtime_error("volumetricLight: ambient >= 0, ambientDensity 0..1, ambientStart >= 0");
            if(!std::isfinite(light.density)||light.density<0||light.density>1||!std::isfinite(light.anisotropy)||std::abs(light.anisotropy)>.95f||
               !std::isfinite(light.maxDistance)||light.maxDistance<=0||light.maxDistance>1000||light.steps<4||light.steps>32||light.tint.x<0||light.tint.y<0||light.tint.z<0)
                throw std::runtime_error("volumetricLight: density 0..1, anisotropy -.95...95, maxDistance 0..1000, steps 4..32, tint >= 0");
            if(v.has("altitudeFade")){
                const auto& fade=v["altitudeFade"];
                volumeFadeStart=float(fade["start"].toDouble(0));
                volumeFadeEnd=float(fade["end"].toDouble(0));
                volumeAboveScale=float(fade["scale"].toDouble(1));
                if(!std::isfinite(volumeFadeStart)||!std::isfinite(volumeFadeEnd)||volumeFadeEnd<=volumeFadeStart||
                   !std::isfinite(volumeAboveScale)||volumeAboveScale<0||volumeAboveScale>1)
                    throw std::runtime_error("volumetricLight.altitudeFade requires start < end and scale in [0,1]");
            }
            screen.setVolumetricLight(light);
        }
        post.setPhysicalSky(parsePhysicalSky(config["postfx"],Json()));
        baseSky=post.physicalSky();baseVolume=screen.volumetricLight();volumeDensity=baseVolume.density;
        if(config["look"].has("waterReflections"))
            renderer.lights.setWaterReflections(config["look"].getBool("waterReflections",true));
        loadTourLighting();
        clearColor=SceneAssets::vector3(config["clearColor"],{.1f,.15f,.23f});
        if(options.walk){if(!walk.autopilot)initWalkBar(d);initSwitches();}   // autopilot: switches bound (not toggled)
        // AIVERSE_BENCH_TIME_OF_DAY=<preset id> (stills, autopilot): start in that walk.timeOfDay preset at once,
        // the same values keys 1-4 give in --walk (Night captures without a person at the keyboard).
        if(const char* tod=std::getenv("AIVERSE_BENCH_TIME_OF_DAY");tod&&*tod&&(!options.walk||walk.autopilot))startTimeOfDay(d,tod);
        post.setSettings(s);post.setQuality(options.profile=="low"?PrismaQuality::Low:PrismaQuality::High);
        {std::vector<std::string> issues;prismaVolumes=parsePrismaVolumes(config["prismaVolumes"],Json(),&issues);
         for(const auto& issue:issues)std::fprintf(stderr,"renderbench: prismaVolumes: %s\n",issue.c_str());}
        report.set("schema",Json::number(int64_t(1)));report.set("engine",Json::string("AIVERSE"));
#if defined(__aarch64__) || defined(__arm64__)
        report.set("binaryArchitecture",Json::string("arm64"));
#elif defined(__x86_64__) || defined(_M_X64)
        report.set("binaryArchitecture",Json::string("x86_64"));
#else
        report.set("binaryArchitecture",Json::string("other"));
#endif
        report.set("revision",Json::string(AIVERSE_BENCH_REVISION));report.set("build",Json::string(AIVERSE_BENCH_BUILD));
        std::string hardware=d.info().name;
        if(auto slash=hardware.find(" / ");slash!=std::string::npos)hardware.resize(slash);
        if(auto space=hardware.find(' ');space!=std::string::npos)hardware=hardware.substr(space+1);
        report.set("hardware",Json::string(hardware));
        report.set("gpuTimer",Json::string(d.info().backend==gfx::Backend::Metal?"Metal command-buffer GPUStartTime/GPUEndTime":
            d.info().backend==gfx::Backend::Vulkan?"Vulkan timestamps around the frame command buffer":
            d.info().backend==gfx::Backend::GLES3?"EXT_disjoint_timer_query (opt-in); may include CPU submission gaps":"GL_TIME_ELAPSED; may include CPU submission gaps"));
        report.set("device",Json::string(d.info().name));report.set("profile",Json::string(options.profile));
        report.set("scene",config);report.set("warmupPerCamera",Json::number(int64_t(options.warmup)));
        report.set("samplesPerCamera",Json::number(int64_t(options.samples)));
        report.set("presentation",Json::string(readOutput?"offscreen GL; no swap":"platform window; refresh pacing may cap throughput"));
        std::printf("AIVERSE render benchmark: %s, %zu cameras, %d x %d\n",d.info().name.c_str(),cameras.size(),width,height);
        std::printf("%s\n",report.dump().c_str());std::fflush(stdout);
        return true;
    }
    // Step 7 (loading screen only): everything the first walking frames need, done behind the screen so the
    // fade shows a converged, hitch-free view: the streaming cells around the spawn (settle() a slice per
    // frame), the VIVID humans of a wanted cell, the pipelines of every resident model, then real frames of
    // the scene (drawn under the screen) until no shader or pipeline is built for 8 frames in a row.
    // Compiler jobs: finished (every drop of the pending count since the last frame) / finished + pending, for the
    // "n / N" labels and the bar. New jobs queued meanwhile only grow N.
    void countShaderJobs(InitState& st) {
        const auto w=renderer.gpuWarmStats();
        const int left=int(w.shaderJobs+w.pipelineJobs+w.colorVariants);
        if(st.shadersSeen>=0&&left<st.shadersSeen)st.shadersDone+=st.shadersSeen-left;
        st.shadersSeen=left;st.shadersLeft=left;
    }
    bool warmUp(gfx::Device& d) {
        auto& st=*initState;
        if(!splashWarmUp)return true;
        if(st.warmPhase==0 && streamDuringStartup) {
            // The walk collision mesh and base scene are ready. Advance nearby exhibits on the
            // normal streaming path while drawing the spawn view under the loading screen.
            st.warmPhase=3;
            st.warmStart=Clock::now();
            st.warmStats=d.pipelineBuildStats();
        }
        if(st.warmPhase==0) {
            bool settled;{auto scope=stalls.scope("init.settle");settled=streaming.settleStep(d,renderer,walkEye);}
            if(!settled){countShaderJobs(st);return false;}   // resident halls warm their pipelines: counted like the shaders below
            st.warmPhase=1;std::fprintf(stderr,"[init] warm-up: halls around the spawn settled at +%.2f s\n",secondsSinceProcessStart());
        }
        if(st.warmPhase==1) {   // VIVID humans of a wanted cell: prepared on workers, uploaded and warmed a slice per frame
            if(!st.variantsSet) {   // the pass variants this recipe renders (Luma receivers, SSR surface G-buffer): compiled
                st.variantsSet=true;st.warmStart=Clock::now();   // now (humans included), not at first use
                auto v=renderer.pipelineWarmVariants();
                if(config.has("luma")&&luma.enabled){v.materialCapture=true;v.surfaceCapture=true;}
                for(const auto& e:config["postfx"]["effects"].items())if(e.getStr("type")=="screenSpaceReflections"&&e["surfaceGBuffer"].toDouble(0)>0)v.surfaceGBuffer=true;
                renderer.setPipelineWarmVariants(v);
            }
            // VividHumans::sync publishes a human only once its pipelines are no longer Pending; nothing draws
            // under the screen in this phase, so the asynchronous compiler jobs are polled here (without it the
            // humans waited forever: "Персонажи" hung at 82-89 %).
            if(renderer.hasPendingModelPipelineJobs())(void)renderer.pollPendingModelPipelineJobs();
            if(!vivid.cell.empty()) {
                const auto* c=streaming.cells.find(vivid.cell);
                const bool waiting=c&&c->state!=scene::StreamingCellState::Unloaded&&!vivid.ready();
                if(waiting&&ms(st.warmStart,Clock::now())<45000){vivid.sync(d,true,false);return false;}
                if(waiting)std::fprintf(stderr,"[init] warm-up: VIVID humans not ready after 45 s: they publish while walking\n");
            }
            st.warmPhase=2;st.warmStart=Clock::now();st.warmStats=d.pipelineBuildStats();
            std::fprintf(stderr,"[init] warm-up: VIVID humans ready at +%.2f s\n",secondsSinceProcessStart());
        }
        if(st.warmPhase==2) {   // pipelines of the resident models (asynchronous compiler jobs)
            if(renderer.hasPendingModelPipelineJobs())(void)renderer.pollPendingModelPipelineJobs();
            bool pending=renderer.warmModelPipelinesChecked(*model)==Renderer3D::PipelineWarmStatus::Pending;
            for(const auto& a:additions.assets)pending|=renderer.warmModelPipelinesChecked(*a.model)==Renderer3D::PipelineWarmStatus::Pending;
            // Pending compiler jobs (shaders + pipelines + colour variants): wait while they make progress; a job
            // that has not moved for 4 s (seen: one job never completing, 2026-11-30) no longer holds the screen.
            const auto ws=renderer.gpuWarmStats();const size_t pendingJobs=ws.shaderJobs+ws.pipelineJobs+ws.colorVariants;
            if(pendingJobs!=st.warmPendingLast){st.warmPendingLast=pendingJobs;st.warmProgressAt=Clock::now();}
            countShaderJobs(st);
            const bool stalled=ms(st.warmProgressAt,Clock::now())>4000;
            if(pending&&!stalled&&ms(st.warmStart,Clock::now())<20000)return false;
            if(pending)std::fprintf(stderr,"[init] warm-up: pending compiler jobs: %zu shaders, %zu pipelines, %zu colour variants%s\n",
                                    ws.shaderJobs,ws.pipelineJobs,ws.colorVariants,stalled?" (no progress for 4 s)":"");
            std::fprintf(stderr,"[init] warm-up: model pipelines %s at +%.2f s (%.0f ms)\n",pending?"STILL PENDING (20 s limit)":"ready",secondsSinceProcessStart(),ms(st.warmStart,Clock::now()));
            st.warmPhase=3;st.warmStart=Clock::now();st.shadersLeft=0;
        }
        if(renderer.hasPendingModelPipelineJobs())(void)renderer.pollPendingModelPipelineJobs();   // advance async compiles
        // A real frame under the loading screen; the autopilot holds still (it starts with the first visible frame).
        const bool autopilot=walk.autopilot;walk.autopilot=false;
        prewarming=true;draw(d);prewarming=false;
        walk.autopilot=autopilot;
        ++st.warmFrames;
        const auto now=d.pipelineBuildStats();
        const auto ws=renderer.gpuWarmStats();const size_t pendingJobs=ws.shaderJobs+ws.pipelineJobs+ws.colorVariants;
        if(pendingJobs!=st.warmPendingLast){st.warmPendingLast=pendingJobs;st.warmProgressAt=Clock::now();}
        // Quiet: nothing compiled this frame and no job pending, or the pending ones have not moved for 4 s.
        const bool quiet=now.shaders==st.warmStats.shaders&&now.pipelines==st.warmStats.pipelines&&
                         (!renderer.hasPendingModelPipelineJobs()||ms(st.warmProgressAt,Clock::now())>4000);
        st.quietFrames=quiet?st.quietFrames+1:0;st.warmStats=now;
        if(st.warmFrames<=3||st.warmFrames%100==0)std::fprintf(stderr,"[init] warm-up frame %d at +%.2f s (quiet %d, pending: %zu shaders, %zu pipelines, %zu colour variants)\n",st.warmFrames,secondsSinceProcessStart(),st.quietFrames,ws.shaderJobs,ws.pipelineJobs,ws.colorVariants);
        // Dynamic GI converges here too: until its first convergence draw() presents nothing (the window would
        // show a frozen, half-faded loading screen for seconds after the fade, look-1 2026-11-30).
        const bool giReady=!dynamicGi.enabled||dynamicGi.converged||dynamicGi.showWhileConverging;
        // The spawn can be presented while distant hall variants continue compiling.
        const bool spawnReady=streamDuringStartup&&renderer.drawCalls()>0&&(!luma.enabled||luma.composedFrames>=2);
        if((st.warmFrames>=12&&giReady&&(st.quietFrames>=8||spawnReady))||ms(st.warmStart,Clock::now())>30000) {
            std::fprintf(stderr,"[init] warm-up: %d real frames, done at +%.2f s%s\n",st.warmFrames,secondsSinceProcessStart(),spawnReady&&giReady?" (spawn ready)":st.quietFrames>=8?"":" (30 s limit)");
            walkFrameMs.clear();lastWalk={};   // the walk's pacing starts with the first visible frame
            // AIVERSE_BENCH_EXIT_AFTER_LOAD=1 (package preparation, run.command "prepare"): the loading screen did
            // the work worth keeping (light cache written, every pass variant's pipelines compiled into the OS
            // shader cache / AIVERSE_METAL_SHADER_CACHE archive): end after the warm-up frames instead of walking.
            if(const char* e=std::getenv("AIVERSE_BENCH_EXIT_AFTER_LOAD");e&&*e=='1')exitAfterLoadFrames=10;
            return true;
        }
        return false;
    }
    // Environment-gated recipe settings (auto exposure). Keys the profile switches off, unknown keys and
    // range errors are reported at load by checkRecipe (RecipeCheck.h, #485, #486).
    void warnIgnoredSettings() {
        const auto note=[&](const std::string& key,const std::string& why){
            std::fprintf(stderr,"[recipe] warning %s: %s; ignored\n",key.c_str(),why.c_str());
            Json list=report["ignoredSettings"].isArray()?report["ignoredSettings"]:Json::array();
            list.push(Json::string(key+": "+why));report.set("ignoredSettings",list);};
        bool autoEffect=false;
        for(const auto& e:config["postfx"]["effects"].items())autoEffect|=e.getStr("type")=="autoExposure";
        // "autoExposureEnabled": true turns the PRISMA auto-exposure switch on for this scene (the web build
        // has no environment); AIVERSE_PRISMA_AUTO_EXPOSURE in the environment still wins.
        if(config.getBool("autoExposureEnabled",false)){
            if(!std::getenv("AIVERSE_PRISMA_AUTO_EXPOSURE")){
#ifdef _WIN32
                _putenv_s("AIVERSE_PRISMA_AUTO_EXPOSURE","1");
#else
                setenv("AIVERSE_PRISMA_AUTO_EXPOSURE","1",1);
#endif
                std::fprintf(stderr,"[recipe] autoExposureEnabled: PRISMA auto exposure on\n");}
            else if(std::strcmp(std::getenv("AIVERSE_PRISMA_AUTO_EXPOSURE"),"1")!=0)note("autoExposureEnabled","is overridden by AIVERSE_PRISMA_AUTO_EXPOSURE in the environment");
        }
        const char* ae=std::getenv("AIVERSE_PRISMA_AUTO_EXPOSURE");
        if(autoEffect&&!(ae&&std::strcmp(ae,"1")==0))note("postfx autoExposure","needs \"autoExposureEnabled\": true in the recipe or AIVERSE_PRISMA_AUTO_EXPOSURE=1");
        if(autoEffect&&options.profile=="low")note("postfx autoExposure","needs HDR (profile hdr or full)");
    }
    void fail(std::string s) {failed=true;done=true;error=std::move(s);std::fprintf(stderr,"benchmark: %s\n",error.c_str());}
    // Moving Luma lights for this frame: a pure function of the frame clock
    // (sceneSeconds: fixed 1/fps steps in --video), scaled by the region's
    // light switch, faded out with distance and skipped while the region is
    // outside the view (Luma then idles: no receiver passes, no compute).
    // The VIVID studio rig (HumanStudioLighting) around every resident standing human (busts and figures
    // without a path), scaled by the room's light switch. Busts: the head is known, the rig stands on
    // head - 0.93 x 1.75 m. No shadows: Luma's shadow region is the host's.
    void publishVividStudioLights(const Camera& camera) {
#ifdef AIVERSE_BENCH_VIVID
        if(!vividStudio||vivid.humans.empty())return;
        // Only while the gallery can be seen from near by: the Luma cluster grid encloses every published
        // source, so far rigs would coarsen the grid of the light corridor for nothing.
        const render::float3 eye=camera.eye();
        float level=1;
        if(!vividStudioSwitch.empty())for(const auto& sw:switches.items)if(sw.id==vividStudioSwitch)level=WalkSwitches::shaped(sw.level);
        if(level<=0)return;
        constexpr float kHeight=1.75f;
        uint32_t human=0;
        for(const auto& h:vivid.humans){
            uint32_t index=4*human++;   // stable Luma keys per person (namespace << 32 | human * 4 + light)
            if(h->walker)continue;
            const render::float3 foot=(h->figure||h->imported)?h->standOn:h->head-render::float3{0,.93f*kHeight,0};
            {const render::float3 d=foot-eye;if(dot(d,d)>30.f*30.f)continue;}
            const auto rig=vivid::humanStudioPointLights(*vividStudio,foot,kHeight,h->yaw);
            {   // the rig's reach (every light's sphere) out of the view frustum: it lights nothing visible, and any
                // published Luma source makes the frame pay the receiver passes and the Luma compute (perf 2026-11-30)
                render::float3 lo=foot,hi=foot;
                for(const auto& r:rig){lo={std::min(lo.x,r.position.x-r.radius),std::min(lo.y,r.position.y-r.radius),std::min(lo.z,r.position.z-r.radius)};
                                       hi={std::max(hi.x,r.position.x+r.radius),std::max(hi.y,r.position.y+r.radius),std::max(hi.z,r.position.z+r.radius)};}
                if(!VividHumans::boxInView(camera.proj(float(width)/float(height),false)*camera.view(),lo,hi))continue;
            }
            for(const auto& r:rig){
                LumaLight l;l.key=(uint64_t(kVividStudioNamespace)<<32)|uint64_t(index++);
                l.position=r.position;l.color=r.color;l.radius=r.radius;l.intensity=r.intensity*level;l.castsShadows=false;
                if(r.sourceRadius>0&&r.sourceRadius<r.radius){l.kind=LumaLightKind::Sphere;l.sourceRadius=r.sourceRadius;}
                if(lumaValidLight(l))movingFrame.push_back(l);
            }
        }
#endif
    }
    void publishMovingLights(gfx::Device& d,const Camera& camera,float seconds) {
        if(!movingLightTotal())return;
        movingFrame.clear();movingHalos.clear();
        // A resident cell can be in the frustum but hidden under an opaque roof.
        // Keep unscoped sources (e.g. an open staircase) independent of this bound.
        const float cellVisibility=enclosedCellFade>0 ?
            1.f-std::clamp((camera.eye().y-enclosedCellCeiling)/enclosedCellFade,0.f,1.f):1.f;
        publishVividStudioLights(camera);
        for(const auto& ml:movingLights){
        if(!ml.count())continue;
        float level=ml.cellId.empty()?1.f:cellVisibility;
        if(level<=0)continue;
        if(!ml.switchId.empty())
            for(const auto& sw:switches.items)if(sw.id==ml.switchId)level*=WalkSwitches::shaped(sw.level);
        if(!ml.cellId.empty()&&streaming.enabled)   // lights live with their streaming cell
            if(const auto* c=streaming.cells.find(ml.cellId);c&&c->state==scene::StreamingCellState::Unloaded)level=0;
        if(ml.hasRegion) {
            const auto lo=ml.regionMin,hi=ml.regionMax,eye=camera.eye();
            const float3 q{std::clamp(eye.x,lo.x,hi.x),std::clamp(eye.y,lo.y,hi.y),std::clamp(eye.z,lo.z,hi.z)};
            const float distance=std::sqrt(dot(q-eye,q-eye));
            level*=1-std::clamp((distance-30.f)/8.f,0.f,1.f);          // fade 30..38 m away
            const mat4 vp=camera.proj(float(width)/float(height),false)*camera.view();
            int outside[6]={};
            for(int k=0;k<8;++k) {
                const float4 c=vp*float4{(k&1)?hi.x:lo.x,(k&2)?hi.y:lo.y,(k&4)?hi.z:lo.z,1};
                outside[0]+=c.x<-c.w;outside[1]+=c.x>c.w;outside[2]+=c.y<-c.w;outside[3]+=c.y>c.w;outside[4]+=c.w<=0;outside[5]+=c.z>c.w;
            }
            for(int o:outside)if(o==8)level=0;
        }
        if(level>0)ml.evaluate(seconds,level,movingFrame,&movingHalos);
        }
        for(const auto& h:movingHalos)renderer.lights.addHalo(h.position,h.size,h.color,h.alpha);
        if(forwardMovingPointLights) {
            for(const auto& source:movingFrame) {
                if(source.castsShadows || (source.kind!=LumaLightKind::Point && source.kind!=LumaLightKind::Sphere))
                    throw std::runtime_error("forwardMovingPointLights supports unshadowed point and sphere sources");
                PointLight lamp;
                lamp.pos=source.position;lamp.radius=source.radius;lamp.sourceRadius=source.sourceRadius;
                lamp.color=source.color;lamp.intensity=source.intensity;
                renderer.lights.add(lamp);
            }
            movingPublished=movingFrame.size();movingFramesActive+=movingPublished!=0;
        }
        if(!luma.enabled)return;
        movingPublished=movingFrame.size();movingFramesActive+=movingPublished!=0;
        luma.setDynamicLights(std::move(movingFrame));movingFrame={};
        luma.update(d);   // publishes outside any encoder; renderer.render() has not started
    }
    // Scene key "rayTracing": {"scene": true, "debugView": "instance"} (or true); --rt-scene /
    // --rt-debug override it. Not available on the device: reported, never a silent fake.
    void configureRayTracing(gfx::Device& d) {
        const auto& rt=config["rayTracing"];
        bool wantScene=rt.type()==Json::Type::Bool?rt.boolean(false):rt.getBool("scene",false);
        std::string view=rt.isObject()?rt.getStr("debugView","off"):"off";
        if(!options.rtScene.empty())wantScene=options.rtScene=="1";
        if(!options.rtDebug.empty())view=options.rtDebug;
        render::RtDebugView debugView=render::RtDebugView::Off;
        if(!render::parseRtDebugView(view,debugView))throw std::runtime_error("rayTracing.debugView: off, instance, distance, mask or primitive");
        if(debugView!=render::RtDebugView::Off)wantScene=true;
        Json r=Json::object();
        r.set("deviceSupported",Json::fromBool(d.info().rayTracing));
        r.set("deviceHardware",Json::fromBool(d.info().rayTracingHardware));
        r.set("requested",Json::fromBool(wantScene));
        const double distance=rt.isObject()?rt["rayDistance"].toDouble(64):64;
        if(!std::isfinite(distance)||distance<=0||distance>100000)throw std::runtime_error("rayTracing.rayDistance must be in (0, 100000]");
        const bool whole=rt.isObject()&&rt.getBool("wholeScene",false);
        const bool on=wantScene&&renderer.setRayTracingScene(true);
        if(on){renderer.setRayTracingDebugView(debugView);renderer.setRayTracingDistance(float(distance));renderer.setRayTracingWholeScene(whole);}
        r.set("rayDistance",Json::number(distance));r.set("wholeScene",Json::fromBool(whole));
        r.set("enabled",Json::fromBool(on));
        r.set("debugView",Json::string(on?render::rtDebugViewName(debugView):"off"));
        if(wantScene&&!on)std::fprintf(stderr,"benchmark: rayTracing requested but %s has no ray tracing\n",d.info().name.c_str());
        report.set("rayTracing",r);
    }
    // --rt-reflections: the scene's "postfx" effects with SSR / RT reflections switched per mode (HDR on).
    void applyRtReflectionsMode() {
        Json postfx=config.has("postfx")&&config["postfx"].isObject()?config["postfx"]:Json::object();
        Json effects=Json::array();Json ssr,rt;
        for(const auto& e:postfx["effects"].items()) {
            const std::string type=e.getStr("type");
            if(type=="screenSpaceReflections")ssr=e;else if(type=="rayTracedReflections")rt=e;else effects.push(e);
        }
        const std::string mode=options.rtReflections;
        if(mode=="ssr"||mode=="hybrid") {
            if(ssr.isNull())ssr=Json::parse(R"({"type":"screenSpaceReflections","intensity":1.0})");
            ssr.set("surfaceGBuffer",Json::number(1.0));effects.push(ssr);
        }
        if(mode=="hybrid"||mode=="full") {
            if(rt.isNull())rt=Json::parse(R"({"type":"rayTracedReflections"})");
            if(!options.rtReflectionsJson.empty()){
                const Json extra=Json::parse(options.rtReflectionsJson);   // keep alive while iterating its members
                if(extra.isObject())for(const auto& [k,v]:extra.members())rt.set(k,v);
            }
            rt.set("mode",Json::string(mode));effects.push(rt);
        }
        if(effects.size()==0)effects.push(Json::parse(R"({"type":"bloom","threshold":64.0,"intensity":0.05})"));   // keep the HDR post chain
        postfx.set("effects",effects);postfx.set("hdr",Json::string("on"));
        config.set("postfx",postfx);
    }
    // --rt-debug reflection: only the reflection effects stay, the RT one with "debugInstances" (no history).
    void applyRtReflectionDebug() {
        Json postfx=config.has("postfx")&&config["postfx"].isObject()?config["postfx"]:Json::object();
        Json effects=Json::array();bool rt=false;
        for(const auto& e:postfx["effects"].items()){
            const std::string type=e.getStr("type");
            if(type=="screenSpaceReflections")effects.push(e);
            else if(type=="rayTracedReflections"){Json x=e;x.set("debugInstances",Json::fromBool(true));x.set("adaptive",Json::fromBool(false));effects.push(x);rt=true;}
        }
        if(!rt)throw std::runtime_error("--rt-debug reflection: the scene has no rayTracedReflections effect (add --rt-reflections hybrid|full)");
        postfx.set("effects",effects);postfx.set("hdr",Json::string("on"));
        config.set("postfx",postfx);
    }
    void reportRayTracing(gfx::Device& d) {
        // PRISMA rayTracedReflections (scene "postfx" effect): ran / why not, image size, mode.
        if(post.settings().find(PrismaType::RayTracedReflections)){
            const auto& ps=post.stats();Json r=Json::object();
            r.set("traced",Json::fromBool(ps.rtReflections));r.set("hybrid",Json::fromBool(ps.rtHybrid));
            r.set("temporal",Json::fromBool(ps.rtTemporal));r.set("width",Json::number(int64_t(ps.rtWidth)));
            r.set("height",Json::number(int64_t(ps.rtHeight)));r.set("instances",Json::number(int64_t(ps.rtInstances)));
            r.set("reason",Json::string(ps.rtReason));r.set("wanted",Json::fromBool(post.wantsRayTracedReflections()));
            r.set("bounces",Json::number(int64_t(ps.rtBounces)));r.set("bouncesRequested",Json::number(int64_t(ps.rtBouncesRequested)));
            r.set("samplesPerPixel",Json::number(int64_t(ps.rtSamplesPerPixel)));
            r.set("meanPathLength",Json::number(double(ps.rtMeanPathLength)));
            r.set("raysPerTracedPixel",Json::number(double(ps.rtRaysPerTracedPixel)));
            r.set("tracedShare",Json::number(double(ps.rtTracedShare)));
            r.set("denoise",Json::fromBool(ps.rtDenoise));r.set("denoiseIterations",Json::number(int64_t(ps.rtDenoiseIterations)));
            r.set("denoisePasses",Json::number(int64_t(ps.rtDenoisePasses)));r.set("historyReset",Json::fromBool(ps.rtHistoryReset));
            r.set("denoiseReason",Json::string(ps.rtDenoiseReason));
            r.set("glass",Json::fromBool(ps.rtGlass));r.set("hitAo",Json::fromBool(ps.rtHitAo));
            r.set("lumaLights",Json::number(int64_t(ps.rtLumaLights)));
            r.set("tier",Json::string(ps.rtTier));r.set("tierCeiling",Json::string(ps.rtTierCeiling));
            r.set("quality",Json::string(ps.rtQualityPreset));r.set("governorLevel",Json::number(int64_t(ps.rtGovernorLevel)));
            r.set("governorChanges",Json::number(int64_t(ps.rtGovernorChanges)));r.set("governorGpuMs",Json::number(ps.rtGovernorGpuMs));r.set("governorTimer",Json::string(ps.rtGovernorTimer));
            r.set("appliedResolutionScale",Json::number(double(ps.rtAppliedScale)));
            r.set("appliedMaxRoughness",Json::number(double(ps.rtAppliedMaxRoughness)));
            r.set("appliedDenoiseIterations",Json::number(int64_t(ps.rtAppliedIterations)));
            r.set("appliedShadowRays",Json::fromBool(ps.rtAppliedShadowRays));
            report.set("rtReflections",r);
        }
        const auto* scene=renderer.rayTracingScene();
        if(!scene||!report.has("rayTracing"))return;
        Json r=report["rayTracing"];
        const auto& s=scene->stats();const auto g=d.rayTracingStats();
        r.set("instances",Json::number(int64_t(s.instances)));r.set("sources",Json::number(int64_t(s.sources)));
        r.set("skippedDistance",Json::number(int64_t(s.skippedDistance)));r.set("skippedDuplicate",Json::number(int64_t(s.skippedDuplicate)));
        r.set("skippedBudget",Json::number(int64_t(s.skippedBudget)));r.set("skippedCapacity",Json::number(int64_t(s.skippedCapacity)));
        r.set("tableSize",Json::number(int64_t(s.tableSize)));
        r.set("skippedDeformable",Json::number(int64_t(s.skippedDeformable)));r.set("skippedInvalid",Json::number(int64_t(s.skippedInvalid)));
        r.set("blasCached",Json::number(int64_t(s.blasCached)));r.set("blasBuilds",Json::number(int64_t(s.blasBuilds)));
        r.set("blasFailed",Json::number(int64_t(s.blasFailed)));r.set("compactions",Json::number(int64_t(s.compactions)));
        r.set("tlasBuilds",Json::number(int64_t(s.tlasBuilds)));r.set("tlasRefits",Json::number(int64_t(s.tlasRefits)));
        r.set("tlasUnchanged",Json::number(int64_t(s.tlasUnchanged)));r.set("budgetDenied",Json::number(int64_t(s.budgetDenied)));
        r.set("blasBytes",Json::number(int64_t(s.blasBytes)));r.set("tlasBytes",Json::number(int64_t(s.tlasBytes)));
        r.set("deviceAccelBytes",Json::number(int64_t(g.accelBytes)));r.set("deviceScratchBytes",Json::number(int64_t(g.scratchBytes)));
        r.set("deviceInstanceBytes",Json::number(int64_t(g.instanceBytes)));r.set("deviceRefusedBuilds",Json::number(int64_t(g.refusedBuilds)));
        // Every TLAS instance with its source (rt/phantoms): row = custom index, debugColor = its colour in the
        // instance debug views (--rt-debug instance / reflection, 8-bit as in the capture), world bounds.
        Json list=Json::array();
        for(const auto& i:renderer.rayTracingInstanceInfo()){
            Json e=Json::object();float c[3];render::rtDebugInstanceColor(i.row,c);
            Json col=Json::array();for(float v:c)col.push(Json::number(int64_t(std::lround(v*255.0f))));
            Json lo=Json::array(),hi=Json::array();
            for(int k=0;k<3;++k){lo.push(Json::number(std::round(double(i.boundsMin[k])*1000.0)/1000.0));hi.push(Json::number(std::round(double(i.boundsMax[k])*1000.0)/1000.0));}
            e.set("row",Json::number(int64_t(i.row)));e.set("debugColor",col);e.set("origin",Json::string(i.origin));
            e.set("model",Json::string(i.model));e.set("node",Json::string(i.node));e.set("mesh",Json::string(i.mesh));
            e.set("material",Json::string(i.material));e.set("mask",Json::number(int64_t(i.mask)));
            e.set("transparent",Json::fromBool(i.transparent));e.set("deforming",Json::fromBool(i.deforming));
            e.set("triangles",Json::number(int64_t(i.triangles)));e.set("boundsMin",lo);e.set("boundsMax",hi);
            list.push(e);
        }
        r.set("instanceList",list);
        report.set("rayTracing",r);
    }
    void poll(gfx::Device& d) {
        auto& timing=d.gpuTimingRouter();
        timing.poll(d);
        if(options.macroReview)macroHud.poll(d);
        for(auto t:timing.take(timingSubscriber))
            if(auto it=tags.find(t.tag);it!=tags.end()) {
                rows.at(it->second).set("gpuMs",
                    t.valid?Json::number(t.milliseconds,6):Json());
                waterGovernorPending.resolve(t.tag,t.valid?t.milliseconds:-1.0);
                tags.erase(it);lastProgress=Clock::now();
            }
        waterGovernorPending.drain([this](int camera,render::NereidWaterFrameSample sample){
            consumeWaterGovernorSample(camera,sample);
        });
    }
    bool sunVsmSourceEligible(const gfx::Device& device,bool terrainVisible,bool forLuma=false){
        sunVsmSourceInstances=0;sunVsmEnvelope={};sunVsmSourceRefusal="scene";
        if(!model||streaming.enabled||
           !mainNodeWorld.empty()||animatedGeometry.enabled||options.walk||
           !options.tourPath.empty()||options.previewSeconds>0||options.macroReview||
           config.has("streaming")||config.has("vivid")||
           config.has("virtualTextures")||config.has("materialGraphs")||
           config.has("walk")||config.has("planarMirrors")||config.has("reflectionProbes")||
           config.has("nereidWater")||lodExhibit.enabled||report["assetWarnings"].size()!=0||
           model->geometry||model->bspVisibility||model->hasPortableImageAlias()||
           !model->vb.valid()||!model->ib.valid()||!model->skins.empty()||!model->clips.empty()||
           config.has("geometryScene")!=hasGeometryScene)return false;
#ifndef AIVERSE_BENCH_TERRA
        if(config.has("terra"))return false;
        (void)terrainVisible;(void)device;
#endif
#ifdef AIVERSE_BENCH_RANGE
        if(range.enabled)return false;
#endif
        sunVsmSourceRefusal="profile";
        if(options.profile=="low"||options.profile=="full"||(!forLuma&&luma.enabled)||dynamicGi.enabled||
           water.configuredSurfaces()!=0)return false;
        sunVsmSourceRefusal="envelope";
        SunVsmEnvelopeBuilder proof;
        if(!proof.append({model->boundsMin,model->boundsMax})||
           !additions.appendSunVsmResidentBounds(proof,config["models"].size())||
           (hasGeometryScene&&!geometryScene.appendSunVsmResidentBounds(proof,sunVsmExpectedGeometryInstances)))return false;
#ifdef AIVERSE_BENCH_TERRA
        if((config.has("terra")||terra.enabled)&&!terra.appendSunVsmResidentBounds(proof,terrainVisible,&device,renderer.sceneWind()))return false;
#endif
        if(!proof.finish(sunVsmEnvelope)||proof.count()>kSunVsmMaxCasters)return false;
        sunVsmSourceInstances=proof.count();sunVsmSourceRefusal.clear();return true;
    }
    bool sunVsmDeviceEligible(const gfx::Device& d)const{
        const auto backend=d.info().backend;
        return !platform::isTouchDevice()&&
            (backend==gfx::Backend::Metal||backend==gfx::Backend::Vulkan)&&
            !gfx::isMobileGpu(d.info().name)&&d.supportsPersistentDepthAtlas()&&
            d.maxFragmentTextureSlots()>(sunVsm.split()?kSunVsmDynamicTableSlot:kSunVsmPageTableSlot);
    }
    void requestBenchSunVsm(gfx::Device& d,bool sourceReady,bool shareLuma=false){
        sunVsmSubmitted=false;sunVsmReason="off";
        if(!sunVsm.enabled())return;
        if(!sourceReady){sunVsmReason="uncertified_source_or_profile";return;}
        if(!sunVsmDeviceEligible(d)){sunVsmReason="unsupported_device";return;}
        // Resident immutable GPU resources, with exact current rigid poses;
        // all instances
        // submitted before culling. Renderer checks the actual primitives,
        // masks, bounds, backend and receiver pass again. Leave conventional
        // shadow fitting untouched for fallback and matched A/B.
        if(!renderer.setSunVsmSourceBounds(sunVsmEnvelope.lo,sunVsmEnvelope.hi)){
            sunVsmReason="source_bounds_refused";return;
        }
        // A matched opaque Luma BVH has no alpha-caster certificate.
        // Both owners share the stricter authored cap and epoch.
        const int jobs=shareLuma?std::min(sunVsm.pageJobs,luma.localShadows.pageJobs):sunVsm.pageJobs;
        sunVsmSubmitted=renderer.requestSunVsmLighting(1,shareLuma?0:1,sunVsm.split(),jobs);
        sunVsmReason=sunVsmSubmitted?"requested":"renderer_refused";
    }
    Json sunVsmReport()const{
        Json j=Json::object();
        j.set("mode",Json::string(sunVsmModeName(sunVsm.mode)));
        j.set("pageJobs",Json::number(int64_t(sunVsm.pageJobs)));
        j.set("requestedSplit",Json::fromBool(sunVsm.split()));
        j.set("sourceInstances",Json::number(int64_t(sunVsmSourceInstances)));
        if(!sunVsmSourceRefusal.empty())j.set("sourceRefusal",Json::string(sunVsmSourceRefusal));
        if(hasGeometryScene&&sunVsmSubmitted){
            j.set("geometryOriginalCaptureAttempts",Json::number(int64_t(geometryScene.stats().sunVsmOriginalInstances)));
            j.set("strataPortableSources",Json::number(int64_t(geometryScene.stats().strataPortableSources)));
        }
        j.set("submitted",Json::fromBool(sunVsmSubmitted));
        const auto& light=renderer.sunVsmLightingStats();
        j.set("admitted",Json::fromBool(sunVsmSubmitted&&light.admitted));
        j.set("reason",Json::string(sunVsmSubmitted?(light.admitted?"binding_ready":"pending_or_fallback"):sunVsmReason));
        if(sunVsmSubmitted){
            j.set("meshDraws",Json::number(int64_t(light.meshDraws)));
            j.set("modelDraws",Json::number(int64_t(light.modelDraws)));
            j.set("pipelineFallbacks",Json::number(int64_t(light.pipelineFallbacks)));
            if(const auto* owner=renderer.sunVsmCasterPages()){
                const auto& s=owner->stats();
                j.set("rosterComplete",Json::fromBool(s.roster.complete));
                j.set("staticCasters",Json::number(int64_t(s.roster.staticCasters)));
                j.set("dynamicCasters",Json::number(int64_t(s.roster.dynamicCasters)));
                j.set("staticDirtyRegions",Json::number(int64_t(s.roster.staticDirtyRegions)));
                j.set("dynamicDirtyRegions",Json::number(int64_t(s.roster.dynamicDirtyRegions)));
                j.set("refusal",Json::number(int64_t(s.refusal)));
                j.set("residentPages",Json::number(int64_t(s.depth.residentPages)));
                j.set("dynamicResidentPages",Json::number(int64_t(s.dynamicDepth.residentPages)));
                j.set("jobsScheduled",Json::number(int64_t(s.depth.jobsScheduled+s.dynamicDepth.jobsScheduled)));
                j.set("requestMisses",Json::number(int64_t(s.depth.requestMisses+s.dynamicDepth.requestMisses)));
                j.set("depthBytesEstimate",Json::number(int64_t(s.depth.depthBytesEstimate+s.dynamicDepth.depthBytesEstimate)));
            }
            if(const auto* feedback=renderer.sunVsmReceiverFeedback()){
                const auto& s=feedback->stats();
                j.set("receiverRequests",Json::number(int64_t(s.receiverRequests)));
                j.set("readbackBytesPerCapture",Json::number(int64_t(s.readbackBytesPerCapture)));
            }
        }
        return j;
    }
    void draw(gfx::Device& d) {
        if(requestedGraphicsTier>=0&&requestedGraphicsTier!=appliedGraphicsTier)applyWalkQuality(requestedGraphicsTier);
        if(done)return;
        stalls.beginDraw();
        if(prewarming)stalls.startupFrame=true;   // under the loading screen: not a walking frame
        else if(firstInteractiveSeconds<0&&walk.enabled&&++interactiveDraws==2){   // the first walking frame was drawn and presented
            firstInteractiveSeconds=secondsSinceProcessStart();
            std::fprintf(stderr,"[startup] first interactive walk frame at +%.2f s since process start\n",firstInteractiveSeconds);
            report.set("firstInteractiveSeconds",Json::number(firstInteractiveSeconds,3));}
        struct EndDraw{Bench& b;gfx::Device& d;~EndDraw(){   // every return path: device-thread shader / pipeline builds of this frame
            const auto now=d.pipelineBuildStats();const auto& was=b.lastPipelineStats;
            const double ms=(now.shaderMs-was.shaderMs)+(now.pipelineMs-was.pipelineMs);
            if(now.shaders!=was.shaders||now.pipelines!=was.pipelines){
                char note[96];std::snprintf(note,sizeof note,"%llu shaders, %llu pipeline variants on the device thread",
                    (unsigned long long)(now.shaders-was.shaders),(unsigned long long)(now.pipelines-was.pipelines));
                b.stalls.add("gpu/pipelineBuild",ms,note);}   // nested: inside the scope that drew / warmed
            b.lastPipelineStats=now;b.stalls.endDraw();}} endDraw{*this,d};
        poll(d);
        gpuPasses.poll(d,stalls,true);
        // Keep the entire forced schedule observable on asynchronous Metal
        // readback as well as synchronous GLES. No duplicate simulation,
        // transition advance or timing row while a capture is outstanding.
        if(!options.nereidGovernorValidation.empty()&&sequencePending){
            if(ownsFrame){d.beginFrame(width,height);d.endFrame();}
            if(sequencePending&&ms(validationCaptureStarted,Clock::now())>30000)
                fail("NEREID validation capture completion timeout");
            return;
        }
        // --walk --capture: hold the start pose for captureFrames walking frames (and until dynamic GI has
        // converged, at most 4x as long), then take the still through the regular capture path and finish.
        if(options.walk&&!options.capture.empty()&&!prewarming&&!splashShowing&&view<int(cameras.size())){
            ++walkCaptureFrames;
            const bool settled=!dynamicGi.enabled||dynamicGi.converged;
            if((walkCaptureFrames>=options.captureFrames&&settled)||walkCaptureFrames>=options.captureFrames*4){
                std::fprintf(stderr,"[capture] walk still after %d frames (dynamic GI %s) at +%.2f s\n",walkCaptureFrames,
                    !dynamicGi.enabled?"off":settled?"converged":"NOT converged: frame limit",secondsSinceProcessStart());
                report.set("walkCaptureFrames",Json::number(int64_t(walkCaptureFrames)));
                report.set("walkCaptureGiConverged",Json::fromBool(settled));
                view=int(cameras.size());
            }
        }
        if(exitAfterLoadFrames>0&&--exitAfterLoadFrames==0){   // AIVERSE_BENCH_EXIT_AFTER_LOAD: a few frames after the warm-up, finish
            std::fprintf(stderr,"[startup] exit after load at +%.2f s\n",secondsSinceProcessStart());view=int(cameras.size());}
        // Match the native three-frame timing queue. Explicit Luma/animated GI
        // synchronization is accounted separately from ordinary submission.
        if(tags.size()>=3){if(ms(lastProgress,Clock::now())>30000)fail("GPU timer completion timeout");else std::this_thread::sleep_for(std::chrono::milliseconds(1));return;}
        const double fixedTourTime=options.benchmarkTour?double(options.previewSeconds)*
            std::clamp(double(frame-options.warmup)/std::max(1,options.samples-1),0.,1.):0.;
        const bool measuring=(options.previewSeconds<=0||options.benchmarkTour)&&view<int(cameras.size())&&frame>=options.warmup&&frame<options.warmup+options.samples;
        const int ci=std::min(view,int(cameras.size())-1);
        // cameras[].timeOfDay: the view starts in that walk.timeOfDay preset (several presets in one run).
        if(frame==0&&view<int(cameras.size())&&view!=timeOfDayView&&!options.walk){
            timeOfDayView=view;const auto& want=cameraTimeOfDay[size_t(view)];
            if(want!=appliedTimeOfDay){
                if(!startState){startState=sceneTimeOfDay();}
                if(want.empty()){applyTimeOfDay(*startState);
                    if(dynamicGi.enabled&&!dynamicGi.setEnvironment(d,startState->gi))std::fprintf(stderr,"time of day: dynamic GI environment rejected\n");
                    renderer.rebakeReflectionProbes();}
                else startTimeOfDay(d,want);
                appliedTimeOfDay=want;
            }
        }
        const auto start=Clock::now();if(ownsFrame)d.beginFrame(width,height);
        stalls.serial=d.frameSerial();
        try {   // streaming residency inside the GPU frame, before any encoding; a new view starts complete
            // A tour streams around its own camera (last frame's pose; the start pose before the first).
            auto streamEye=options.macroReview?reviewCamera.eye():walk.enabled?walkEye:cameras[size_t(ci)].eye();
            if(!walk.enabled&&!tour.shots.empty()){int shot=0;streamEye=haveTourEye?tourEye:tour.sample(options.tourStart,shot).eye();}
            if(frame<2&&view<int(cameras.size()))stalls.startupFrame=true;   // view start: settle, first submissions
            if(vt.ready()){auto scope=stalls.scope("vt.pages");vt.update();}
#ifdef AIVERSE_BENCH_TERRA
            if(terra.enabled){auto scope=stalls.scope("terra.update");
                terra.update(d,streamEye);}   // async: Horizon bakes and forest chunks publish over frames (uploads need frame boundaries)
#endif   // visible pages from last feedback -> disk -> atlas
            if(frame==0&&view<int(cameras.size())&&!streamDuringStartup)streaming.settle(d,renderer,streamEye);
            else streaming.update(d,renderer,streamEye,walk.enabled&&walk.flying);
            bool exhibitsReady=true;
#ifdef __EMSCRIPTEN__
            const auto* exhibitCell=streaming.cells.find("hall-range");
            exhibitsReady=webExhibits.ready(config["webExhibits"],!exhibitCell||exhibitCell->wanted,content.contentRoot);
#endif
            if(!vivid.cell.empty()) {   // VIVID humans follow their cell (VividHumans.h)
                const auto* c=streaming.cells.find(vivid.cell);
                if(!c)throw std::runtime_error("vivid: no streaming cell "+vivid.cell);
                auto scope=stalls.scope("vivid.sync");
                // A walk never blocks on the humans' worker preparation (seconds of MetaHuman package decode): they are
                // published one per frame when ready (the loading screen waits for them first); stills block (complete view).
                vivid.sync(d,exhibitsReady&&c->state!=scene::StreamingCellState::Unloaded,frame==0&&view<int(cameras.size())&&!walk.enabled);
            }
#ifdef AIVERSE_BENCH_RANGE
            {   // hall 6 weapons stream with the hall's cell ("hall-range"); without streaming they load at once
                bool wanted=!streaming.enabled;
                bool hasCell=false;
                for(const auto& c:streaming.cells.cells())if(c.desc.id=="hall-range"){hasCell=true;wanted=wanted||c.wanted;}
                auto scope=stalls.scope("range.stream");
                range.stream(d,exhibitsReady&&(wanted||!hasCell));
            }
#endif
        } catch(const std::exception& e) {fail(e.what());if(ownsFrame)d.endFrame();return;}
        const auto encodeStart=Clock::now();
        try {
            {auto scope=stalls.scope("luma.update");luma.update(d,movingLightTotal()==0);}   // with moving lights: settled in publishMovingLights
            if(animatedGeometry.enabled && (lightingPoseView!=view || lightingPoseFrame!=frame)) {
                lightingPoseView=view;lightingPoseFrame=frame;
                lightingPoseSeconds=options.freezeTime>=0?options.freezeTime:
                    options.benchmarkTour?float(fixedTourTime+options.tourStart):
                    !options.videoDir.empty()?float(std::max(0,frame-options.warmup)/double(options.videoFps)+options.tourStart):
                    options.previewSeconds>0?(previewStart==Clock::time_point{}?float(options.tourStart):float(ms(previewStart,Clock::now())/1000.0+options.tourStart)):
                    float(view<int(cameras.size())?frame:options.warmup+options.samples-1)/60.0f;
                auto scope=stalls.scope("gi.animatedGeometry");
                additions.prepareAnimation(lightingPoseSeconds);
                if(animatedGeometry.update(additions,lightingPoseSeconds)) {
                    dynamicGi.replaceGeometry(d,animatedGeometry.scene,animatedGeometry.revision);
                    luma.replaceGeometry(d,*animatedGeometry.scene,animatedGeometry.revision);
                }
            }
            auto giScope=stalls.scope("gi.update");
            // Walk: until dynamic GI has converged the frame is drawn without it (offline runs wait, as before).
            if(!dynamicGi.update(d,options.macroReview?reviewCamera.eye():walk.enabled?walkEye:cameras[size_t(ci)].eye(),!options.walk)&&!options.walk){if(ownsFrame)d.endFrame();return;}
        } catch(const std::exception& e) {fail(e.what());if(ownsFrame)d.endFrame();return;}
        const uint64_t thisTag=++tag;
        if(options.macroReview)macroHud.requestGpu(d,thisTag);
        bool timed=false;
        if(measuring){
            auto& timing=d.gpuTimingRouter();
            if(!timingSubscriber)timingSubscriber=timing.subscribe();
            timed=timingSubscriber &&
                  timing.request(d,timingSubscriber,thisTag);
            gpuSupported&=timed;
        }
        if(frame==0&&view<int(cameras.size())){screen.reset();macroShadowAnchored=false;if(config.has("macroMode"))post.resetMotionHistory();additions.selectLights(cameras[size_t(ci)].eye());}
        if(options.previewSeconds>0&&frame==options.warmup&&view<int(cameras.size()))previewStart=Clock::now();
        const double previewTime=options.benchmarkTour?fixedTourTime:!options.videoDir.empty()?std::clamp(std::max(0,frame-options.warmup)/double(options.videoFps),0.0,double(options.previewSeconds)):
            previewStart==Clock::time_point{}?0.0:std::clamp(ms(previewStart,Clock::now())/1000.0,0.0,double(options.previewSeconds));
        auto camera=cameras[size_t(ci)];
        camera.yaw+=options.previewSeconds>0?options.motionSpeed*float(previewTime):options.motionYaw*float(frame);
        if(options.macroReview){
            const auto now=Clock::now();
            reviewFly.update(lastReview==Clock::time_point{}?0.:ms(lastReview,now)/1000.);
            lastReview=now;reviewCamera=reviewFly.camera();camera=reviewCamera;
        }
        if(!tour.shots.empty()){
            sampleTourLighting(options.tourStart+previewTime);
            int shot;auto pose=tour.sample(options.tourStart+previewTime,shot);
            pose.zNear=camera.zNear;pose.zFar=camera.zFar;camera=pose;tourEye=camera.eye();haveTourEye=true;
            if(shot!=tourShot && !(tourShot==shot-1 && tour.joinsPrevious(shot))){screen.reset();if(config.has("macroMode"))post.resetMotionHistory();additions.selectLights(camera.eye());}
            tourShot=shot;
        }
        if(walk.enabled){
            const auto now=Clock::now();
            const double dt=lastWalk==Clock::time_point{}?0.0:ms(lastWalk,now)/1000.0;lastWalk=now;
            if(dt>0&&!prewarming)walkFrameMs.push_back(float(dt*1000.0)); // presentation pacing: hitches, not GPU cost
            {auto scope=stalls.scope("walk.timeOfDay");updateTimeOfDay(d,dt);}
            {auto scope=stalls.scope("walk.update");
            auto pose=walk.update(prewarming?0.0:walk.autopilot?1.0/60.0:dt);pose.zNear=camera.zNear;pose.zFar=camera.zFar;camera=pose;walkEye=camera.eye();}
            {auto scope=stalls.scope("walk.switches");updateSwitches(d,dt,camera);}   // light grid / GI records on a toggle
#ifdef AIVERSE_BENCH_RANGE
            {auto scope=stalls.scope("range.update");range.update(float(prewarming?0.0:walk.autopilot?1.0/60.0:dt),camera,walk);}
#endif
            if(walk.autopilotDone&&options.previewSeconds>float(previewTime)+0.05f)options.previewSeconds=float(previewTime)+0.05f; // finish: capture this view
        }
        post.setPhysicalSkyTime(options.freezeTime>=0?options.freezeTime:options.previewSeconds>0?previewTime+options.tourStart:double(frame)/60.0);
        renderer.setLodDiagnosticsEnabled(true);
        // One local sun map: a bounded smaller projection near the ground,
        // with hysteresis within each radius band. Retain the wide map
        // at overview height, rather than enlarging one texel to a blade.
        if(macroShadowRadius>0.f){
            const auto eye=camera.eye();
            const float altitude=std::abs(eye.y-macroShadowGroundY);
            // Give the full shadow map to a centimetre-scale patch only when
            // all four view corners hit nearby terrain. A horizon view keeps
            // its wider map, even with the camera at grass-root height.
            const float detailRadius=macroShadowMinRadius*.12f;
            const float reach=detailRadius*(macroShadowActiveRadius==detailRadius?.68f:.46f);
            const auto forward=normalize(camera.target-eye);
            bool groundClose=forward.y<0.f&&!reviewFly.terrain.triangles.empty();
            // Ground footprint actually seen: eye plus the four corner hits.
            // The local map must contain all of it; a receiver outside the
            // near map is otherwise shaded as fully lit (hard bright
            // parallelograms where the map square meets the ground).
            float3 footLo=eye,footHi=eye;
            if(groundClose){
                const auto right=normalize(cross(forward,float3{0,1,0}));
                const auto up=cross(right,forward);
                const float sy=std::tan(camera.fovY*.5f),sx=sy*float(width)/float(height);
                for(float x:{-sx,sx})for(float y:{-sy,sy}){
                    const auto ray=normalize(forward+right*x+up*y);
                    const float d=reviewFly.terrain.distance(eye,ray,reach);
                    if(d>=reach){groundClose=false;continue;}
                    const auto p=eye+ray*d;
                    footLo={std::min(footLo.x,p.x),std::min(footLo.y,p.y),std::min(footLo.z,p.z)};
                    footHi={std::max(footHi.x,p.x),std::max(footHi.y,p.y),std::max(footHi.z,p.z)};
                }
            }
            const float surfaceRadius=macroShadowMinRadius*.4f;
            const float surfaceReach=surfaceRadius*(macroShadowActiveRadius==surfaceRadius?.88f:.72f);
            const float hit=reviewShadowSurfaces.triangles.empty()?surfaceReach:
                reviewShadowSurfaces.distance(eye,forward,surfaceReach);
            const bool objectClose=!groundClose&&hit<surfaceReach;
            const bool local=groundClose||objectClose;
            const float footHalf=std::max({footHi.x-footLo.x,footHi.y-footLo.y,footHi.z-footLo.z})*.5f;
            const auto anchor=objectClose?eye+forward*hit:groundClose?(footLo+footHi)*.5f:eye;
            float r=objectClose?surfaceRadius:groundClose?detailRadius:std::min(macroShadowRadius,altitude<.07f?macroShadowMinRadius:
                altitude<.18f?macroShadowMinRadius*2.f:macroShadowRadius);
            // Quantize the enlarged radius so it stays stable between frames.
            if(groundClose&&footHalf*1.25f>r)r=std::min(macroShadowMinRadius,detailRadius*std::ceil(footHalf*1.25f/detailRadius));
            const auto outside=[&](float3 p){return std::abs(p.x-macroShadowAnchor.x)>r*.95f||
                std::abs(p.z-macroShadowAnchor.z)>r*.95f||std::abs(p.y-macroShadowAnchor.y)>r*.95f;};
            const bool footprintEscaped=groundClose&&macroShadowAnchored&&(outside(footLo)||outside(footHi)||
                outside({footLo.x,footLo.y,footHi.z})||outside({footHi.x,footLo.y,footLo.z}));
            // A dolly can cross several shadow cells while the subject stays
            // still. Hold the map on the subject for this shot only.
            const bool release=macroShadowReleaseAltitude>0.f&&!local&&altitude>macroShadowReleaseAltitude;
            if(release){
                // Standing eye: the whole-model map, as without macroShadowRadius.
                macroShadowActiveRadius=0.f;macroShadowAnchored=false;
            }else if(macroShadowSubjectSet && !options.walk && !local){
                macroShadowAnchor=macroShadowSubject;
                macroShadowActiveRadius=r;
                macroShadowAnchored=false;
            }else if(!macroShadowAnchored||macroShadowActiveRadius!=r||footprintEscaped||
                std::abs(anchor.x-macroShadowAnchor.x)>r*.45f||
                std::abs(anchor.z-macroShadowAnchor.z)>r*.45f||(local&&std::abs(anchor.y-macroShadowAnchor.y)>r*.45f)){
                const float step=r*.25f;
                macroShadowAnchor={std::round(anchor.x/step)*step,std::round(anchor.y/step)*step,std::round(anchor.z/step)*step};
                macroShadowActiveRadius=r;macroShadowAnchored=true;
            }
            const float ylo=local?macroShadowAnchor.y-r:r<macroShadowRadius?macroShadowGroundY-.20f:model->boundsMin.y-.2f;
            const float yhi=local?macroShadowAnchor.y+r:r<macroShadowRadius?macroShadowGroundY+.35f:model->boundsMax.y+.2f;
            if(release)renderer.setShadowBounds(model->boundsMin,model->boundsMax);
            else renderer.setShadowBounds({macroShadowAnchor.x-r,ylo,macroShadowAnchor.z-r},
                {macroShadowAnchor.x+r,yhi,macroShadowAnchor.z+r});
        }
        if(volumeFadeEnd>volumeFadeStart){
            const float t=std::clamp((camera.eye().y-volumeFadeStart)/(volumeFadeEnd-volumeFadeStart),0.f,1.f);
            auto light=screen.volumetricLight();
            light.density=volumeDensity*(1.f+(volumeAboveScale-1.f)*t*t*(3.f-2.f*t));
            screen.setVolumetricLight(light);
        }
        water.configure(config);
        auto& waterGovernor=waterGovernors[ci];
        const auto targetFps=config.getInt("nereidGovernorFps",0);
        const auto oldFps=waterGovernor.targetFps();
        waterGovernor.setTargetFps(targetFps>=15&&targetFps<=240?int(targetFps):0);
        auto& waterTransition=waterTransitions[ci];
        if(oldFps!=waterGovernor.targetFps())waterTransition.reset();
        // Explicit validation drives the real presentation path without
        // fabricating CPU/GPU timings or requiring a particular device speed.
        const bool waterValidation=!options.nereidGovernorValidation.empty();
        const int validationSample=frame-options.warmup;
        const auto requestedWaterTier=waterValidation?
            (view<int(cameras.size())&&validationSample>=4&&validationSample<20?
                render::NereidWaterTier::Reduced:render::NereidWaterTier::Full):waterGovernor.budget().tier;
        const bool dualRequested=waterValidation?options.nereidGovernorValidation=="dual":config.getBool("nereidReflectionDual",false);
        const auto dualMiB=std::clamp<int64_t>(config.getInt("nereidReflectionDualMaxMiB",16),1,64);
        const uint64_t dualBytes=dualRequested&&(waterValidation||waterGovernor.dualReflectionHeadroom())?uint64_t(dualMiB)*1024u*1024u:0;
        const auto waterBudget=waterTransition.advance(requestedWaterTier,waterValidation||waterGovernor.enabled(),
            waterValidation||config.getBool("nereidReflectionFade",false)||dualRequested,dualBytes);
        const bool waterBudgetSettled=waterTransition.settled();
        const auto waterRevision=waterGovernor.revision();
        const auto waterFilteredMs=waterGovernor.filteredMs();
        water.setWaterBudget(waterBudget);
        water.setDiscGeomorphEnabled(config.getBool("nereidDiscGeomorph",false));
        water.setDiscGpuGeomorphEnabled(config.getBool("nereidDiscGpuGeomorph",false));
        water.setOceanFollowCameraEnabled(config.getBool("nereidOceanFollowCamera",false));
        water.prepare(d,camera.eye());
        const float waterDelta=options.previewSeconds>0&&previousWaterPreviewTime>=0
            ?float(std::max(0.0,previewTime-previousWaterPreviewTime)):1.f/60.f;
        water.updateUnderwater(post,waterDelta);
        previousWaterPreviewTime=previewTime;
        renderer.setPresentationTime(options.freezeTime);
        post.setFixedSamplingSeed(options.freezeTime>=0);
        lodExhibit.apply(renderer,cameraNames[size_t(ci)]);
        if(stalls.trace){char ctx[160];const auto e=camera.eye();
            std::snprintf(ctx,sizeof ctx,"{\"eye\":[%.2f,%.2f,%.2f],\"yaw\":%.3f,\"pitch\":%.3f}",e.x,e.y,e.z,camera.yaw,camera.pitch);stalls.context=ctx;}
        const float sceneSeconds=animatedGeometry.enabled?lightingPoseSeconds:options.freezeTime>=0?options.freezeTime:options.previewSeconds>0?float(previewTime+options.tourStart):float(view<int(cameras.size())?frame:options.warmup+options.samples-1)/60.0f;
        if(sunVsm.enabled())additions.prepareAnimation(sceneSeconds);
        bool terrainVisible=true;
#ifdef AIVERSE_BENCH_TERRA
        terrainVisible=terra.visibleFrom(camera.eye());
#endif
        // Only the immutable primary model has an exact raster/BVH
        // matching-domain certificate for the shared Luma route.
        const bool lumaVsmReady=luma.enabled&&luma.localShadows.certified&&luma.localShadowRequested()&&
            !movingLightTotal()&&!hasGeometryScene&&
            !config.has("models")&&!config.has("terra")&&
            sunVsmSourceEligible(d,terrainVisible,true);
        const bool sunVsmSourceReady=sunVsm.enabled()&&
            (luma.enabled?lumaVsmReady:sunVsmSourceEligible(d,terrainVisible));
        std::optional<Renderer3D::ScopedModelRenderPolicyOverride> sunVsmPolicy;
        if(sunVsmSourceReady&&sunVsmDeviceEligible(d)){
            auto policy=renderer.modelRenderPolicyOverrides();
            policy.multiDraw=policy.gpuAuthored=policy.lod=false;
            sunVsmPolicy.emplace(renderer,policy);
        }
        auto submitScope=stalls.scopePtr("scene.submit");   // beginScene .. draws
        {auto s=stalls.scope("scene.submit/beginScene");
        // HDR-only profile has no initialized screen-lighting wrapper.
        // PRISMA is the canonical temporal owner for the MACRO recipe.
        // Keep the swapchain, HUD and input at display resolution. Only the
        // 3D camera and scene targets use the size negotiated by PRISMA.
        if(!prismaVolumes.volumes.empty())post.applyCameraVolumes(prismaVolumes,camera.eye());
        const auto [rw,rh]=!luma.enabled && post.canonicalTemporalRequested()
            ?post.renderSizeForOutput(width,height):std::pair{width,height};
        renderer.beginScene(options.profile=="hdr"
            ?post.jitteredCamera(camera,rw,rh):screen.jittered(camera,rw,rh),rw,rh);}
        requestBenchSunVsm(d,sunVsmSourceReady,lumaVsmReady);
        if(luma.enabled&&luma.localShadowRequested())
            luma.requestLocalShadows(renderer,sunVsmEnvelope,1,lumaVsmReady,
                sunVsmSubmitted?std::min(sunVsm.pageJobs,luma.localShadows.pageJobs):-1);
        if(!sunVsmSubmitted)sunVsmPolicy.reset();
        renderer.setNereidWaterBudget(waterBudget);
        if(config.has("macroMode"))
            renderer.setMacroAutoDetail(config.getStr("macroMode")=="auto");
        if(config.has("modelWindRig"))modelWindRig.apply(renderer,
            options.freezeTime>=0?double(options.freezeTime):options.previewSeconds>0
                ?previewTime+options.tourStart:double(frame)/60.0);
        if(options.walk&&dynamicGi.enabled&&!dynamicGi.converged&&!dynamicGi.relighting&&!dynamicGi.showWhileConverging)renderer.clearDynamicGiOverlay();
        else if(!dynamicGi.attach(renderer)){fail("dynamicGI receiver admission failed");if(ownsFrame)d.endFrame();return;}
        {auto s=stalls.scope("scene.submit/model");
        ModelDraw md;md.model=model.get();if(mainNodeWorld.size()==model->nodes.size())md.nodeWorld=&mainNodeWorld;
        if(sunVsmSubmitted)md.sunVsmStaticCaster=true;
        renderer.drawModel(md);}
        {auto s=stalls.scope("scene.submit/geometryScene");
        if(hasGeometryScene)geometryScene.draw(renderer);}
        {auto s=stalls.scope("scene.submit/streaming");
        streaming.observeView(camera,float(width)/float(height));streaming.draw(renderer);}
#ifdef AIVERSE_BENCH_TERRA
        {auto s=stalls.scope("scene.submit/terra");terra.draw(renderer,terra.visibleFrom(camera.eye()),&d);}
#endif
        water.draw(renderer);
#ifdef AIVERSE_BENCH_RANGE
        {auto s=stalls.scope("scene.submit/range");
        range.draw(renderer);}
#endif
        lodExhibit.overlay(renderer,camera,width,height);
        {auto s=stalls.scope("scene.submit/additions");
        additions.draw(renderer,sceneSeconds,options.profile!="low" && !luma.enabled);}
        try {auto s=stalls.scope("scene.submit/movingLights");publishMovingLights(d,camera,sceneSeconds);} catch(const std::exception& e){fail(e.what());if(ownsFrame)d.endFrame();return;}
        {auto s=stalls.scope("scene.submit/vivid");
        vivid.draw(renderer,sceneSeconds);}
        submitScope.reset();
        auto renderScope=stalls.scopePtr("render");   // encode: culling, passes, RT, post
        auto pass=output;auto clear=clearColor;pass.clearColor[0]=clear.x;pass.clearColor[1]=clear.y;pass.clearColor[2]=clear.z;
        renderer.setNereidCaptureOnlyDiagnostic(options.nereidCaptureOnly);
        renderer.setNereidRangeCullingEnabled(options.nereidRangeCulling);
        renderer.setNereidRangeBatchingEnabled(options.nereidRangeBatching);
        renderer.setNereidCaptureTransferDisabled(options.nereidCaptureTransferDisabled);
        renderer.setNereidCaptureDemandDisabled(options.nereidCaptureDemandDisabled);
        renderer.render(pass,luma.enabled?static_cast<PostProcess*>(luma.pipeline.get()):options.profile=="full"?static_cast<PostProcess*>(&screen):static_cast<PostProcess*>(&post));
#ifdef AIVERSE_BENCH_RANGE
        range.drawEffects(renderer);   // particles into the open scene pass, before post resolves it
#endif
        renderer.resolvePrisma();
        if(sunVsm.enabled())report.set("sunVsm",sunVsmReport());
        renderScope.reset();
        if(options.macroReview)macroHud.frame(camera,width,height,renderer,post,reviewFly.speed,
            config.getStr("macroMode")=="auto",mainNodeWorld.empty());
        if(walk.enabled&&walkBar.ready) {   // UI after PRISMA: not post-processed, not in the TAA history
            const auto now=Clock::now();walkBar.draw(lastBar==Clock::time_point{}?1.0/60.0:ms(lastBar,now)/1000.0);lastBar=now;
        }
        try {luma.presented();} catch(const std::exception& e){fail(e.what());}
        if(hasGeometryScene&&geometryScene.pendingGpuRetirements()!=0)(void)geometryScene.collectRetired(d);
        if(!measuring&&options.previewSeconds>0)lodExhibit.sample(renderer,hasGeometryScene?std::vector<const render::GeometryScene*>{&geometryScene}:streaming.residentGeometryScenes(),camera.eye(),previewTime);
        if(!report.has("renderSettings")) {
            Json settings=Json::object();settings.set("linearHdr",Json::fromBool(post.linearScene()));
            settings.set("physicalSkyRequested",Json::fromBool(post.physicalSky().enabled));
            auto lodLevels=Json::array();for(auto n:renderer.modelStats().cameraLodNodes)lodLevels.push(Json::number(int64_t(n)));settings.set("cameraLodNodes",lodLevels);settings.set("cameraLodChains",Json::number(int64_t(renderer.modelStats().cameraLodChains)));settings.set("cameraLodBlocked",Json::number(int64_t(renderer.modelStats().cameraLodBlocked)));settings.set("shadowLimitedLod",Json::number(int64_t(renderer.modelStats().cameraShadowLimitedLod)));
            settings.set("nereidSurfaces",Json::number(int64_t(water.configuredSurfaces())));
            settings.set("waterUsesRendererClock",Json::fromBool(water.configuredSurfaces()!=0));
            settings.set("shadows",Json::string(options.profile=="low"?"low":"high"));
            settings.set("shadowResolution",Json::number(int64_t(renderer.shadowMapSize())));settings.set("sunShadowCascadeRadius",Json::number(double(renderer.sunShadowCascadeRadius())));settings.set("sunShadowCascadeSize",Json::number(int64_t(renderer.farShadowMapSize())));
            settings.set("shadowPcfSamples",Json::number(int64_t(options.profile=="low"?4:16)));
            settings.set("materials",Json::string(options.profile=="low"?"medium":"high"));
            settings.set("bloomFxaa",Json::fromBool(options.profile=="hdr"));
            settings.set("gi",Json::string(config.has("probeGI")&&options.profile!="low"?"cached environment probes (fixed geometry / sun direction)":report.has("staticBounceSources")?"baked single diffuse bounce":screen.running()?"screen-space diffuse gather (16 samples)":"hemisphere ambient only"));
            const auto indirectMode=config["probeGI"].getStr("quality","high");
            const bool indirectEnabled=options.profile!="low"&&indirectMode!="off"&&(config.has("probeGI")||config.has("staticPointBounce"));
            settings.set("probeGIQuality",Json::string(indirectEnabled?indirectMode:"off"));
            settings.set("probeGIBounces",Json::number(int64_t(indirectEnabled?config["probeGI"]["bounces"].toDouble(1):0)));
            settings.set("probeGIProbesPerPixel",Json::number(int64_t(indirectEnabled?(indirectMode=="mobile"?4:8):0)));
            settings.set("probeGIVisibilityTaps",Json::number(int64_t(indirectEnabled?4:0)));
            settings.set("probeGIMaxProbeEvaluations",Json::number(int64_t(indirectEnabled?8:0)));
            if(config.has("probeGI")&&!indirectEnabled)settings.set("gi",Json::string("probe GI disabled"));
            if(dynamicGi.enabled)settings.set("gi",Json::string(dynamicGi.useGpu?"bounded compute one-bounce GI":"budgeted CPU one-bounce GI"));
            settings.set("taa",Json::fromBool(screen.running()));
            settings.set("volumetricLight",Json::fromBool(screen.running()&&screen.volumetricLight().enabled));
            settings.set("bloom",Json::fromBool(options.profile=="hdr"||options.profile=="full"));
            settings.set("animationStepSeconds",Json::number(1.0/60.0));
            settings.set("lightAttenuation",Json::string(renderer.lights.staticPointLightsActive()?"3D finite-radius attenuation / (1 + distance squared); linear RGB; unshadowed":"RTS finite-radius approximation; not photometric glTF"));
            settings.set("staticPointLightGrid",Json::fromBool(renderer.lights.staticPointLightsActive()));
            settings.set("pointLightBudget",Json::number(int64_t(options.profile=="low"?0:renderer.lights.staticPointLightsActive()?additions.lights.size():std::min(additions.lights.size(),LightSystem::kMaxLights))));settings.set("rayTracing",Json::fromBool(renderer.rayTracingSceneEnabled()));
            settings.set("opaqueSceneCapture",Json::fromBool(renderer.ssrActive()));settings.set("ssr",Json::fromBool(renderer.ssrActive() && renderer.traceActive()));settings.set("dynamicResolution",Json::fromBool(post.stats().adaptiveResolution));
            settings.set("modelOptimization",config["modelOptimization"]);
            settings.set("validationMotionYawPerFrame",Json::number(double(options.motionYaw),8));
            settings.set("validationFreezeTime",Json::number(double(options.freezeTime)));
            settings.set("validationSequenceCapture",Json::fromBool(!options.captureSequence.empty()));
            settings.set("nereidGovernorValidation",Json::string(options.nereidGovernorValidation));
            settings.set("tourStart",Json::number(double(options.tourStart)));
            settings.set("previewSeconds",Json::number(double(options.previewSeconds)));
            settings.set("previewMotionRadiansPerSecond",Json::number(double(options.motionSpeed)));
            report.set("renderSettings",settings);
        }
        const auto encodeEnd=Clock::now();
        // --capture-each <dir>: the last sample of every view to <dir>/<index>-<camera name>.ppm (one launch, many stills).
        if(measuring&&!options.captureEach.empty()&&frame==options.warmup+options.samples-1&&!eachPending) {
            eachPending=true;
            std::string name=cameraNames[size_t(ci)];for(char& c:name)if(!std::isalnum(static_cast<unsigned char>(c))&&c!='-'&&c!='_')c='_';
            const auto path=std::filesystem::path(options.captureEach)/(std::to_string(ci)+"-"+name+".ppm");
            auto cb=[this,path](int w,int h,std::vector<uint8_t> px){
                if(w!=width||h!=height||px.size()!=size_t(w*h*4)){fail("invalid capture");return;}
                std::ofstream file(path,std::ios::binary);file<<"P6\n"<<w<<" "<<h<<"\n255\n";
                for(size_t i=0;i<px.size();i+=4)file.write(reinterpret_cast<const char*>(px.data()+i),3);
                if(!file)fail("cannot write capture");
                eachPending=false;
            };
            if(readOutput)readOutput(cb);else d.captureNextFrame(cb);
        }
        int waterValidationCapture=-1;
        if(measuring&&!options.captureSequence.empty()&&!sequencePending&&sequenceCaptures<sequenceCaptureLimit()) {
            if(waterValidation){
                if(sequenceCaptures!=validationSample){fail("NEREID validation capture/sample mismatch");d.endPass();if(ownsFrame)d.endFrame();return;}
                waterValidationCapture=sequenceCaptures;
                validationCaptureStarted=Clock::now();
            }
            sequencePending=true;
            const auto path=std::filesystem::path(options.captureSequence)/(std::to_string(ci)+"-"+std::to_string(sequenceCaptures)+".ppm");
            auto cb=[this,path](int w,int h,std::vector<uint8_t> px){
                if(w!=width||h!=height||px.size()!=size_t(w*h*4)){fail("invalid sequence capture");return;}
                std::ofstream file(path,std::ios::binary);file<<"P6\n"<<w<<" "<<h<<"\n255\n";
                for(size_t i=0;i<px.size();i+=4)file.write(reinterpret_cast<const char*>(px.data()+i),3);
                if(!file){sequencePending=false;fail("cannot write sequence capture");return;}
                sequencePending=false;++sequenceCaptures;
            };
            if(readOutput)readOutput(cb);
            else if(waterValidation&&d.info().backend==gfx::Backend::Metal){
                // Metal may delay a drawable capture. Prove that the actual
                // GPU frame matches the logical sample, never relabel it.
                const uint64_t submittedSerial=d.frameSerial();
                d.captureNextFrameTagged([this,cb,submittedSerial](uint64_t serial,int w,int h,std::vector<uint8_t> px){
                    if(!submittedSerial||serial!=submittedSerial){
                        sequencePending=false;fail("NEREID validation captured wrong GPU frame");return;
                    }
                    cb(w,h,std::move(px));
                });
            }else d.captureNextFrame(cb);
        }
        // --video: frame N is read back once; the clock holds at N (re-rendered, TAA keeps converging) until it is on disk.
        if(!options.videoDir.empty()&&view<int(cameras.size())&&frame>=options.warmup&&!sequencePending&&videoFrames==frame-options.warmup) {
            sequencePending=true;
            char name[32];std::snprintf(name,sizeof name,"frame_%06d.ppm",videoFrames);
            const auto path=std::filesystem::path(options.videoDir)/name;
            auto cb=[this,path](int w,int h,std::vector<uint8_t> px){
                if(w!=width||h!=height||px.size()!=size_t(w*h*4)){fail("invalid video frame");return;}
                std::ofstream file(path,std::ios::binary);file<<"P6\n"<<w<<" "<<h<<"\n255\n";
                for(size_t i=0;i<px.size();i+=4)file.write(reinterpret_cast<const char*>(px.data()+i),3);
                if(!file)fail("cannot write video frame");
                sequencePending=false;++videoFrames;
            };
            if(readOutput)readOutput(cb);else d.captureNextFrame(cb);
        }
        if(view>=int(cameras.size())&&!captureRequested&&!options.capture.empty()) {
            captureRequested=true;
            Json effects=Json::array();
            if(const auto* status=post.effectReport(post.viewId()))for(const auto& effect:status->effects){
                Json state=Json::object();state.set("type",Json::string(prismaType(effect.type).id));
                state.set("requested",Json::fromBool(effect.requested));state.set("encoded",Json::fromBool(effect.encoded));
                state.set("reason",Json::string(effect.reason));effects.push(state);
            }
            report.set("capturedPrismaEffects",effects);
            report.set("cameraUnderwater",Json::fromBool(water.underwater().submerged));
            report.set("underwaterBlend",Json::number(double(post.underwater().blend)));
            auto cb=[this](int w,int h,std::vector<uint8_t> px){
                if(w!=(drawableCaptureWidth?drawableCaptureWidth:width)||h!=(drawableCaptureHeight?drawableCaptureHeight:height)||
                   px.size()!=size_t(w)*size_t(h)*4){fail("invalid capture");return;}
                std::ofstream f(options.capture,std::ios::binary);f<<"P6\n"<<w<<" "<<h<<"\n255\n";
                for(size_t i=0;i<px.size();i+=4)f.write(reinterpret_cast<const char*>(px.data()+i),3);
                captured=bool(f);if(!captured)fail("cannot write capture");
            };
            if(readOutput)readOutput(cb);else d.captureNextFrame(cb);
        }
        d.endPass();if(ownsFrame)d.endFrame();const auto end=Clock::now();
        // Platform::run owns begin/endFrame in the normal desktop/mobile
        // host. Its callback still submits a real frame. CPU wall evidence
        // covers Bench::draw, excluding platform presentation in that route.
        const bool waterPreview=options.previewSeconds>0&&!options.benchmarkTour&&
            frame>=options.warmup&&view<int(cameras.size());
        const auto waterOwner=ownsFrame?render::NereidWaterFrameOwner::Local:
            (platformFrameActive?render::NereidWaterFrameOwner::Platform:render::NereidWaterFrameOwner::Unknown);
        bool waterEvidenceSubmitted=false;
        if(render::nereidWaterEvidenceEligible(waterOwner,measuring,waterPreview,prewarming,
            waterValidation,!options.videoDir.empty(),waterGovernor.enabled(),waterBudgetSettled)){
            render::NereidWaterFrameSample sample{thisTag,waterRevision,ms(start,end),-1.0,water.scene().drawStats().draws!=0};
            waterEvidenceSubmitted=waterGovernorPending.submit(ci,sample,timed,[this](int camera,render::NereidWaterFrameSample s){
                consumeWaterGovernorSample(camera,s);
            });
        }
        if(measuring){
            Json r=Json::object();r.set("camera",Json::string(cameraNames[size_t(ci)]));r.set("sample",Json::number(int64_t(frame-options.warmup)));
            r.set("cpuEncodeMs",Json::number(ms(encodeStart,encodeEnd),6));r.set("cpuFrameMs",Json::number(ms(start,end),6));
            r.set("gpuMs",Json());r.set("drawCalls",Json::number(int64_t(renderer.drawCalls())));
            // Renderer3D section timings are CPU wall time for encoding,
            // including driver stalls, never per-pass GPU elapsed time.
            // Absent sections remain null (e.g. no capture or SSR replay).
            const auto sectionMs=[&](const char* name) {
                double total=0; bool found=false;
                for(const auto& part:renderer.renderSections())
                    if(std::strcmp(part.name,name)==0){total+=part.ms;found=true;}
                return found?Json::number(total,6):Json();
            };
            r.set("opaqueSceneCapture",Json::fromBool(renderer.ssrActive()));
            const auto rippleAtlas=renderer.nereidRippleAtlasStats();
            r.set("nereidRippleAtlasRequested",Json::fromBool(rippleAtlas.requested));
            r.set("nereidRippleAtlasActive",Json::fromBool(rippleAtlas.active));
            r.set("nereidRippleAtlasFallback",Json::fromBool(rippleAtlas.fallback));
            r.set("nereidRippleAtlasEvents",Json::number(int64_t(rippleAtlas.events)));
            r.set("nereidRippleAtlasUniquePackets",Json::number(int64_t(rippleAtlas.uniquePackets)));
            r.set("nereidRippleAtlasDraws",Json::number(int64_t(rippleAtlas.draws)));
            r.set("nereidRippleAtlasTextureBytes",Json::number(int64_t(rippleAtlas.textureBytes)));
            r.set("nereidRippleAtlasResidentBytes",Json::number(int64_t(rippleAtlas.residentBytes)));
            r.set("nereidRippleAtlasAllocations",Json::number(int64_t(rippleAtlas.allocations)));
            r.set("nereidRippleAtlasReuses",Json::number(int64_t(rippleAtlas.reuses)));
            r.set("nereidRippleAtlasUnchangedHits",Json::number(int64_t(rippleAtlas.unchangedHits)));
            r.set("nereidRippleAtlasUploadRegions",Json::number(int64_t(rippleAtlas.uploadRegions)));
            r.set("nereidRippleAtlasPoolBusy",Json::number(int64_t(rippleAtlas.poolBusy)));
            r.set("nereidRippleAtlasUploadFailures",Json::number(int64_t(rippleAtlas.uploadFailures)));
            r.set("nereidRippleGpuCullRequested",Json::fromBool(rippleAtlas.gpuCullRequested));
            r.set("nereidRippleGpuCullEncoded",Json::fromBool(rippleAtlas.gpuCullEncoded));
            r.set("nereidRippleGpuCullFallback",Json::fromBool(rippleAtlas.gpuCullFallback));
            r.set("nereidRippleGpuCullRows",Json::number(int64_t(rippleAtlas.gpuCullRows)));
            r.set("nereidRippleGpuCullCertifiedRows",Json::number(int64_t(rippleAtlas.gpuCullCertifiedRows)));
            r.set("nereidRippleGpuCullInputBytes",Json::number(int64_t(rippleAtlas.gpuCullInputBytes)));
            r.set("nereidRippleGpuCullResidentBytes",Json::number(int64_t(rippleAtlas.gpuCullResidentBytes)));
            r.set("nereidRippleGpuSelectionRequested",Json::fromBool(rippleAtlas.gpuSelectionRequested));
            r.set("nereidRippleGpuSelectionEncoded",Json::fromBool(rippleAtlas.gpuSelectionEncoded));
            r.set("nereidRippleGpuSelectionFallback",Json::fromBool(rippleAtlas.gpuSelectionFallback));
            r.set("nereidRippleGpuSelectionRows",Json::number(int64_t(rippleAtlas.gpuSelectionRows)));
            r.set("nereidRippleGpuSelectionEvents",Json::number(int64_t(rippleAtlas.gpuSelectionEvents)));
            r.set("nereidRippleGpuSelectionDraws",Json::number(int64_t(rippleAtlas.gpuSelectionDraws)));
            r.set("nereidRippleGpuSelectionUploadBytes",Json::number(int64_t(rippleAtlas.gpuSelectionUploadBytes)));
            r.set("nereidRippleCpuDeferredPackets",Json::number(int64_t(rippleAtlas.cpuDeferredPackets)));
            r.set("nereidRippleCpuFallbackPackets",Json::number(int64_t(rippleAtlas.cpuFallbackPackets)));
            r.set("nereidRippleSchedulerMode",Json::string(rippleSchedulerModeName(rippleAtlas.schedulerMode)));
            r.set("nereidRippleSchedulerReason",Json::string(rippleSchedulerReasonName(rippleAtlas.scheduler.reason)));
            r.set("nereidRippleSchedulerGpu",Json::fromBool(rippleAtlas.scheduler.gpu));
            r.set("nereidRippleSchedulerUniqueQueries",Json::number(int64_t(rippleAtlas.schedulerUniqueQueries)));
            r.set("nereidRippleSchedulerEligibleRows",Json::number(int64_t(rippleAtlas.schedulerEligibleRows)));
            r.set("nereidRippleSchedulerDispatchRows",Json::number(int64_t(rippleAtlas.schedulerDispatchRows)));
            r.set("nereidRippleSchedulerCandidatePairs",Json::number(int64_t(rippleAtlas.scheduler.candidatePairs)));
            r.set("nereidRippleSchedulerEstimatedBytes",Json::number(int64_t(rippleAtlas.scheduler.uploadBytes)));
            const auto& wb=renderer.nereidWaterGovernorBudget();
            r.set("nereidGovernorFps",Json::number(int64_t(waterGovernor.targetFps())));
            r.set("nereidGovernorValidationForced",Json::fromBool(waterValidation));r.set("nereidDualWarmHoldFrames",Json::number(int64_t(dualWarmHold)));
            r.set("nereidGovernorEvidenceSubmitted",Json::fromBool(waterEvidenceSubmitted));
            r.set("nereidGovernorFrameOwner",Json::string(ownsFrame?"local":platformFrameActive?"platform":"unknown"));
            if(waterValidationCapture>=0)r.set("nereidValidationCaptureIndex",Json::number(int64_t(waterValidationCapture)));
            r.set("nereidGovernorTier",Json::number(int64_t(wb.tier)));
            r.set("nereidGovernorSettled",Json::fromBool(waterBudgetSettled));
            r.set("nereidGovernorMarker",Json::number(double(render::nereidWaterMarker(wb)),8));
            r.set("nereidGovernorGeometryScale",Json::number(double(wb.lodDistanceScale)));
            r.set("nereidGovernorFootprintScale",Json::number(double(wb.footprintScale)));
            r.set("nereidGovernorRippleBudget",Json::number(int64_t(wb.distantRippleBudget)));
            r.set("nereidGovernorRippleCapacity",Json::number(double(wb.distantRippleCapacity),6));
            r.set("nereidGovernorReflectionDivisor",Json::number(int64_t(wb.reflectionDivisor)));
            r.set("nereidGovernorReflectionWeight",Json::number(double(wb.reflectionWeight),6));
            r.set("nereidReflectionDualRequested",Json::fromBool(wb.reflectionSecondaryDivisor!=0));
            r.set("nereidReflectionDualEncoded",Json::fromBool(renderer.lights.stats().nereidDualReflection));
            r.set("nereidReflectionDualPairBytes",Json::number(int64_t(renderer.lights.stats().nereidReflectionPairBytes)));
            r.set("nereidReflectionDualSecondaryWeight",Json::number(double(wb.reflectionSecondaryWeight),6));
            r.set("nereidGovernorReflectionActualWidth",Json::number(int64_t(renderer.lights.stats().reflW)));
            r.set("nereidGovernorReflectionActualHeight",Json::number(int64_t(renderer.lights.stats().reflH)));
            r.set("nereidReflectionEncoded",Json::fromBool(renderer.lights.stats().reflection));
            r.set("nereidReflectionPromoted",Json::fromBool(renderer.lights.stats().nereidReflectionPromoted));
            r.set("nereidReflectionSecondaryWidth",Json::number(int64_t(renderer.lights.stats().nereidSecondaryW)));
            r.set("nereidReflectionSecondaryHeight",Json::number(int64_t(renderer.lights.stats().nereidSecondaryH)));
            r.set("nereidGovernorFilteredMs",Json::number(waterFilteredMs));
            r.set("nereidRippleFeedbackEnabled",Json::fromBool(rippleAtlas.feedbackEnabled));
            r.set("nereidRippleFeedbackCpuSamples",Json::number(int64_t(rippleAtlas.feedbackCpuSamples)));
            r.set("nereidRippleFeedbackGpuSamples",Json::number(int64_t(rippleAtlas.feedbackGpuSamples)));
            r.set("nereidRippleFeedbackPending",Json::number(int64_t(rippleAtlas.feedbackPending)));
            if(rippleAtlas.feedbackCpuSamples)r.set("nereidRippleFeedbackCpuMs",Json::number(rippleAtlas.feedbackCpuMs));
            if(rippleAtlas.feedbackGpuSamples)r.set("nereidRippleFeedbackGpuCostMs",Json::number(rippleAtlas.feedbackGpuCostMs));
            if(RippleSchedulerLoad::known(rippleAtlas.schedulerLoad.cpu))
                r.set("nereidRippleSchedulerCpuLoad",Json::number(double(rippleAtlas.schedulerLoad.cpu)));
            if(RippleSchedulerLoad::known(rippleAtlas.schedulerLoad.gpu))
                r.set("nereidRippleSchedulerGpuLoad",Json::number(double(rippleAtlas.schedulerLoad.gpu)));
            r.set("nereidRippleAtlasUniformBytes",Json::number(int64_t(rippleAtlas.uniformBytes)));
            r.set("nereidRippleAtlasLegacyUniformBytes",Json::number(int64_t(rippleAtlas.legacyUniformBytes)));
            const auto captureTransfer=renderer.nereidCaptureTransferStats();
            r.set("nereidCaptureOptMode",Json::string(nereidWaveLodModeName(renderer.nereidCaptureDecision().mode)));
            r.set("nereidCaptureOptReason",Json::string(nereidWaveLodReasonName(renderer.nereidCaptureDecision().reason)));
            r.set("nereidCaptureOptEligible",Json::fromBool(captureTransfer.eligible));
            r.set("nereidCaptureTransferAttempted",Json::fromBool(captureTransfer.attempted));
            r.set("nereidCaptureNativeCopied",Json::fromBool(captureTransfer.nativeCopied));
            r.set("nereidCaptureShaderRestored",Json::fromBool(captureTransfer.shaderRestored));
            r.set("nereidCaptureWidth",Json::number(int64_t(captureTransfer.width)));
            r.set("nereidCaptureHeight",Json::number(int64_t(captureTransfer.height)));
            r.set("sceneCaptureCacheHit",Json::fromBool(captureTransfer.cacheHit));
            r.set("sceneCaptureCacheAllocated",Json::fromBool(captureTransfer.cacheAllocated));
            r.set("sceneCaptureCacheAllocationFailed",Json::fromBool(captureTransfer.cacheAllocationFailed));
            r.set("sceneCaptureCacheEvicted",Json::number(int64_t(captureTransfer.cacheEvicted)));
            r.set("sceneCaptureCacheLiveEntries",Json::number(int64_t(captureTransfer.cacheLiveEntries)));
            r.set("sceneCaptureCacheEstimatedBytes",Json::number(double(captureTransfer.cacheEstimatedBytes)));
            r.set("sceneCaptureCacheBudgetBytes",Json::number(double(captureTransfer.cacheBudgetBytes)));
            r.set("sceneCaptureCacheOverBudget",Json::fromBool(captureTransfer.cacheOverBudget));
            r.set("nereidCaptureRejectedDemandRanges",Json::number(int64_t(captureTransfer.rejectedDemandRanges)));
            r.set("nereidCaptureOnlyDiagnostic",Json::fromBool(options.nereidCaptureOnly));
            const auto waterControl=renderer.nereidCaptureControlStats();
            r.set("nereidTranslucentDrawn",Json::number(int64_t(waterControl.drawn)));
            r.set("nereidTranslucentSkipped",Json::number(int64_t(waterControl.skipped)));
            r.set("nereidTranslucentCulled",Json::number(int64_t(waterControl.culled)));
            r.set("nereidTranslucentEncodedDraws",Json::number(int64_t(waterControl.encodedDraws)));
            r.set("nereidTranslucentEncodedTriangles",Json::number(int64_t(waterControl.encodedTriangles)));
            r.set("nereidRangeBatchingEnabled",Json::fromBool(options.nereidRangeBatching));
            r.set("nereidWaveLodProgramActive",Json::fromBool(renderer.nereidWaveLodActive()));
            r.set("nereidWaveLodMode",Json::string(nereidWaveLodModeName(renderer.nereidWaveLodDecision().mode)));
            r.set("nereidWaveLodRequested",Json::fromBool(renderer.nereidWaveLodDecision().requestProgram));
            r.set("nereidWaveLodReason",Json::string(nereidWaveLodReasonName(renderer.nereidWaveLodDecision().reason)));
            r.set("nereidWaveLodStatus",Json::string(renderer.nereidWaveLodStatusName()));
            r.set("nereidOpticsLodProgramActive",Json::fromBool(renderer.nereidOpticsLodActive()));
            r.set("nereidOpticsLodMode",Json::string(nereidWaveLodModeName(renderer.nereidOpticsLodDecision().mode)));
            r.set("nereidOpticsLodRequested",Json::fromBool(renderer.nereidOpticsLodDecision().requestProgram));
            r.set("nereidOpticsLodReason",Json::string(nereidWaveLodReasonName(renderer.nereidOpticsLodDecision().reason)));
            r.set("nereidOpticsLodStatus",Json::string(renderer.nereidOpticsLodStatusName()));
            r.set("cpuCaptureBeginMs",sectionMs("main.captureBegin"));
            r.set("cpuCaptureReplayMs",sectionMs("main.captureReplay"));
            r.set("cpuCaptureRestoreMs",sectionMs("main.captureRestore"));
            r.set("cpuCaptureSsrModelsMs",sectionMs("main.captureSsrModels"));
            r.set("cpuOpaqueMeshesMs",sectionMs("main.opaqueMeshes"));
            r.set("cpuTransparentMeshesMs",sectionMs("main.transparentMeshes"));
            if(config.has("macroMode")){
                const auto& tiers=renderer.macroDetailDraws();
                Json detail=Json::array();
                for(auto n:tiers)detail.push(Json::number(int64_t(n)));
                r.set("macroDetailDraws",detail); // base, macro1, macro2, macro3
                Json refusals=Json::object();
                for(const auto& [why,n]:renderer.macroRefusals())refusals.set(why,Json::number(int64_t(n)));
                r.set("macroRefusals",refusals);
                Json thin=Json::array(),granular=Json::array(),windTiers=Json::array();
                for(auto n:renderer.macroThinDetailDraws())thin.push(Json::number(int64_t(n)));
                for(auto n:renderer.macroGranularDetailDraws())granular.push(Json::number(int64_t(n)));
                for(auto n:renderer.macroWindDetailDraws())windTiers.push(Json::number(int64_t(n)));
                r.set("macroThinDetailDraws",thin);r.set("macroGranularDetailDraws",granular);
                r.set("macroWindDetailDraws",windTiers);
                r.set("macroAutoDetail",Json::fromBool(renderer.macroAutoDetail()));
                r.set("shadowWorldTexelMetres",Json::number(renderer.shadowWorldTexelMetres(),9));
                r.set("macroShadowActiveRadius",Json::number(macroShadowActiveRadius,6));
                r.set("physicalSkyEncoded",Json::fromBool(post.stats().physicalSkyEncoded));
                r.set("macroDynamicGiBound",Json::fromBool(renderer.dynamicGiOverlayEnabled()));
                r.set("windRigEnabled",Json::fromBool(renderer.sceneWind().enabled()&&modelWindRig.enabled));
                r.set("focusedRibbons",Json::number(int64_t(additions.focusedRibbons)));
                r.set("renderWidth",Json::number(int64_t(post.stats().width)));
                r.set("renderHeight",Json::number(int64_t(post.stats().height)));
                r.set("outputWidth",Json::number(int64_t(post.stats().outputWidth)));
                r.set("outputHeight",Json::number(int64_t(post.stats().outputHeight)));
                r.set("temporalUpscaled",Json::fromBool(post.stats().temporalUpscaled));
                r.set("temporalResolved",Json::fromBool(post.stats().temporalResolved));
                r.set("macroFocusEncoded",Json::fromBool(post.stats().macroFocusEncoded));
                r.set("macroFocusMeterEncoded",Json::fromBool(post.stats().macroFocusMeterEncoded));
                r.set("macroFocusTier",Json::number(int64_t(post.stats().macroFocusTier)));
                r.set("macroFocusReferenceRadiusPixels",Json::number(post.stats().macroFocusReferenceRadiusPixels,6));
                r.set("macroFocusReferenceDistanceMetres",Json::number(post.stats().macroFocusReferenceDistanceMetres,8));
                r.set("macroModelError",Json::string(renderer.modelError()));
            }
            const auto& stats=renderer.modelStats();
            r.set("submittedModelTriangles",Json::number(int64_t(stats.triangles)));
            r.set("cameraModelTriangles",Json::number(int64_t(renderer.profile().cameraModelTriangles)));
            r.set("sunShadowModelTriangles",Json::number(int64_t(renderer.profile().triangles[0])));
            if(sunVsm.enabled())r.set("sunVsm",sunVsmReport());
            Json cameraLods=Json::array();for(auto n:stats.cameraLodNodes)cameraLods.push(Json::number(int64_t(n)));r.set("cameraLodNodes",cameraLods);
            r.set("rigidHeroTriangles",Json::number(int64_t(stats.rigidHeroTriangles)));
            r.set("rigidHeroDenials",Json::number(int64_t(stats.rigidHeroDenials)));
            r.set("cameraShadowLimitedLod",Json::number(int64_t(stats.cameraShadowLimitedLod)));
            r.set("culledModelNodes",Json::number(int64_t(stats.culledNodes)));
            r.set("mdiSubmissions",Json::number(int64_t(stats.multiDrawSubmissions)));
            r.set("mdiCommands",Json::number(int64_t(stats.indirectCommands)));
            r.set("instancedModelDraws",Json::number(int64_t(stats.instancedDraws)));
            Json lods=Json::array();for(auto n:stats.lodNodes)lods.push(Json::number(int64_t(n)));r.set("modelLodNodes",lods);
            if(lodExhibit.enabled)r.set("lodExhibit",lodExhibit.frame(renderer,hasGeometryScene?std::vector<const render::GeometryScene*>{&geometryScene}:streaming.residentGeometryScenes()));
            r.set("postPasses",Json::number(int64_t(post.stats().passes+screen.passCount())));
            if(!renderer.planarMirrors().empty()) {
                const auto& pm=renderer.planarMirrorStats();
                r.set("planarMirrorActive",pm.active>=0?Json::string(renderer.planarMirrors()[size_t(pm.active)].id):Json());
                r.set("planarMirrorCandidates",Json::number(int64_t(pm.candidates)));
                r.set("planarMirrorPixels",Json::number(int64_t(pm.width)*pm.height));
                r.set("planarMirrorCpuMs",Json::number(double(pm.ms),4));
            }
            if(!renderer.reflectionProbes().empty()) {
                const auto& ps=renderer.reflectionProbeStats();
                r.set("reflectionProbesBaked",Json::number(int64_t(ps.baked)));
                r.set("reflectionProbesActive",Json::number(int64_t(ps.active)));
                r.set("reflectionProbeBakes",Json::number(int64_t(ps.bakes)));
                r.set("reflectionProbeBakeMs",Json::number(double(ps.lastBakeMs),3));
                if(!ps.error.empty())r.set("reflectionProbeError",Json::string(ps.error));
            }
            if(water.configuredSurfaces()) {
                const auto& wd=water.scene().drawStats();const auto& ws=water.scene().stats();
                r.set("nereidWaterDraws",Json::number(int64_t(wd.draws)));
                r.set("nereidWaterTriangles",Json::number(int64_t(wd.triangles)));
                r.set("nereidRippleQueries",Json::number(int64_t(wd.rippleQueries)));
                r.set("nereidRippleDeferredQueries",Json::number(int64_t(wd.rippleDeferredQueries)));
                r.set("nereidRippleInspected",Json::number(int64_t(wd.rippleInspected)));
                r.set("nereidRippleCandidates",Json::number(int64_t(wd.rippleCandidates)));
                r.set("nereidRippleSelected",Json::number(int64_t(wd.rippleSelected)));
                r.set("nereidRippleIndexedQueries",Json::number(int64_t(wd.rippleIndexedQueries)));
                r.set("nereidRippleIndexRebuilds",Json::number(int64_t(wd.rippleIndexRebuilds)));
                r.set("nereidWaterResident",Json::number(int64_t(ws.resident)));
                r.set("nereidWaterUploads",Json::number(int64_t(ws.uploadsAttempted)));
                r.set("nereidDiscGeomorphUploads",Json::number(int64_t(ws.discGeomorphUploads)));
                r.set("nereidDiscGpuMorphSteps",Json::number(int64_t(ws.discGpuMorphSteps)));
                r.set("nereidOceanFollowResidents",Json::number(int64_t(ws.oceanFollowResidents)));
                r.set("nereidOceanFollowMeshUploads",Json::number(int64_t(ws.oceanFollowMeshUploads)));
            }
            if(options.benchmarkTour){
                Json eye=Json::array();
                const auto position=camera.eye();
                for(float value:{position.x,position.y,position.z})eye.push(Json::number(value,8));
                r.set("tourEye",eye);r.set("tourSeconds",Json::number(previewTime+options.tourStart,6));
            }
            if(timed)tags.emplace(thisTag,rows.size());
            rows.push(std::move(r));
        }
        if(view<int(cameras.size())) {
            // Dual water validation: the last warmup frame repeats (at most 600 times) until the dual
            // fresh-reflection pipeline is compiled, so the measured transition never sees a
            // first-use compile; the device's own warm-up cost stays visible in the report.
            const bool holdForDual=options.nereidGovernorValidation=="dual"&&frame==options.warmup-1&&
                !renderer.nereidDualReflectionWarm()&&dualWarmHold<600;
            if(holdForDual)++dualWarmHold;
            else if(options.videoDir.empty()||frame<options.warmup||videoFrames>frame-options.warmup)++frame;
            if(options.previewSeconds>0&&!options.benchmarkTour ? previewTime>=options.previewSeconds : frame==options.warmup+options.samples){++view;frame=0;}
        }
        else if((tags.empty()&&(options.capture.empty()||captured)&&!eachPending)||++drain>120) {
            if(!tags.empty()||(!options.capture.empty()&&!captured))fail("GPU/capture completion timeout");else done=true;
        }
        if(!renderer.modelError().empty())fail(renderer.modelError());
        if(!screen.lastError().empty())fail(screen.lastError());
        if(!post.lastError().empty())fail(post.lastError());
    }
    void shutdown(gfx::Device& d) {
        initState.reset();
        if(vtArchive.valid())report.set("virtualTexturePages",Json::number(int64_t(vt.stagedPages())));
        vt.shutdown();
        for(auto t:mirrorMasks)d.destroyTexture(t);
        mirrorMasks.clear();
#ifdef AIVERSE_BENCH_TERRA
        terra.release(d);
#endif   // closed while loading: joins the worker steps before their inputs go away
        if(options.macroReview){reviewFly.clear();platform::setPointerLock(false);}
        if(!options.captureSequence.empty()&&(sequenceCaptures!=sequenceCaptureLimit()||sequencePending))fail("incomplete validation sequence; increase samples");
        if(!options.captureSequence.empty()||!options.videoDir.empty())d.setScreenReadable(false);
        if(!options.videoDir.empty())report.set("videoFrames",Json::number(int64_t(videoFrames)));
        poll(d);
        if(timingSubscriber) {
            d.gpuTimingRouter().unsubscribe(timingSubscriber);
            timingSubscriber=0;
        }
        reportRayTracing(d);
        if(animatedGeometry.scene)report.set("lightingSnapshotTriangles",Json::number(int64_t(animatedGeometry.scene->triangleCount())));
        report.set("lightingGeometryRevision",Json::number(int64_t(animatedGeometry.revision)));
        if(animatedGeometry.enabled)report.set("lightingCadence",Json::string("pose held until GI converges; submitted-frame timings exclude convergence-only updates"));
        report.set("animatedLightingCasters",Json::fromBool(animatedGeometry.enabled));
        report.set("lumaComposedFrames",Json::number(int64_t(luma.composedFrames)));report.set("lumaMissedComposeFrames",Json::number(int64_t(luma.missedComposeFrames)));
        report.set("movingLightFramesActive",Json::number(int64_t(movingFramesActive)));
        report.set("lumaClusterMaxCellLights",Json::number(int64_t(luma.clusterStats.maxCellLights)));
        report.set("lumaClusterOverflows",Json::number(int64_t(luma.clusterStats.overflows)));
        report.set("lumaClusterBounded",Json::fromBool(luma.clusterStats.bounded));
        if(luma.enabled){report.set("lumaLocalShadowStatus",Json::string(luma.localShadowStatus()));
            if(luma.localShadows.diagnostics){
                const auto& screen=luma.pipeline->screen();
                const auto& measured=screen.virtualShadowCounters();
                Json shadow=Json::object();
                shadow.set("available",Json::fromBool(measured.available));
                shadow.set("submissionSerial",Json::number(int64_t(measured.serial)));
                shadow.set("frameFence",Json::string(std::to_string(measured.stamp.frameFence)));
                shadow.set("droppedReadbacks",Json::number(int64_t(screen.droppedVirtualShadowCounterReadbacks())));
                if(measured.available){
                    const auto& c=measured.counters;
                    shadow.set("mapHits",Json::number(int64_t(c.mapHits)));
                    shadow.set("mapMisses",Json::number(int64_t(c.mapMisses)));
                    shadow.set("rayOnly",Json::number(int64_t(c.rayOnly)));
                    shadow.set("unshadowed",Json::number(int64_t(c.unshadowed)));
                    shadow.set("rayQueries",Json::number(int64_t(c.rayQueries)));
                }
                report.set("lumaShadowCounters",shadow);
            }
            const auto& q=luma.pipeline->stats().quality;
            report.set("lumaLastWidth",Json::number(int64_t(q.width)));report.set("lumaLastHeight",Json::number(int64_t(q.height)));
            report.set("lumaLastWorstCandidateEvaluations",Json::number(int64_t(q.worstCandidateEvaluations)));
            report.set("lumaLastSamples",Json::number(int64_t(q.samples)));report.set("lumaLastIdle",Json::fromBool(luma.pipeline->stats().idle));}
        if(walk.enabled){
            Json w=Json::object();
#ifdef AIVERSE_BENCH_WALK
            w.set("feet",Json::parse("["+std::to_string(walk.state.position.x)+","+std::to_string(walk.state.position.y)+","+std::to_string(walk.state.position.z)+"]"));
            w.set("grounded",Json::fromBool(walk.state.grounded));
#endif
            if(!walkFrameMs.empty()) {   // pacing: p50/p95/p99/max and hitches over 25 / 50 ms
                auto v=walkFrameMs;std::sort(v.begin(),v.end());auto q=[&](double f){return double(v[std::min(v.size()-1,size_t(f*double(v.size())))]);};
                Json p=Json::object();p.set("frames",Json::number(int64_t(v.size())));p.set("p50Ms",Json::number(q(.5),3));p.set("p95Ms",Json::number(q(.95),3));
                p.set("p99Ms",Json::number(q(.99),3));p.set("maxMs",Json::number(double(v.back()),3));
                p.set("over25Ms",Json::number(int64_t(std::count_if(v.begin(),v.end(),[](float x){return x>25;}))));
                p.set("over50Ms",Json::number(int64_t(std::count_if(v.begin(),v.end(),[](float x){return x>50;}))));w.set("framePacing",p);
            }
            w.set("waypointsReached",Json::number(int64_t(walk.waypoint)));w.set("waypoints",Json::number(int64_t(walk.waypoints.size())));
            w.set("maxFeetHeight",Json::number(double(walk.maxHeight)));w.set("autopilotDone",Json::fromBool(walk.autopilotDone));
            {Json e=Json::array();for(float c:{walkEye.x,walkEye.y,walkEye.z})e.push(Json::number(double(c)));w.set("endEye",e);}   // where the walk stopped (collision proofs)
            if(walk.tree.enabled)w.set("tree",walk.tree.report());
            report.set("walk",w);
#ifdef AIVERSE_BENCH_RANGE
            report.set("range",range.report());
#endif
        }
        if(lodExhibit.enabled&&report.has("lodExhibit")){Json ex=report["lodExhibit"];ex.set("timeline",lodExhibit.samples);report.set("lodExhibit",ex);}
        if(!luma.shutdown(d))fail("Luma GPU idle teardown failed");
        if(!dynamicGi.shutdownAfterGpuIdle(d,renderer))fail("dynamicGI GPU idle teardown failed");
        if(hasGeometryScene){geometryScene.shutdown(d);hasGeometryScene=false;}
        streaming.shutdown(d);report.set("streaming",streaming.report());
        report.set("textureBudget",textureBudgetReport());
        stalls.beginDraw();report.set("frameStalls",stalls.report());report.set("gpuPasses",gpuPasses.report());
        {const auto pb=d.pipelineBuildStats();Json b=Json::object();   // device-thread shader / pipeline creation of the whole run
         b.set("shaders",Json::number(int64_t(pb.shaders)));b.set("pipelines",Json::number(int64_t(pb.pipelines)));
         b.set("asyncShaders",Json::number(int64_t(pb.asyncShaders)));b.set("shaderMs",Json::number(pb.shaderMs,3));
         b.set("pipelineMs",Json::number(pb.pipelineMs,3));report.set("pipelineBuild",b);}
        report.set("vividPrepareMs",Json::number(vivid.prepareMs,3));   // closes the last interval
        if(vivid.audit.size()){Json v=Json::object();v.set("humans",vivid.audit);v.set("facialStreamDraws",Json::number(int64_t(vivid.streamDraws)));
            v.set("plainDraws",Json::number(int64_t(vivid.plainDraws)));v.set("publications",Json::number(int64_t(vivid.publications)));
            v.set("releases",Json::number(int64_t(vivid.releases)));report.set("vivid",v);}
        report.set("dynamicGiConvergenceMs",Json::number(dynamicGi.convergenceMs));
        report.set("dynamicGiProgress",Json::number(dynamicGi.progress()));
        report.set("dynamicGiMaxProbesPerFrame",Json::number(int64_t(dynamicGi.probesPerFrameCap)));
        if(options.macroReview){
            report.set("macroReviewHud",macroHud.report());
            macroHud.shutdown(d);
        }
        report.set("gpuTimingSupported",Json::fromBool(options.macroReview?macroHud.gpuSamples>0:gpuSupported));
        report.set("complete",Json::fromBool(done&&!failed));
        report.set("error",Json::string(error));report.set("frames",rows);
        std::ofstream f(options.output);f<<report.dump()<<"\n";if(!f)fail("cannot write report");
        if(model)releaseModel(d,*model);
        walkBar.shutdown();
        water.shutdown(d);
#ifdef AIVERSE_BENCH_RANGE
        range.shutdown(d);
#endif
        vivid.release(d);walk.release(d);additions.release(d);screen.shutdown();post.shutdown();renderer.shutdown();platform::setHostedView(nullptr);
    }
};
}
