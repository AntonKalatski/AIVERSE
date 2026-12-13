#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoWeighted.h"
#include "LumaWeaveHybridAoTemporal.h"
#include "LumaWeaveHybridAoRigidMotion.h"
#include "LumaWeaveHybridAoSoftwareOwner.h"
#include "HybridAoReceiverRegion.h"
#include <cmath>
#include <algorithm>
namespace aiverse::render::hybrid {
// RGB is the unoccluded indirect DIFFUSE radiance, already weighted by
// material/BRDF; alpha is the exact previous AO multiplier in the HDR
// scene. Negative alpha denotes an uncertified pixel (including overlays).
// No direct/specular/emissive/transmission contribution is permitted.
struct HybridAoCompositeInput {
 gfx::TextureHandle indirectDiffuse{},output{},referenceSurface{}; // optional original opaque surface for replay validation
 uint64_t sceneToken{},workBudget{};
 uint32_t width{},height{};
 float strength{1},worldPlaneTolerance{0.05f},worldDistanceTolerance{0.5f},normalThreshold{0.85f};
 bool exactLobe{},darkenOnly{};
 HybridAoReceiverRegion receiverRegion{};
 bool valid()const{
  uint64_t n=uint64_t(width)*height;
  return receiverRegion.valid()&&exactLobe&&sceneToken&&indirectDiffuse.valid()&&output.valid()&&
   indirectDiffuse.id!=output.id&&n&&width<=16384&&height<=16384&&n<=workBudget/4&&
   strength>=0&&strength<=1&&worldPlaneTolerance>0&&worldPlaneTolerance<=1e6&&
   worldDistanceTolerance>=worldPlaneTolerance&&worldDistanceTolerance<=1e6&&
   normalThreshold>=0&&normalThreshold<1;
 }
};
// Native renderer option: separate memory and reconstruction work budgets.
// The renderer allocates the same-pass lobe and HDR copy target itself.
struct HybridAoPbrSettings {
 uint64_t targetBudget{},workBudget{};
 HybridAoTemporalSettings temporal{};
 HybridAoMotionInput motion{}; // optional GPU guide, borrowed through the view fence
 HybridAoRigidMotionSettings rigidMotion{};
 HybridAoSoftwareScene software{}; // optional same-view immutable BVH snapshot
 bool softwareOnly{};
 bool allowReflectionReplay{true};
 uint32_t maxReplayDraws{4096},maxReplayInstances{32768};
 uint64_t replayTriangleBudget{4000000};
 float strength{1},worldPlaneTolerance{0.05f},worldDistanceTolerance{0.5f},normalThreshold{0.85f};
 // Deferred automatic static history needs a current renderer proof.
 // It cannot enter direct PBR configuration with a provisional revision.
 bool automaticStaticTemporal{};
 bool automaticReactiveTemporal{};
 bool automaticDeformedTemporal{};
 HybridAoReceiverRegion receiverRegion{};
 HybridAoReactiveHistory reactiveHistory{};
 // Independent opt-in native experiment budgets. Hardware evidence is
 // never accepted directly; prefix mode still requires software proof.
 uint64_t nativeValidationGeometryBytes{},nativeValidationScratchBytes{},nativeValidationBuildWork{},nativeValidationWork{};
 bool nativeAssist{},nativeAssistAdaptive{};
 bool nativeExperimentRequested()const{return nativeValidationGeometryBytes&&nativeValidationScratchBytes&&nativeValidationBuildWork&&nativeValidationWork;}
 bool nativeValidationRequested()const{return nativeExperimentRequested()&&!nativeAssist;}
 bool nativeAssistRequested()const{return nativeExperimentRequested()&&nativeAssist;}
 bool valid() const {return !automaticStaticTemporal&&(!softwareOnly||software.valid())&&baseValid();}
 bool baseValid() const {
  if(nativeAssistAdaptive&&!nativeAssistRequested())return false;
  if((nativeAssist||nativeValidationGeometryBytes||nativeValidationScratchBytes||nativeValidationBuildWork||nativeValidationWork)&&
     (!nativeExperimentRequested()||!softwareOnly||temporal.enabled||receiverRegion.enabled||rigidMotion.enabled||motion.certified))return false;
  if(!reactiveHistory.valid()||(automaticReactiveTemporal&&!automaticStaticTemporal)||
     (automaticDeformedTemporal&&!automaticReactiveTemporal)||
     temporal.reactiveGeometryCertified!=reactiveHistory.enabled()||
     (reactiveHistory.enabled()&&(!softwareOnly||!reactiveHistory.matches(temporal.world,temporal.sceneRevision,temporal.sequence)))||
     (reactiveHistory.gpuBounds&&(!software.instanced()||software.cutout()||
      !software.reactiveNodes.matches(reactiveHistory,software.submissionFence,software.nodeCount))))return false;
  if(!receiverRegion.valid()||(receiverRegion.enabled&&(!softwareOnly||temporal.enabled||rigidMotion.enabled||motion.certified)))return false;
  if(automaticStaticTemporal&&(!softwareOnly||!temporal.valid()||
     !temporal.staticGeometryCertified||rigidMotion.enabled||motion.certified))return false;
  return (!allowReflectionReplay||(maxReplayDraws&&maxReplayDraws<=16384&&maxReplayInstances&&maxReplayInstances<=262144&&replayTriangleBudget))&&(!temporal.enabled||temporal.valid())&&(!rigidMotion.enabled||(rigidMotion.valid()&&temporal.valid()&&temporal.motionGeometryCertified&&!motion.certified))&&targetBudget>=16&&workBudget>=4&&strength>=0&&strength<=1&&
   worldPlaneTolerance>0&&worldPlaneTolerance<=1e6&&
   worldDistanceTolerance>=worldPlaneTolerance&&worldDistanceTolerance<=1e6&&
   normalThreshold>=0&&normalThreshold<1;
 }
 HybridAoCompositeInput input(gfx::TextureHandle lobe,gfx::TextureHandle output,uint64_t token,uint32_t w,uint32_t h)const{
  HybridAoCompositeInput in{};in.indirectDiffuse=lobe;in.output=output;in.sceneToken=token;
  in.workBudget=workBudget;in.width=w;in.height=h;in.strength=strength;
  in.worldPlaneTolerance=worldPlaneTolerance;in.worldDistanceTolerance=worldDistanceTolerance;in.normalThreshold=normalThreshold;
  in.exactLobe=true;in.darkenOnly=true;in.receiverRegion=receiverRegion;return in;
 }
};
struct alignas(16) HybridAoCompositeUniforms {
 float inverseViewProjection[16];
 uint32_t extent[4]; // full w,h, low w,h
 float settings[4]; // strength, plane threshold, distance threshold, normal threshold
 uint32_t flags[4]; // flip Y, zero-to-one depth, darken only, history layout
 float depthSettings[4]; // clear depth, original/replay match, region enabled, vertical bound
 float receiverBounds[4]{};
 float receiverYBounds[4]{};
};
static_assert(sizeof(HybridAoCompositeUniforms)==160);
inline constexpr char hybridAoCompositeGuide[]=R"S(
bool regionContains(vec3 p,vec4 b,vec4 y,float enabled,float boundedY){
 return enabled==0.0||(p.x>b.x&&p.z>b.y&&p.x<b.z&&p.z<b.w&&
    (boundedY==0.0||(p.y>y.x&&p.y<y.y)));
}
bool guide(ivec2 p,float d,vec4 s,OUT(vec3) pos,OUT(vec3) n,mat4 inv,uvec4 extent,uvec4 flags,float clearDepth){
 pos=vec3(0.0);n=vec3(0.0);
 if(!(d>=0.0&&d<=1.0&&abs(d-clearDepth)>1e-7&&s.z>=0.02&&s.z<=1.0&&abs(s.x)<=1.0&&abs(s.y)<=1.0))return false;
 vec2 xy=(vec2(p)+vec2(0.5))/vec2(extent.xy)*2.0-1.0;
 if(flags.x==1u)xy.y=-xy.y;
 vec4 q=inv*vec4(xy,flags.y==1u?d:d*2.0-1.0,1.0);
 if(!(abs(q.w)>1e-8))return false;
 pos=q.xyz/q.w;
 if(!(abs(pos.x)<=1e6&&abs(pos.y)<=1e6&&abs(pos.z)<=1e6))return false;
 n=vec3(s.xy,1.0-abs(s.x)-abs(s.y));
 if(n.z<0.0){vec2 old=n.xy;n.x=(1.0-abs(old.y))*(old.x>=0.0?1.0:-1.0);n.y=(1.0-abs(old.x))*(old.y>=0.0?1.0:-1.0);}
 n=normalize(n);return true;
}
)S";
inline constexpr char hybridAoCompositeBody[]=R"S(
 if(p.x>=extent.x||p.y>=extent.y)return;
 vec4 base=SCENE(p),lobe=LOBE(p);
 if(!(lobe.a>=0.0&&lobe.a<=1.0&&lobe.r>=0.0&&lobe.r<=65504.0&&lobe.g>=0.0&&lobe.g<=65504.0&&lobe.b>=0.0&&lobe.b<=65504.0)){STORE(base);return;}
 vec3 pos,n;
 vec4 surface=SURFACE(p);
 if(depthSettings.y>0.5&&!MATCH_SURFACE(surface,REFERENCE(p))){STORE(base);return;}
 if(!guide(ivec2(p),DEPTH(p),surface,pos,n,inverseViewProjection,extent,flags,depthSettings.x)||!regionContains(pos,receiverBounds,receiverYBounds,depthSettings.z,depthSettings.w)){STORE(base);return;}
 vec2 q=(vec2(p)+vec2(0.5))*vec2(extent.zw)/vec2(extent.xy)-vec2(0.5);
 ivec2 origin=ivec2(floor(q));vec2 f=q-floor(q);
 float delta=0.0;
 for(int y=0;y<2;++y)for(int x=0;x<2;++x){
  ivec2 k=clamp(origin+ivec2(x,y),ivec2(0),ivec2(extent.zw)-ivec2(1));
  float w=(x==0?1.0-f.x:f.x)*(y==0?1.0-f.y:f.y);
  if(w<=0.0)continue;
  // Same low receiver center as HybridAoReceivers.
  uvec2 g=min(uvec2((vec2(k)+vec2(0.5))/vec2(extent.zw)*vec2(extent.xy)),extent.xy-uvec2(1u));
  vec3 gp,gn;vec4 gs=SURFACE(g);
  if(depthSettings.y>0.5&&!MATCH_SURFACE(gs,REFERENCE(g)))continue;
  if(!guide(ivec2(g),DEPTH(g),gs,gp,gn,inverseViewProjection,extent,flags,depthSettings.x)||!regionContains(gp,receiverBounds,receiverYBounds,depthSettings.z,depthSettings.w))continue;
  vec3 d=gp-pos;
  float plane=max(abs(dot(d,n)),abs(dot(d,gn))),dist=length(d),nd=dot(n,gn);
  if(!(plane<=settings.y&&dist<=settings.z&&nd>=settings.w))continue;
  uint stride=flags.w==1u?5u:2u;
  vec4 a=values[(uint(k.y)*extent.z+uint(k.x))*stride];
  if(!(a.x>=0.0&&a.x<=1.0&&a.y>0.0&&a.y<=1.0&&a.z>=0.0&&a.z<=a.w&&a.w<=1.0))continue;
  // Rejected or unknown samples retain their original AO contribution.
  // Never renormalize them into a full-confidence estimate.
  float confidence=a.y*(1.0-plane/settings.y)*(1.0-dist/settings.z)*clamp((nd-settings.w)/(1.0-settings.w),0.0,1.0);
  float change=a.x-lobe.a;
  if(flags.z==1u)change=min(change,0.0);
  delta+=w*confidence*change;
 }
 float target=clamp(lobe.a+delta*settings.x,0.0,1.0);
 if(target==lobe.a){STORE(base);return;}
 STORE(vec4(clamp(base.rgb+lobe.rgb*(target-lobe.a),vec3(0.0),vec3(65504.0)),base.a));
)S";
inline std::string hybridAoCompositeGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64,local_size_y=1) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D sceneTex;
layout(binding=5) uniform sampler2D lobeTex;
layout(binding=6) uniform sampler2D depthTex;
layout(binding=7) uniform sampler2D surfaceTex;
layout(binding=8) uniform sampler2D referenceTex;
layout(std430,binding=12) readonly buffer A{vec4 values[];};
layout(std140,binding=16) uniform Params{mat4 inverseViewProjection;uvec4 extent;vec4 settings;uvec4 flags;vec4 depthSettings;vec4 receiverBounds;vec4 receiverYBounds;};
#define OUT(T) out T
#define SCENE(p) texelFetch(sceneTex,ivec2(p),0)
#define LOBE(p) texelFetch(lobeTex,ivec2(p),0)
#define DEPTH(p) texelFetch(depthTex,ivec2(p),0).r
#define SURFACE(p) texelFetch(surfaceTex,ivec2(p),0)
#define REFERENCE(p) texelFetch(referenceTex,ivec2(p),0)
#define MATCH_SURFACE(a,b) all(equal(a,b))
#define STORE(v) imageStore(dst,ivec2(p),v)
)S")+hybridAoCompositeGuide+"\nvoid main(){uvec2 p=gl_GlobalInvocationID.xy;\n"+hybridAoCompositeBody+"}";
}
inline std::string hybridAoCompositeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define uvec2 uint2
#define uvec4 uint4
#define mat4 float4x4
#define OUT(T) thread T&
#define SCENE(p) sceneTex.read(p)
#define LOBE(p) lobeTex.read(p)
#define DEPTH(p) depthTex.read(p)
#define SURFACE(p) surfaceTex.read(p)
#define REFERENCE(p) referenceTex.read(p)
#define MATCH_SURFACE(a,b) all((a)==(b))
#define STORE(v) dst.write(v,p)
struct Params{float4x4 inverseViewProjection;uint4 extent;float4 settings;uint4 flags;float4 depthSettings;float4 receiverBounds;float4 receiverYBounds;};
)S"))+hybridAoCompositeGuide+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> sceneTex [[texture(4)]],
 texture2d<float,access::read> lobeTex [[texture(5)]],
 depth2d<float> depthTex [[texture(6)]],
 texture2d<float,access::read> surfaceTex [[texture(7)]],
 texture2d<float,access::read> referenceTex [[texture(8)]],
 const device float4* values [[buffer(0)]],constant Params& u [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
 auto inverseViewProjection=u.inverseViewProjection;uint4 extent=u.extent,flags=u.flags;float4 settings=u.settings,depthSettings=u.depthSettings,receiverBounds=u.receiverBounds,receiverYBounds=u.receiverYBounds;
)S")+hybridAoCompositeBody+"}";
}
// GLES uses the original same-pass diffuse sideband, native imageStore and
// an exact same-format HDR blit. Do not equate compute support with MRT/HDR.
inline bool hybridAoCompositeBackend(const gfx::Device& dev){
 if(!hybridAoComputeBackend(dev,4,5))return false;
 if(dev.info().backend!=gfx::Backend::GLES3)return true;
 return dev.supports(gfx::PixelFormat::RGBA16F)&&dev.supportsRenderTargetPasses()&&
  dev.supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D);
}
inline gfx::ComputeHandle createHybridAoComposite(gfx::Device& dev){
 if(!hybridAoCompositeBackend(dev))return {};
 auto g=hybridAoCompositeGLSL(),m=hybridAoCompositeMetal();gfx::ComputeDesc d{};
 d.glsl=g.c_str();d.msl=m.c_str();d.label="Hybrid guided AO diffuse replacement";
 d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;d.sampledTextureSlots=8;d.localSizeX=64;d.localSizeY=1;
 d.glesPortable=true;d.glesBufferMask=1;d.glesSampledMask=31;d.glesRgba16fOutput=true;
 return dev.createCompute(d);
}
inline bool dispatchHybridAoComposite(gfx::Device& dev,gfx::ComputeHandle pipeline,
 gfx::TextureHandle scene,gfx::TextureHandle depth,gfx::TextureHandle surface,
 HybridLightingBuffer ao,const HybridAoCompositeInput& input,const HybridAoCompositeUniforms& u){
 uint64_t n=uint64_t(u.extent[2])*u.extent[3];
 if(!pipeline.valid()||!input.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||
  u.extent[0]!=input.width||u.extent[1]!=input.height||!n||u.extent[2]>input.width||
  u.extent[3]>input.height||!ao.handle.valid()||u.flags[3]>1||n>UINT32_MAX/5||
  n>ao.bytes/(u.flags[3]?sizeof(HybridAoHistoryPixel):sizeof(HybridAoWeightedResult))||
  u.flags[0]>1||u.flags[1]>1||u.flags[2]!=(input.darkenOnly?1u:0u)||u.depthSettings[1]!=(input.referenceSurface.valid()?1.f:0.f)||!(u.depthSettings[0]>=0&&u.depthSettings[0]<=1)||
  u.settings[0]!=input.strength||u.settings[1]!=input.worldPlaneTolerance||
  u.settings[2]!=input.worldDistanceTolerance||u.settings[3]!=input.normalThreshold)return false;
 if(u.depthSettings[2]!=(input.receiverRegion.enabled?1.f:0.f)||
    u.depthSettings[3]!=(input.receiverRegion.boundedY?1.f:0.f)||
    !std::equal(input.receiverRegion.bounds.begin(),input.receiverRegion.bounds.end(),u.receiverBounds)||
    !std::equal(input.receiverRegion.yBounds.begin(),input.receiverRegion.yBounds.end(),u.receiverYBounds)||
    u.receiverYBounds[2]!=0||u.receiverYBounds[3]!=0)return false;
 for(float v:u.inverseViewProjection)if(!std::isfinite(v))return false;
 gfx::TextureHandle textures[]={scene,input.indirectDiffuse,depth,surface,input.output};
 for(unsigned i=0;i<5;++i){
  gfx::TextureInfo info{};
  if(!textures[i].valid()||!dev.textureInfo(textures[i],info)||info.width!=int(input.width)||
   info.height!=int(input.height)||info.format!=(i==2?gfx::PixelFormat::Depth:gfx::PixelFormat::RGBA16F))return false;
  for(unsigned j=0;j<i;++j)if(textures[i].id==textures[j].id)return false;
 }
 if(input.referenceSurface.valid()){
  gfx::TextureInfo info{};
  if(!dev.textureInfo(input.referenceSurface,info)||info.format!=gfx::PixelFormat::RGBA16F||info.width!=int(input.width)||info.height!=int(input.height)||input.referenceSurface.id==input.output.id)return false;
 }
 gfx::BufferInfo info{};
 const uint64_t required=n*(u.flags[3]?sizeof(HybridAoHistoryPixel):sizeof(HybridAoWeightedResult));
 if(!dev.bufferInfo(ao.handle,info)||info.logicalBytes<required||
    (dev.info().backend==gfx::Backend::GLES3&&!info.computeStorageBindable))return false;
 if(!dev.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 if(!dev.bindComputeStorageTexture(0,input.output))return false;
 int b=dev.info().backend==gfx::Backend::Metal?4:0;
 for(int i=0;i<4;++i)dev.setComputeTexture(b+i,textures[i]);
 dev.setComputeTexture(b+4,input.referenceSurface.valid()?input.referenceSurface:surface);
 dev.setComputeBuffer(0,ao.handle);dev.setComputeUniforms(&u,sizeof u);
 return dev.dispatchChecked(input.width,input.height);
}
}
