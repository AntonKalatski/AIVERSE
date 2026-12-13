#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoTemporal.h"
#include "LumaWeaveAoMotionRaster.h"
#include <span>
namespace aiverse::render::hybrid {
inline constexpr char hybridAoRigidMotionBody[]=R"S(
 if(i>=extent.x*extent.y)return;
 Motion o;o.previousPosition=vec4(0.0);o.previousNormal=vec4(0.0);o.identity=uvec4(0u);
 vec2 uv=(vec2(float(i%extent.x),float(i/extent.x))+vec2(0.5))/vec2(extent.xy);
 uvec2 pixel=min(uvec2(uv*vec2(extent.zw)),extent.zw-uvec2(1u));
 vec4 tag=TAG(pixel);
 Receiver r=receivers[i];
 uint row=0u,normalCode=0u;
 if(counts.y==1u){
  float code=abs(tag.w);
  if(code>=1.0&&code<=16777215.0&&code==floor(code)){uint packed=uint(code);row=packed%4096u;normalCode=packed/4096u;}
 }else if(tag.z==1.0&&tag.x>=0.0&&tag.x<=1023.0&&tag.y>=0.0&&tag.y<=1023.0&&tag.x==floor(tag.x)&&tag.y==floor(tag.y))row=uint(tag.x)+1024u*uint(tag.y);
 if(r.positionRadius.w>0.0&&row>0u&&row<=counts.x){
   Row t=rows[row-1u];o.identity=t.identity;
   if(counts.y==1u&&t.flags.y==1u&&t.flags.x==1u&&tag.w>0.0&&abs(tag.x)<=1e6&&abs(tag.y)<=1e6&&abs(tag.z)<=1e6){
    vec2 oct=vec2(float(normalCode%64u),float(normalCode/64u))*(2.0/63.0)-vec2(1.0);
    vec3 n=vec3(oct,1.0-abs(oct.x)-abs(oct.y));
    if(n.z<0.0){vec2 old=n.xy;n.x=(1.0-abs(old.y))*(old.x>=0.0?1.0:-1.0);n.y=(1.0-abs(old.x))*(old.y>=0.0?1.0:-1.0);}
    o.previousPosition=vec4(tag.xyz,1.0);o.previousNormal=vec4(normalize(n),1.0);
   }else if(t.flags.y==0u&&t.flags.x==1u){
    vec4 p=t.previousFromCurrent*vec4(r.positionRadius.xyz,1.0);
    vec3 n=(t.previousFromCurrent*vec4(r.normalBias.xyz,0.0)).xyz;
    float l=length(n);
    if(abs(p.w-1.0)<1e-3&&abs(p.x)<=1e6&&abs(p.y)<=1e6&&abs(p.z)<=1e6&&l>0.99&&l<1.01){
     o.previousPosition=vec4(p.xyz,1.0);o.previousNormal=vec4(n/l,1.0);
    }
   }
 }
 outputGuides[i]=o;
)S";
inline std::string hybridAoRigidMotionGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Receiver{vec4 positionRadius,normalBias,settings;};
struct Row{mat4 previousFromCurrent;uvec4 identity,flags;};
struct Motion{vec4 previousPosition,previousNormal;uvec4 identity;};
layout(binding=4) uniform sampler2D identityTex;
layout(std430,binding=12) readonly buffer A{Receiver receivers[];};
layout(std430,binding=13) readonly buffer B{Row rows[];};
layout(std430,binding=14) writeonly buffer C{Motion outputGuides[];};
layout(std140,binding=16) uniform Params{uvec4 extent,counts;};
#define TAG(p) texelFetch(identityTex,ivec2(p),0)
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoRigidMotionBody+"}";
}
inline std::string hybridAoRigidMotionMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec2 uint2
#define uvec4 uint4
struct Receiver{float4 positionRadius,normalBias,settings;};
struct Row{float4x4 previousFromCurrent;uint4 identity,flags;};
struct Motion{float4 previousPosition,previousNormal;uint4 identity;};
struct Params{uint4 extent,counts;};
#define TAG(p) identityTex.read(p)
kernel void cs_main(texture2d<float,access::read> identityTex [[texture(0)]],
 const device Receiver* receivers [[buffer(0)]],const device Row* rows [[buffer(1)]],
 device Motion* outputGuides [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 extent=u.extent,counts=u.counts;
)S"))+hybridAoRigidMotionBody+"}";
}
inline gfx::ComputeHandle createHybridAoRigidMotion(gfx::Device& dev){
 if(!dev.gpuHealthy()||!dev.supportsCompute()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto g=hybridAoRigidMotionGLSL(),m=hybridAoRigidMotionMetal();gfx::ComputeDesc d{};d.glsl=g.c_str();d.msl=m.c_str();
 d.label="Native AO rigid motion guide";d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;return dev.createCompute(d);
}
// Three fence-gated slots. CPU poses are uploaded outside render encoders;
// guide remains borrowed through the current submission and all AO consumers.
class HybridAoRigidMotionOwner {
 struct Slot {HybridLightingBuffer table{},guide{};uint64_t fence{},bytes{};bool quarantined{};};
 std::array<Slot,3> slots_{};
 gfx::Device* device_{};
 gfx::ComputeHandle pipeline_{};
 void release(Slot& s){
  if(device_)for(auto b:{s.table,s.guide})if(b.handle.valid())device_->destroyBuffer(b.handle);
  s={};
 }
public:
 HybridAoRigidMotionOwner()=default;
 HybridAoRigidMotionOwner(const HybridAoRigidMotionOwner&)=delete;
 HybridAoRigidMotionOwner& operator=(const HybridAoRigidMotionOwner&)=delete;
 uint64_t bytes()const{uint64_t n=0;for(auto& s:slots_)n+=s.bytes;return n;}
 HybridAoMotionInput run(gfx::Device& dev,gfx::TextureHandle identity,std::span<const HybridAoRigidMotionRow> rows,
  HybridLightingBuffer receivers,const HybridAoReceiverParams& receiver,const HybridAoTemporalSettings& temporal,
  const HybridAoRigidMotionSettings& config){
  HybridAoMotionInput out{};
  uint64_t n=uint64_t(receiver.dimensions[0])*receiver.dimensions[1];
  uint64_t full=uint64_t(receiver.dimensions[2])*receiver.dimensions[3];
  uint64_t completed=dev.gpuCompletedFence(),fence=dev.gpuSubmissionFence();
  if((device_&&device_!=&dev)||!dev.gpuHealthy()||!config.valid()||!temporal.valid()||!temporal.motionGeometryCertified||
   !fence||fence<=completed||!n||n>UINT32_MAX/4||n>SIZE_MAX/48||n>config.workBudget||!full||full>config.targetBudget/config.targetStride()||
   rows.empty()||rows.size()>config.maxRows||!identity.valid()||!receivers.handle.valid()||n>receivers.bytes/48)return out;
  gfx::TextureInfo info{};
  if(!dev.textureInfo(identity,info)||info.format!=(config.includeDeformed?gfx::PixelFormat::RGBA32F:gfx::PixelFormat::RGBA16F)||info.width!=int(receiver.dimensions[2])||info.height!=int(receiver.dimensions[3]))return out;
  const uint64_t tb=rows.size()*sizeof(HybridAoRigidMotionRow),gb=n*48;
  if(tb>config.memoryBudget||gb>config.memoryBudget-tb)return out;
  device_=&dev;if(!pipeline_.valid())pipeline_=createHybridAoRigidMotion(dev);if(!pipeline_.valid())return out;
  Slot* chosen=nullptr;
  for(auto& s:slots_)if(!s.quarantined&&s.fence<=completed&&s.table.handle.valid()&&s.guide.handle.valid()&&s.table.bytes>=tb&&s.guide.bytes>=gb){chosen=&s;break;}
  for(auto& s:slots_)if(&s!=chosen&&!s.quarantined&&s.fence<=completed&&s.bytes&&
   (bytes()>config.memoryBudget||(!chosen&&tb+gb>config.memoryBudget-bytes())))release(s);
  if(bytes()>config.memoryBudget)return out;
  if(!chosen){
   for(auto& s:slots_)if(!s.quarantined&&s.fence<=completed&&!s.bytes){chosen=&s;break;}
   if(!chosen)for(auto& s:slots_)if(!s.quarantined&&s.fence<=completed){release(s);chosen=&s;break;}
   if(!chosen||tb+gb>config.memoryBudget-bytes())return out;
   chosen->bytes=tb+gb;
   gfx::BufferDesc d{};d.type=gfx::BufferType::Storage;d.usage=gfx::Usage::Dynamic;d.size=size_t(tb);d.label="AO rigid pose table";
   chosen->table={dev.createBuffer(d),tb};d.size=size_t(gb);d.label="AO rigid guide";
   chosen->guide={dev.createBuffer(d),gb};
   if(!chosen->table.handle.valid()||!chosen->guide.handle.valid()){chosen->quarantined=true;return out;}
  }
  chosen->fence=fence;
  if(!dev.updateStorageBufferChecked(chosen->table.handle,rows.data(),size_t(tb)))return out;
  if(!dev.beginCompute(pipeline_))return out;
  bool encoded=false;
  {
   struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
   dev.setComputeTexture(0,identity);dev.setComputeBuffer(0,receivers.handle);dev.setComputeBuffer(1,chosen->table.handle);
   dev.setComputeBuffer(2,chosen->guide.handle);
   uint32_t u[]={receiver.dimensions[0],receiver.dimensions[1],receiver.dimensions[2],receiver.dimensions[3],uint32_t(rows.size()),config.includeDeformed?1u:0u,0,0};
   dev.setComputeUniforms(u,sizeof u);encoded=dev.dispatchChecked(uint32_t(n));
  }
  if(!dev.gpuHealthy()||dev.gpuSubmissionFence()!=fence){chosen->quarantined=true;return out;}
  if(!encoded)return out;
  out.guides=chosen->guide;out.world=temporal.world;out.camera=temporal.camera;out.epoch=temporal.epoch;out.sceneRevision=temporal.sceneRevision;
  out.sequence=temporal.sequence;out.previousSequence=temporal.sequence-1;out.width=receiver.dimensions[0];out.height=receiver.dimensions[1];
  out.fullWidth=receiver.dimensions[2];out.fullHeight=receiver.dimensions[3];out.certified=true;return out;
 }
 bool canShutdown(uint64_t completed)const{for(const auto& s:slots_)if(s.quarantined||s.fence>completed)return false;return true;}
 void shutdownAfterGpuIdle(){for(auto& s:slots_)release(s);if(device_&&pipeline_.valid())device_->destroyCompute(pipeline_);device_=nullptr;pipeline_={};}
};
}
