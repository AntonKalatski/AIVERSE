// Opt-in direct-array PBR color variants for the existing clipmap lattice
// and seam geometry. Both use the same material fragment implementation.
// Shadow depth keeps the original vertex shader and atlas slot.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapGpuShaders.h"
#include "engine/render/TerrainControlSamplingShaders.h"
#include "engine/render/TerrainPbrShaders.h"
#include "engine/render/Shaders.h"
#include <string>
#include <stdexcept>

namespace aiverse::render::shaders {

inline constexpr const char* kGeometryClipmapPbrFragmentGLSL=R"GLSL(
layout(std140) uniform U2 {
    vec4 u_palette[32];
    ivec4 u_control;
    ivec4 u_origin;
    uvec4 u_flags;
    vec4 u_materialParams;
};
uniform highp sampler2D tex2;
uniform highp sampler2DArray tex3;
uniform highp sampler2DArray tex4;
uniform highp sampler2DArray tex5;
uniform highp sampler2D tex6;
in highp vec3 v_position;
layout(location=0) out vec4 o_colour;

TerrainControlSurface clipmapMaterial(uint slot,TerrainControlDecoded c,vec2 p,vec2 dx,vec2 dy) {
    vec3 layers=u_palette[int(slot)].xyz;
    int x=int(c.rotation*8u+c.scaleCode)*3;
    vec4 rows=texelFetch(tex6,ivec2(x,int(slot)),0);
    vec2 phase=texelFetch(tex6,ivec2(x+1,int(slot)),0).xy;
    vec4 parts=texelFetch(tex6,ivec2(x+2,int(slot)),0);
    ivec2 anchor=ivec2(parts.xy)*65536+ivec2(parts.zw);
    vec2 uv=phase+vec2(dot(rows.xy,p),dot(rows.zw,p));
    vec2 gx=vec2(dot(rows.xy,dx),dot(rows.zw,dx));
    vec2 gy=vec2(dot(rows.xy,dy),dot(rows.zw,dy));
    // Distant coordinates or subpixel detail fade to the declared
    // resident coarsest mip. Do not feed huge floats into patch hashing.
    float extent=max(abs(uv.x),abs(uv.y));
    float footprint=max(length(gx),length(gy));
    float farWeight=max(smoothstep(1024.0,2048.0,extent),smoothstep(1.0,4.0,footprint));
    TerrainControlSurface s;
    if(farWeight<1.0) {
        s=terrainControlSampleMaterial(tex3,tex4,tex5,layers,anchor,uv,gx,gy,slot,c.noDetile,((u_flags.z>>slot)&1u)!=0u);
        vec2 axis=normalize(rows.xy);
        // rows = [cos,-sin; sin,cos]. Undo authored UV rotation on the
        // sampled tangent XY before mixing materials in the world frame.
        s.normal.xy=vec2(axis.x*s.normal.x-axis.y*s.normal.y,
                        axis.y*s.normal.x+axis.x*s.normal.y);
        if(farWeight<=0.0)return s;
    }
    TerrainControlSurface farSurface;
    vec4 a=textureLod(tex3,vec3(0.5,0.5,layers.x),u_materialParams.y);
    vec4 n=textureLod(tex4,vec3(0.5,0.5,layers.y),u_materialParams.z);
    farSurface.base=a.rgb;farSurface.ao=a.a;farSurface.roughness=n.a;
    farSurface.height=textureLod(tex5,vec3(0.5,0.5,layers.z),u_materialParams.w).r;
    farSurface.normal=vec3(0.0,0.0,1.0);
    if(farWeight>=1.0)return farSurface;
    s.base=mix(s.base,farSurface.base,farWeight);s.ao=mix(s.ao,farSurface.ao,farWeight);
    s.roughness=mix(s.roughness,farSurface.roughness,farWeight);
    s.height=mix(s.height,farSurface.height,farWeight);
    s.normal=terrainControlSafeNormal(mix(s.normal,farSurface.normal,farWeight));
    return s;
}
void main() {
    vec2 p=v_position.xz;
    vec3 px=dFdx(v_position),py=dFdy(v_position);
    vec2 dx=px.xz,dy=py.xz;
    // Keep absolute integer cell origin separate from local float position.
    // Outside the atlas, use the source's explicitly authored default word.
    ivec2 cell=u_origin.xy+ivec2(floor((p*100.0+vec2(u_origin.zw))/float(u_control.w)));
    TerrainControlDecoded c=terrainControlDecode(terrainControlRead(tex2,cell,u_control.xy,u_control.z,u_flags.x));
    if((u_flags.y&(1u<<c.baseSlot))==0u||(u_flags.y&(1u<<c.overlaySlot))==0u)
        c=terrainControlDecode(u_flags.x);
    TerrainControlSurface s;
    if(c.weight>=1.0)s=clipmapMaterial(c.overlaySlot,c,p,dx,dy);
    else {
        s=clipmapMaterial(c.baseSlot,c,p,dx,dy);
        if(c.weight>0.0&&c.baseSlot!=c.overlaySlot)
            s=terrainControlBlendSurface(s,clipmapMaterial(c.overlaySlot,c,p,dx,dy),c.weight,u_materialParams.x);
    }
    vec3 g=terrainControlSafeNormal(cross(px,py));if(g.y<0.0)g=-g;
    vec3 tangent=vec3(1.0,0.0,0.0)-g*g.x;
    if(dot(tangent,tangent)<1e-8)tangent=vec3(0.0,0.0,1.0)-g*g.z;
    tangent=normalize(tangent);
    vec3 bitangent=normalize(cross(tangent,g));
    vec3 normal=terrainControlSafeNormal(tangent*s.normal.x+bitangent*s.normal.y+g*max(s.normal.z,0.001));
    vec3 L=terrainControlSafeNormal(u_sunDir.xyz),V=terrainControlSafeNormal(u_camPos.xyz-v_position);
    float shadow=dot(g,L)>0.0?shadowAt(v_position,g):1.0;
    vec3 sun=rtsDecodeScene(u_sunColor.rgb)*u_sunDir.w;
    vec3 ambient=mix(rtsDecodeScene(u_groundColor.rgb),rtsDecodeScene(u_skyColor.rgb),normal.y*0.5+0.5);
    vec3 col=terrainDielectricPbr(max(s.base,vec3(0.0)),normal,L,V,sun,ambient,shadow,
                                  clamp(s.roughness,0.045,1.0),clamp(s.ao,0.0,1.0));
    col=mix(col,rtsDecodeScene(u_fog.rgb),1.0-exp(-length(u_camPos.xyz-v_position)*u_fog.w));
    o_colour=vec4(rtsEncodeScene(rtsToneScene(col,u_skyColor.w>0.5)),1.0);
}
)GLSL";

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kGeometryClipmapPbrFragmentMSL="";
#else
inline constexpr const char* kGeometryClipmapPbrFragmentMSL=R"MSL(
struct U2 {
    float4 palette[32];
    int4 control;
    int4 origin;
    uint4 flags;
    float4 materialParams;
};
static TerrainControlSurface clipmapMaterial(constant U2& u,uint slot,TerrainControlDecoded c,
        float2 p,float2 dx,float2 dy,texture2d_array<float> tex3,texture2d_array<float> tex4,
        texture2d_array<float> tex5,texture2d<float,access::read> tex6,sampler repeatSampler) {
    float3 layers=u.palette[slot].xyz;
    uint x=(c.rotation*8u+c.scaleCode)*3u;
    float4 rows=tex6.read(uint2(x,slot),0);
    float2 phase=tex6.read(uint2(x+1,slot),0).xy;
    float4 parts=tex6.read(uint2(x+2,slot),0);
    int2 anchor=int2(parts.xy)*65536+int2(parts.zw);
    float2 uv=phase+float2(dot(rows.xy,p),dot(rows.zw,p));
    float2 gx=float2(dot(rows.xy,dx),dot(rows.zw,dx));
    float2 gy=float2(dot(rows.xy,dy),dot(rows.zw,dy));
    float extent=max(abs(uv.x),abs(uv.y));
    float footprint=max(length(gx),length(gy));
    float farWeight=max(smoothstep(1024.0,2048.0,extent),smoothstep(1.0,4.0,footprint));
    TerrainControlSurface s;
    if(farWeight<1.0) {
        s=terrainControlSampleMaterial(tex3,tex4,tex5,repeatSampler,layers,anchor,uv,gx,gy,slot,c.noDetile,((u.flags.z>>slot)&1u)!=0u);
        float2 axis=normalize(rows.xy);
        s.normal.xy=float2(axis.x*s.normal.x-axis.y*s.normal.y,
                          axis.y*s.normal.x+axis.x*s.normal.y);
        if(farWeight<=0.0)return s;
    }
    TerrainControlSurface farSurface;
    float4 a=tex3.sample(repeatSampler,float2(0.5),uint(layers.x),level(u.materialParams.y));
    float4 n=tex4.sample(repeatSampler,float2(0.5),uint(layers.y),level(u.materialParams.z));
    farSurface.base=a.rgb;farSurface.ao=a.a;farSurface.roughness=n.a;
    farSurface.height=tex5.sample(repeatSampler,float2(0.5),uint(layers.z),level(u.materialParams.w)).r;
    farSurface.normal=float3(0.0,0.0,1.0);
    if(farWeight>=1.0)return farSurface;
    s.base=mix(s.base,farSurface.base,farWeight);s.ao=mix(s.ao,farSurface.ao,farWeight);
    s.roughness=mix(s.roughness,farSurface.roughness,farWeight);
    s.height=mix(s.height,farSurface.height,farWeight);
    s.normal=terrainControlSafeNormal(mix(s.normal,farSurface.normal,farWeight));
    return s;
}
fragment float4 fs_main(VOut in [[stage_in]],constant U1& f [[buffer(2)]],
        constant U2& u [[buffer(3)]],depth2d<float> tex0 [[texture(0)]],sampler s0 [[sampler(0)]],
        texture2d<float,access::read> tex2 [[texture(2)]],texture2d_array<float> tex3 [[texture(3)]],
        texture2d_array<float> tex4 [[texture(4)]],texture2d_array<float> tex5 [[texture(5)]],
        texture2d<float,access::read> tex6 [[texture(6)]]) {
    constexpr sampler repeatSampler(address::repeat,filter::linear,mip_filter::linear);
    float2 p=in.world.xz;
    float3 px=dfdx(in.world),py=dfdy(in.world);
    float2 dx=px.xz,dy=py.xz;
    int2 cell=u.origin.xy+int2(floor((p*100.0+float2(u.origin.zw))/float(u.control.w)));
    TerrainControlDecoded c=terrainControlDecode(terrainControlRead(tex2,cell,u.control.xy,u.control.z,u.flags.x));
    if((u.flags.y&(1u<<c.baseSlot))==0u||(u.flags.y&(1u<<c.overlaySlot))==0u)
        c=terrainControlDecode(u.flags.x);
    TerrainControlSurface s;
    if(c.weight>=1.0)s=clipmapMaterial(u,c.overlaySlot,c,p,dx,dy,tex3,tex4,tex5,tex6,repeatSampler);
    else {
        s=clipmapMaterial(u,c.baseSlot,c,p,dx,dy,tex3,tex4,tex5,tex6,repeatSampler);
        if(c.weight>0.0&&c.baseSlot!=c.overlaySlot)
            s=terrainControlBlendSurface(s,clipmapMaterial(u,c.overlaySlot,c,p,dx,dy,tex3,tex4,tex5,tex6,repeatSampler),
                                         c.weight,u.materialParams.x);
    }
    float3 g=terrainControlSafeNormal(cross(px,py));if(g.y<0.0)g=-g;
    float3 tangent=float3(1.0,0.0,0.0)-g*g.x;
    if(dot(tangent,tangent)<1e-8)tangent=float3(0.0,0.0,1.0)-g*g.z;
    tangent=normalize(tangent);
    float3 bitangent=normalize(cross(tangent,g));
    float3 normal=terrainControlSafeNormal(tangent*s.normal.x+bitangent*s.normal.y+g*max(s.normal.z,0.001));
    float3 L=terrainControlSafeNormal(f.sunDir.xyz),V=terrainControlSafeNormal(f.camPos.xyz-in.world);
    float shadow=dot(g,L)>0.0?shadowAt(f,in.world,g,in.position.xy,tex0,s0):1.0;
    float3 sun=rtsDecodeScene(f.sunColor.rgb)*f.sunDir.w;
    float3 ambient=mix(rtsDecodeScene(f.groundColor.rgb),rtsDecodeScene(f.skyColor.rgb),normal.y*0.5+0.5);
    float3 col=terrainDielectricPbr(max(s.base,float3(0.0)),normal,L,V,sun,ambient,shadow,
                                    clamp(s.roughness,0.045,1.0),clamp(s.ao,0.0,1.0));
    col=mix(col,rtsDecodeScene(f.fog.rgb),1.0-exp(-length(f.camPos.xyz-in.world)*f.fog.w));
    return float4(rtsEncodeScene(rtsToneScene(col,f.skyColor.w>0.5)),1.0);
}
)MSL";
#endif

