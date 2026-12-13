#pragma once
#include "LumaWeaveHybridAoAlphaAbi.h"
#include "HybridAoReactiveHistory.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aiverse::render::hybrid {
// Presentation-only policy, independent of ECS game, editor, JSON and RHI.
// Certification is an explicit producer/author contract, not inferred from
// enabling an effect or from the existence of a renderer draw list.
enum class SceneAoMode:uint8_t { Off,Auto,Software };
enum class SceneAoAlpha:uint8_t { Opaque,Cutout,Transmission };
struct SceneAoPolicy {
 SceneAoMode mode{SceneAoMode::Off};
 SceneAoAlpha alpha{SceneAoAlpha::Opaque};
 bool certified{},customSourcesCertified{};
 uint32_t divisor{4},samples{2},maxVisits{128};
 uint32_t triangles{65536},nodes{65536},instances{2048};
 uint32_t geometryMiB{64},scratchMiB{32},targetMiB{64},poseMiB{16};
 uint32_t traceMegaWork{128},buildMegaWork{64},maxPrimitives{1024};
 float radius{2},bias{.01f},epsilon{.001f};
 float boundsPadding{.005f},distanceError{.005f},barycentricGuard{1e-5f},parallelGuard{1e-6f};
 float strength{1};
 bool temporal{};
 uint32_t historyMiB{16},historyMegaWork{8},historyFrames{16};
 float historyWeight{.85f};
 bool secondaryViews{};
 uint32_t secondaryMaxViews{2};
 bool regionalWorld{},planetaryWorld{};
 bool reactiveTemporal{}; // optional local invalidation of moving rigid occluders
 bool deformedTemporal{}; // actual GPU posed support; effective only with both history switches
 uint32_t regionHalfExtent{32},regionHalfHeight{8};
 bool nativeValidation{}; // diagnostic only; primary Auto mode
 bool nativeAssist{}; // experimental nearest-prefix proof; validation takes priority
 bool nativeAssistAdaptive{true}; // measured selection within the explicit assist opt-in
 uint32_t nativeValidationGeometryMiB{128},nativeValidationScratchMiB{32};
 uint32_t nativeValidationBuildMegaWork{64},nativeValidationMegaWork{8};
 bool valid()const{
  return (mode==SceneAoMode::Off||mode==SceneAoMode::Auto||mode==SceneAoMode::Software)&&
   (alpha==SceneAoAlpha::Opaque||alpha==SceneAoAlpha::Cutout||alpha==SceneAoAlpha::Transmission)&&
   divisor>=1&&divisor<=32&&samples>=1&&samples<=16&&maxVisits>=1&&maxVisits<=4096&&
   triangles>=1&&triangles<=4000000&&nodes>=1&&nodes<=4000000&&
   instances>=1&&instances<=65536&&maxPrimitives>=1&&maxPrimitives<=1024&&
   geometryMiB>=1&&geometryMiB<=1024&&scratchMiB>=1&&scratchMiB<=512&&
   targetMiB>=1&&targetMiB<=512&&poseMiB<=256&&
   traceMegaWork>=1&&traceMegaWork<=4096&&buildMegaWork>=1&&buildMegaWork<=4096&&
   radius>=.01f&&radius<=256&&bias>=0&&bias<radius&&epsilon>0&&epsilon<radius&&
   boundsPadding>=0&&boundsPadding<=1&&distanceError>=0&&distanceError<=1&&
   barycentricGuard>=0&&barycentricGuard<=.01f&&parallelGuard>0&&parallelGuard<=.01f&&
   strength>=0&&strength<=1&&historyMiB>=1&&historyMiB<=512&&
   historyMegaWork>=1&&historyMegaWork<=4096&&historyFrames>=1&&historyFrames<=64&&
   historyWeight>=0&&historyWeight<1&&secondaryMaxViews>=1&&secondaryMaxViews<=4&&
   regionHalfExtent>=1&&regionHalfExtent<=4096&&regionHalfHeight>=1&&regionHalfHeight<=4096&&
   nativeValidationGeometryMiB>=1&&nativeValidationGeometryMiB<=1024&&
   nativeValidationScratchMiB>=1&&nativeValidationScratchMiB<=512&&
   nativeValidationBuildMegaWork>=1&&nativeValidationBuildMegaWork<=4096&&
   nativeValidationMegaWork>=1&&nativeValidationMegaWork<=4096;
 }
 bool operator==(const SceneAoPolicy&)const=default;
 bool cutout()const{return alpha!=SceneAoAlpha::Opaque;}
 bool transmission()const{return alpha==SceneAoAlpha::Transmission;}
};
enum class SceneAoAdmission:uint8_t { Disabled,Uncertified,Unsupported,Invalid,TargetBudget,TraceBudget,GeometryBudget,Ready };
inline constexpr uint64_t sceneAoMiB(uint32_t n){return uint64_t(n)*1024*1024;}
struct SceneAoPlan {
 SceneAoAdmission status{SceneAoAdmission::Invalid};
 uint32_t width{},height{},divisor{};
 uint64_t geometryBytes{},scratchBytes{},targetBytes{},traceWork{},buildWork{},poseBytes{};
 uint64_t historyBytes{},historyWork{}; // independent optional temporal stage
 bool ready()const{return status==SceneAoAdmission::Ready;}
};
inline SceneAoPlan planSceneAo(const SceneAoPolicy& p,uint32_t width,uint32_t height,
                               bool backendReady,bool coverageReady,bool reflectionReplay=false){
 SceneAoPlan r{};
 if(!p.valid())return r;
 if(p.mode==SceneAoMode::Off){r.status=SceneAoAdmission::Disabled;return r;}
 if(!p.certified||!coverageReady){r.status=SceneAoAdmission::Uncertified;return r;}
 if(!backendReady){r.status=SceneAoAdmission::Unsupported;return r;}
 if(!width||!height||width>16384||height>16384)return r;
 r.geometryBytes=sceneAoMiB(p.geometryMiB);r.scratchBytes=sceneAoMiB(p.scratchMiB);
 r.targetBytes=sceneAoMiB(p.targetMiB);r.poseBytes=sceneAoMiB(p.poseMiB);
 r.traceWork=uint64_t(p.traceMegaWork)*1000000;r.buildWork=uint64_t(p.buildMegaWork)*1000000;
 const uint64_t pixels=uint64_t(width)*height;
 // Lobe/output and optional replay surface, not the existing HDR/depth.
 if(pixels>r.targetBytes/(reflectionReplay?24u:16u)||pixels>r.traceWork/4){
  r.status=SceneAoAdmission::TargetBudget;return r;
 }
 const uint64_t persistent=(uint64_t(p.triangles)+p.nodes)*48+
  uint64_t(p.instances)*64+uint64_t(p.triangles)*4+
  (p.cutout()?uint64_t(p.triangles)*64+4:0);
 if(persistent>r.geometryBytes){r.status=SceneAoAdmission::GeometryBudget;return r;}
 // Match the software owner's per-ray admission. Reduce ONLY receiver
 // resolution, never geometry coverage, material mode or samples.
 const uint64_t bytesPerPixel=96+64ull*p.samples;
 const uint64_t visitWork=p.transmission()?kHybridAoTransmissionVisitWork:p.cutout()?kHybridAoAlphaVisitWork:24;
 const uint64_t workPerPixel=1+(3+visitWork*p.maxVisits)*p.samples;
 for(uint32_t d=p.divisor;;d=std::min(32u,d*2)){
  const uint32_t w=(width+d-1)/d,h=(height+d-1)/d;
  const uint64_t n=uint64_t(w)*h;
  if(n<=r.scratchBytes/bytesPerPixel&&n<=r.traceWork/workPerPixel){
   r.width=w;r.height=h;r.divisor=d;r.status=SceneAoAdmission::Ready;
   // Optional history never reduces receiver resolution or forces raw AO
   // off. Three 80-byte fenced history slots; independent logical work cap.
   const uint64_t hb=sceneAoMiB(p.historyMiB),hw=uint64_t(p.historyMegaWork)*1000000;
   const bool posed=p.reactiveTemporal&&p.deformedTemporal;
   const uint64_t records=n+(posed?kHybridAoPoseHistoryBoxes:0u);
   const uint64_t poseBase=posed?hybridAoPoseHistoryBuildWork(0):0;
   const uint64_t pixelWork=10+(posed?kHybridAoPoseHistoryMembershipWork:0u);
   // Minimum history cost. The owner additionally charges actual rigid
   // dirty boxes and actual posed source count before dispatch.
   if(p.temporal&&!p.cutout()&&!p.customSourcesCertified&&records<=hb/240&&
      hw>=poseBase&&n<=(hw-poseBase)/pixelWork){
    r.historyBytes=hb;r.historyWork=hw;
   }
   return r;
  }
  if(d==32)break;
 }
 r.status=SceneAoAdmission::TraceBudget;return r;
}
inline const char* sceneAoAdmissionName(SceneAoAdmission s){
 switch(s){
 case SceneAoAdmission::Disabled:return "off";
 case SceneAoAdmission::Uncertified:return "coverage not certified";
 case SceneAoAdmission::Unsupported:return "backend unavailable";
 case SceneAoAdmission::Invalid:return "invalid settings or viewport";
 case SceneAoAdmission::TargetBudget:return "HDR target budget exceeded";
 case SceneAoAdmission::TraceBudget:return "ray work/scratch budget exceeded";
 case SceneAoAdmission::GeometryBudget:return "geometry arena budget exceeded";
 case SceneAoAdmission::Ready:return "admitted";
 }return "invalid";
}
}
