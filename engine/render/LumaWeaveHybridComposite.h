#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/gfx/Gfx.h"
#include <string>
namespace aiverse::render::hybrid {
// Inputs must be disjoint lighting lobes in linear HDR.
// specularWeight is the existing material BRDF weight, environment is the
// already weighted environment contribution, direct is the selected light only.
inline constexpr char compositeBody[]=R"S(
 if(any(GE(p,u.xy)))return;
 vec4 base=LOAD(0,p);
 vec3 delta=vec3(0.0);
 if((u.z&1u)!=0u){
  vec4 r=LOW(2,p);
  vec4 weight=LOAD(5,p);vec4 env=LOAD(6,p);
  if(weight.a>0.5&&env.a>0.5)
   delta+=r.rgb*clamp(weight.rgb,vec3(0.0),vec3(1.0))-env.rgb*clamp(r.a,0.0,1.0);
 }
 if((u.z&2u)!=0u){
  vec4 mat=LOAD(1,p);
  vec4 gi=LOW(3,p);
  // Cosine-weighted hemisphere sample estimates irradiance / pi.
  delta+=gi.rgb*clamp(mat.rgb,vec3(0.0),vec3(1.0))*(1.0-clamp(mat.a,0.0,1.0));
 }
 if((u.z&4u)!=0u){
  float visibility=clamp(LOW(4,p).r,0.0,1.0);
  delta-=LOAD(7,p).rgb*(1.0-visibility);
 }
 STORE(vec4(max(base.rgb+delta,vec3(0.0)),base.a));
)S";
inline constexpr char guidedCompositeBody[]=R"S(
vec3 guideNormal(vec2 e){
 vec3 n=vec3(e,1.0-abs(e.x)-abs(e.y));
 float t=max(-n.z,0.0);
 n.x+=n.x>=0.0?-t:t;n.y+=n.y>=0.0?-t:t;
 return normalize(n);
}
vec4 guided(TEX low,TEX depth,TEX surface,ivec2 p,ivec2 full,bool contact){
 vec4 neutral=contact?vec4(1.0,0.0,0.0,0.0):vec4(0.0);
 vec4 center=READ(surface,p);
 if(center.z<0.02)return neutral;
 float z=READ(depth,p).r;
 vec3 n=guideNormal(center.xy);
 ivec2 size=SIZE(low);
 vec2 q=(vec2(p)+0.5)*vec2(size)/vec2(full)-0.5;
 ivec2 o=ivec2(floor(q));vec2 f=q-floor(q);
 vec4 sum=vec4(0.0);float total=0.0;
 for(int y=0;y<2;++y)for(int x=0;x<2;++x){
  ivec2 k=clamp(o+ivec2(x,y),ivec2(0),size-1);
  ivec2 g=clamp(ivec2((vec2(k)+0.5)*vec2(full)/vec2(size)),ivec2(0),full-1);
  vec4 a=READ(surface,g);if(a.z<0.02)continue;
  float w=(x==0?1.0-f.x:f.x)*(y==0?1.0-f.y:f.y);
  w*=exp(-abs(READ(depth,g).r-z)*256.0)*pow(max(dot(n,guideNormal(a.xy)),0.0),16.0);
  sum+=READ(low,k)*w;total+=w;
 }
 return total>0.00001?sum/total:neutral;
}
)S";
inline std::string compositeGLSL(bool extended=false){
 auto source=std::string(R"S(#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D t0;
layout(binding=5) uniform sampler2D t1;
layout(binding=6) uniform sampler2D t2;
layout(binding=7) uniform sampler2D t3;
layout(binding=8) uniform sampler2D t4;
layout(binding=9) uniform sampler2D t5;
layout(binding=10) uniform sampler2D t6;
layout(binding=11) uniform sampler2D t7;
layout(std140,binding=16) uniform Params{uvec4 u;};
#define GE(a,b) greaterThanEqual(a,b)
#define LOAD(k,p) texelFetch(t##k,ivec2(p),0)
#define NEAREST(k,p) texelFetch(t##k,min(ivec2((vec2(p)+0.5)*vec2(textureSize(t##k,0))/vec2(u.xy)),textureSize(t##k,0)-1),0)
#define STORE(v) imageStore(dst,ivec2(p),v)
#define TEX sampler2D
#define READ(t,p) texelFetch(t,p,0)
#define SIZE(t) textureSize(t,0)
#define LOW(k,p) NEAREST(k,p)
)S")+guidedCompositeBody+R"S(
void main(){uvec2 p=gl_GlobalInvocationID.xy;
)S"+compositeBody+"}";
 if(extended){
  auto pos=source.find("layout(std140,binding=16)");
  source.insert(pos,"layout(binding=18) uniform sampler2D t8;\nlayout(binding=19) uniform sampler2D t9;\n");
  const std::string old="#define LOW(k,p) NEAREST(k,p)";
  source.replace(source.find(old),old.size(),"#define LOW(k,p) ((u.w!=0u)?guided(t##k,t8,t9,ivec2(p),ivec2(u.xy),k==4):NEAREST(k,p))");
 }
 return source;
}
inline std::string compositeMetal(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec2 float2
#define ivec2 int2
#define vec3 float3
#define vec4 float4
#define GE(a,b) ((a)>=(b))
#define LOAD(k,p) t##k.read(p)
#define NEAREST(k,p) t##k.read(min(uint2((float2(p)+0.5f)*float2(t##k.get_width(),t##k.get_height())/float2(u.xy)),uint2(t##k.get_width()-1,t##k.get_height()-1)))
#define STORE(v) dst.write(v,p)
#define TEX texture2d<float,access::read>
#define READ(t,p) t.read(uint2(p))
#define SIZE(t) int2(t.get_width(),t.get_height())
#define LOW(k,p) ((u.w!=0u)?guided(t##k,t8,t9,int2(p),int2(u.xy),k==4):NEAREST(k,p))
)S"))+guidedCompositeBody+AIVERSE_MSL_SOURCE(R"S(
kernel void cs_main(texture2d<float,access::write> dst [[texture(0)]],
 texture2d<float,access::read> t0 [[texture(4)]],
 texture2d<float,access::read> t1 [[texture(5)]],
 texture2d<float,access::read> t2 [[texture(6)]],
 texture2d<float,access::read> t3 [[texture(7)]],
 texture2d<float,access::read> t4 [[texture(8)]],
 texture2d<float,access::read> t5 [[texture(9)]],
 texture2d<float,access::read> t6 [[texture(10)]],
 texture2d<float,access::read> t7 [[texture(11)]],
 texture2d<float,access::read> t8 [[texture(12)]],
 texture2d<float,access::read> t9 [[texture(13)]],
 constant uint4& u [[buffer(8)]],uint2 p [[thread_position_in_grid]]){
)S")+compositeBody+"}";
}
inline gfx::ComputeHandle createCompositePipeline(gfx::Device& dev,bool extended=false){
 if(!dev.supportsCompute()||!dev.gpuHealthy())return {};
 if(dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)return {};
 auto m=compositeMetal(),g=compositeGLSL(extended);gfx::ComputeDesc d{};
 d.msl=m.c_str();d.glsl=g.c_str();d.label="Hybrid PBR composite";
 d.vulkanLayout=gfx::VulkanComputeLayout::TextureResources;
 d.sampledTextureSlots=(extended||dev.info().backend==gfx::Backend::Metal)?10:8;
 return dev.createCompute(d);
}
// All eight bindings must be valid, including neutral placeholders for disabled
// modes. Host guarantees matching full-resolution lobe extents and disjointness.
inline bool dispatchComposite(gfx::Device& dev,gfx::ComputeHandle pipeline,
 const gfx::TextureHandle (&inputs)[8],gfx::TextureHandle output,
 uint32_t w,uint32_t h,uint32_t modes,gfx::TextureHandle depth={},gfx::TextureHandle surface={},bool extended=false){
 if(!pipeline.valid()||!output.valid()||!w||!h||modes>7||
 !dev.supportsCompute()||!dev.gpuHealthy())return false;
 for(auto t:inputs)if(!t.valid()||t.id==output.id)return false;
 if(!dev.beginCompute(pipeline))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{dev};
 if(!dev.bindComputeStorageTexture(0,output))return false;
 int base=dev.info().backend==gfx::Backend::Metal?4:0;
 for(int i=0;i<8;++i)dev.setComputeTexture(base+i,inputs[i]);
 bool metal=dev.info().backend==gfx::Backend::Metal;
 bool guided=(metal||extended)&&depth.valid()&&surface.valid();
 if(guided&&(depth.id==output.id||surface.id==output.id))return false;
 if(metal||extended){
  dev.setComputeTexture(base+8,guided?depth:inputs[0]);
  dev.setComputeTexture(base+9,guided?surface:inputs[0]);
 }
 uint32_t u[4]={w,h,modes,guided?1u:0u};dev.setComputeUniforms(u,sizeof u);
 return dev.dispatchChecked(w,h);
}
}
