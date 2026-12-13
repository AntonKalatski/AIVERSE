#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridDirectionalDispatch.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridFeedbackIdentity {uint32_t revisionLo,revisionHi,frame,reserved;};
static_assert(sizeof(HybridFeedbackIdentity)==16);
inline constexpr char hybridFeedbackBody[]=R"S(
 if(i>=count)return;
 Result r=resolved[i];Ray ray=rays[i];uvec4 id=identities[i];
 Update u;u.radianceWeight=vec4(0.0);u.direction=ray.directionEpsilon;u.identity=id;
 // Cache fallback is not independent transport evidence: do not feed it
 // directly back into itself. Only independently resolved surface or sky.
 if(r.visibility.x==1u&&r.visibility.w==0u&&
 ((r.visibility.z==1u&&r.visibility.y==1u)||(r.visibility.z==3u&&r.visibility.y==0u))&&
 validRadiance(r.radiance)&&(id.x!=0u||id.y!=0u)&&id.z!=0u){
  u.radianceWeight=r.radiance;
 }
 updates[i]=u;
)S";
inline std::string hybridFeedbackGLSL(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Result{vec4 radiance;uvec4 visibility;};
struct Ray{vec4 originMax,directionEpsilon;};
struct Update{vec4 radianceWeight,direction;uvec4 identity;};
struct LightingInput{vec4 screenRadiance,cacheRadiance,environmentRadiance;uvec4 screenVisibility;};
struct Evidence{vec4 distanceNormal;uvec4 validity;};
layout(std430,binding=0) readonly buffer Results{Result resolved[];};
layout(std430,binding=1) readonly buffer Rays{Ray rays[];};
layout(std430,binding=2) readonly buffer Identities{uvec4 identities[];};
layout(std430,binding=3) writeonly buffer Updates{Update updates[];};
layout(std140,binding=8) uniform Params{uint count;uint p0,p1,p2;};
#define OUT_RESULT out Result
)S")+hybridLightingResolveMath+"\nvoid main(){uint i=gl_GlobalInvocationID.x;\n"+hybridFeedbackBody+"}";
}
inline std::string hybridFeedbackMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec4 uint4
struct Result{float4 radiance;uint4 visibility;};
struct Ray{float4 originMax,directionEpsilon;};
struct Update{float4 radianceWeight,direction;uint4 identity;};
struct LightingInput{float4 screenRadiance,cacheRadiance,environmentRadiance;uint4 screenVisibility;};
struct Evidence{float4 distanceNormal;uint4 validity;};
#define OUT_RESULT thread Result&
)S"))+hybridLightingResolveMath+AIVERSE_MSL_SOURCE(R"S(
kernel void probeFeedback(const device Result* resolved [[buffer(0)]],const device Ray* rays [[buffer(1)]],const device uint4* identities [[buffer(2)]],device Update* updates [[buffer(3)]],constant uint4& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint count=p.x;
)S")+hybridFeedbackBody+"}";
}
inline gfx::ComputeHandle createHybridFeedback(gfx::Device& dev){
 if(!dev.supportsCompute()||!dev.gpuHealthy()||(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan))return {};
 auto m=hybridFeedbackMetal(),g=hybridFeedbackGLSL();gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="GI probe feedback";
 d.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;d.storageUniformSlots=9;d.localSizeX=64;d.localSizeY=1;
 return dev.createCompute(d);
}
inline bool dispatchHybridFeedback(gfx::Device& dev,gfx::ComputeHandle p,HybridLightingBuffer resolved,
 HybridLightingBuffer rays,HybridLightingBuffer identities,HybridLightingBuffer updates,uint32_t count,uint64_t budget){
 HybridLightingBuffer b[]={resolved,rays,identities,updates};
 if(!p.valid()||!dev.gpuHealthy()||!dev.supportsCompute()||!count||count>budget||!hybridProbeBindings(b,4)||
 count>resolved.bytes/sizeof(HybridLightingOutput)||count>rays.bytes/sizeof(SdfVolumeGpuRay)||
 count>identities.bytes/sizeof(HybridFeedbackIdentity)||count>updates.bytes/sizeof(HybridProbeUpdate))return false;
 if(!dev.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 for(unsigned i=0;i<4;++i)dev.setComputeBuffer(i,b[i].handle);
 uint32_t u[4]={count,0,0,0};dev.setComputeUniforms(u,sizeof u);return dev.dispatchChecked(count);
}
// Host supplies matching identities and contiguous per-probe ranges.
// Cache-only fallback is rejected to avoid uncontrolled energy feedback.
}