struct GeometryClipmapPbrShaderSource {std::string vertex,fragment,metal;};
inline GeometryClipmapPbrShaderSource geometryClipmapPbrShaderSource(bool transition) {
    GeometryClipmapPbrShaderSource s;
    s.vertex=transition?kGeometryClipmapTransitionVS:kGeometryClipmapVS;
    if(!transition) {
        size_t pos=0;
        while((pos=s.vertex.find("tex0",pos))!=std::string::npos){s.vertex.replace(pos,4,"tex1");pos+=4;}
    }
    s.fragment=std::string(AIVERSE_GLSL_FRAME)+AIVERSE_GLSL_SHADOW+
        AIVERSE_GLSL_TERRAIN_PBR+kTerrainControlGLSL+kGeometryClipmapPbrFragmentGLSL;
#if !defined(__EMSCRIPTEN__)
    s.metal=transition?kGeometryClipmapTransitionMSL:kGeometryClipmapMSL;
    const auto fragment=s.metal.find("#ifndef AIVERSE_CLIPMAP_DEPTH_ONLY");
    if(fragment==std::string::npos)throw std::logic_error("Clipmap PBR vertex source marker");
    s.metal.resize(fragment);
    if(!transition){
        const auto pos=s.metal.find("[[texture(0)]]");
        if(pos==std::string::npos)throw std::logic_error("Clipmap PBR height slot marker");
        s.metal.replace(pos,14,"[[texture(1)]]");
    }
    s.metal+=std::string(AIVERSE_MSL_FRAME)+AIVERSE_MSL_SHADOW+
        AIVERSE_MSL_TERRAIN_PBR+kTerrainControlMSL+kGeometryClipmapPbrFragmentMSL;
#endif
    return s;
}
} // namespace aiverse::render::shaders
