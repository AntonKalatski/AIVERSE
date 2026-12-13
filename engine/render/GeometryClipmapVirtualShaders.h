// Terrain VT color and feedback permutations. The physical page lookup,
// parent fallback, LOD and page-ID encoding remain canonical gfx helpers.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "engine/render/GeometryClipmapPbrShaders.h"
#include "engine/gfx/VirtualTextureSampling.h"
#include "engine/gfx/VirtualTextureFeedback.h"

namespace aiverse::render::shaders {
inline constexpr const char* kTerrainVirtualUniformGLSL=R"GLSL(
layout(std140) uniform U3 {
    ivec4 u_virtualLayers[32];
    vec4 u_virtualParams[3];
    ivec4 u_virtualLayout[3];
    ivec4 u_feedback;
    vec4 u_feedbackScale;
};
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainVirtualUniformMSL="";
#else
inline constexpr const char* kTerrainVirtualUniformMSL=R"MSL(
struct U3 {
    int4 virtualLayers[32];
    float4 virtualParams[3];
    int4 pageLayout[3];
    int4 feedback;
    float4 feedbackScale;
};
)MSL";
#endif

// Identical UV/gradient transformation in the VT color and feedback paths.
// The direct-array variant uses the same four-anchor convention.
inline constexpr const char* kTerrainVirtualTapGLSL=R"GLSL(
struct TerrainVirtualTap { vec2 uv; vec2 dx; vec2 dy; float weight; uint turn; };
TerrainVirtualTap terrainVirtualTap(ivec2 anchor,vec2 localUv,vec2 dx,vec2 dy,
        uint slot,bool noDetile,int index) {
    ivec2 advance=ivec2(floor(localUv/4.0));
    vec2 phase=localUv-vec2(advance)*4.0;
    TerrainVirtualTap t;
    if(noDetile) {t.uv=phase;t.dx=dx;t.dy=dy;t.weight=index==0?1.0:0.0;t.turn=0u;return t;}
    ivec2 corner=ivec2(index&1,index>>1);
    vec2 f=smoothstep(vec2(0.0),vec2(4.0),phase);
    t.weight=(corner.x==0?1.0-f.x:f.x)*(corner.y==0?1.0-f.y:f.y);
    uint h=terrainControlHash(anchor+advance+corner,slot);t.turn=h&3u;
    vec2 shift=vec2(float((h>>8u)&255u),float((h>>16u)&255u))/256.0;
    t.uv=terrainControlQuarterTurn(phase-vec2(corner)*4.0,t.turn)+shift;
    t.dx=terrainControlQuarterTurn(dx,t.turn);t.dy=terrainControlQuarterTurn(dy,t.turn);
    return t;
}
// Colour/normal taps of a stochastic slot (StochasticTileSampling.h).
// Height keeps terrainVirtualTap so relief and CPU queries agree.
TerrainVirtualTap terrainStochasticVirtualTap(AvStochasticChart sc,vec2 dx,vec2 dy,int index) {
    TerrainVirtualTap t;t.uv=sc.uv[index];t.weight=sc.weight[index];t.turn=sc.turn[index];
    t.dx=avStochasticTurn(dx,t.turn);t.dy=avStochasticTurn(dy,t.turn);return t;
}
AvStochasticChart terrainStochasticVirtualChart(ivec2 anchor,vec2 localUv,vec2 dx,vec2 dy,uint slot) {
    return avStochasticChart(avStochasticPatchOrigin(anchor),localUv,max(length(dx),length(dy)),slot^0x5bd1e995u);
}
)GLSL";
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainVirtualTapMSL="";
#else
inline constexpr const char* kTerrainVirtualTapMSL=R"MSL(
struct TerrainVirtualTap { float2 uv; float2 dx; float2 dy; float weight; uint turn; };
static TerrainVirtualTap terrainVirtualTap(int2 anchor,float2 localUv,float2 dx,float2 dy,
        uint slot,bool noDetile,int index) {
    int2 advance=int2(floor(localUv/4.0));
    float2 phase=localUv-float2(advance)*4.0;
    TerrainVirtualTap t;
    if(noDetile) {t.uv=phase;t.dx=dx;t.dy=dy;t.weight=index==0?1.0:0.0;t.turn=0u;return t;}
    int2 corner=int2(index&1,index>>1);
    float2 f=smoothstep(float2(0.0),float2(4.0),phase);
    t.weight=(corner.x==0?1.0-f.x:f.x)*(corner.y==0?1.0-f.y:f.y);
    uint h=terrainControlHash(anchor+advance+corner,slot);t.turn=h&3u;
    float2 shift=float2(float((h>>8u)&255u),float((h>>16u)&255u))/256.0;
    t.uv=terrainControlQuarterTurn(phase-float2(corner)*4.0,t.turn)+shift;
    t.dx=terrainControlQuarterTurn(dx,t.turn);t.dy=terrainControlQuarterTurn(dy,t.turn);
    return t;
}
static TerrainVirtualTap terrainStochasticVirtualTap(AvStochasticChart sc,float2 dx,float2 dy,int index) {
    TerrainVirtualTap t;t.uv=sc.uv[index];t.weight=sc.weight[index];t.turn=sc.turn[index];
    t.dx=avStochasticTurn(dx,t.turn);t.dy=avStochasticTurn(dy,t.turn);return t;
}
static AvStochasticChart terrainStochasticVirtualChart(int2 anchor,float2 localUv,float2 dx,float2 dy,uint slot) {
    return avStochasticChart(avStochasticPatchOrigin(anchor),localUv,max(length(dx),length(dy)),slot^0x5bd1e995u);
}
)MSL";
#endif

inline constexpr const char* kTerrainVirtualColorGLSL=R"GLSL(
uniform highp sampler2DArray tex7;
uniform highp sampler2DArray tex8;
uniform highp sampler2DArray tex9;
uniform highp sampler2DArray tex10;
uniform highp sampler2DArray tex11;
uniform highp sampler2DArray tex12;
vec4 terrainVirtualChannel(highp sampler2DArray atlas,highp sampler2DArray table,
        TerrainVirtualTap t,int layer,int channel,vec4 fallback) {
    if(layer<0)return fallback;
    vec4 p=u_virtualParams[channel];
    float lod=aiverseVirtualMipLod(t.dx,t.dy,p.xy,p.w);
    return aiverseSampleVirtualTrilinear(atlas,table,t.uv,layer,p.z,fallback,
        t.dx,t.dy,lod,u_virtualLayout[channel].z,1,1);
}
float terrainVerifiedHeightMip(TerrainVirtualTap tap,int logical,int mip,int directLayer){
    int levels=u_virtualLayout[2].z;
    if(mip<levels){
        AiverseVirtualPage page=aiverseLookupVirtual(tex11,tex12,tap.uv,logical*levels+mip,u_virtualParams[2].z,1,1);
        if(page.valid&&page.residentMip==mip)
            return textureLod(tex11,vec3(page.uv,float(page.layer)),0.0).r;
    }
    return textureLod(tex5,vec3(tap.uv,float(directLayer)),float(mip)).r;
}
float terrainVerifiedHeight(TerrainVirtualTap tap,int logical,int directLayer){
    float lod=clamp(aiverseVirtualMipLod(tap.dx,tap.dy,u_virtualParams[2].xy,0.0),0.0,u_materialParams.w);
    int m=int(floor(lod));
    float low=terrainVerifiedHeightMip(tap,logical,m,directLayer);
    return fract(lod)==0.0?low:mix(low,terrainVerifiedHeightMip(tap,logical,m+1,directLayer),fract(lod));
}
TerrainControlSurface terrainVirtualMaterial(vec3 layers,ivec2 anchor,vec2 uv,vec2 dx,vec2 dy,
        uint slot,bool noDetile,bool stochastic) {
    TerrainControlSurface result;
    result.base=vec3(0);result.normal=vec3(0);result.ao=0.0;result.roughness=0.0;result.height=0.0;
    ivec3 ids=u_virtualLayers[int(slot)].xyz;
    for(int i=0;i<4;++i) {
        TerrainVirtualTap t=terrainVirtualTap(anchor,uv,dx,dy,slot,noDetile,i);
        if(t.weight<=0.0)continue;
        vec4 h=textureGrad(tex5,vec3(t.uv,layers.z),t.dx,t.dy);
        if(u_virtualLayers[int(slot)].w==1)h.r=terrainVerifiedHeight(t,ids.z,int(layers.z));
        else h=terrainVirtualChannel(tex11,tex12,t,ids.z,2,h);
        if(stochastic&&!noDetile){result.height+=h.r*t.weight;continue;}
        vec4 a=terrainVirtualChannel(tex7,tex8,t,ids.x,0,textureGrad(tex3,vec3(t.uv,layers.x),t.dx,t.dy));
        vec4 n=terrainVirtualChannel(tex9,tex10,t,ids.y,1,textureGrad(tex4,vec3(t.uv,layers.y),t.dx,t.dy));
        vec3 normal=n.rgb*2.0-1.0;
        normal.xy=terrainControlQuarterTurn(normal.xy,(4u-t.turn)&3u);
        result.base+=a.rgb*t.weight;result.ao+=a.a*t.weight;
        result.normal+=normal*t.weight;result.roughness+=n.a*t.weight;result.height+=h.r*t.weight;
    }
    if(stochastic&&!noDetile) {
        AvStochasticChart sc=terrainStochasticVirtualChart(anchor,uv,dx,dy,slot);
        vec4 sa=vec4(0.0),sn=vec4(0.0);
        for(int i=0;i<3;++i) {
            TerrainVirtualTap t=terrainStochasticVirtualTap(sc,dx,dy,i);
            vec4 a=terrainVirtualChannel(tex7,tex8,t,ids.x,0,textureGrad(tex3,vec3(t.uv,layers.x),t.dx,t.dy));
            vec4 n=terrainVirtualChannel(tex9,tex10,t,ids.y,1,textureGrad(tex4,vec3(t.uv,layers.y),t.dx,t.dy));
            n.xyz=n.xyz*2.0-1.0;n.xy=avStochasticNormalXY(n.xy,t.turn);
            sa+=a*t.weight;sn+=n*t.weight;
        }
        vec4 meanA=textureLod(tex3,vec3(0.5,0.5,layers.x),32.0);
        float meanR=textureLod(tex4,vec3(0.5,0.5,layers.y),32.0).a;
        sa=clamp(avStochasticResolve(sc,sa,meanA),0.0,1.0);
        result.base=sa.rgb;result.ao=sa.a;
        result.roughness=clamp(meanR+(sn.a-meanR)*sc.gain,0.0,1.0);
        result.normal=vec3(sn.xy*sc.gain,sn.z);
    }
    result.normal=terrainControlSafeNormal(result.normal);return result;
}
)GLSL";

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainVirtualColorMSL="";
#else
inline constexpr const char* kTerrainVirtualColorMSL=R"MSL(
static float4 terrainVirtualChannel(texture2d_array<float> atlas,texture2d_array<float,access::read> table,
        sampler pageSampler,TerrainVirtualTap t,int layer,int channel,constant U3& v,float4 fallback) {
    if(layer<0)return fallback;
    float4 p=v.virtualParams[channel];
    float lod=aiverse_virtual_mip_lod(t.dx,t.dy,p.xy,p.w);
    return aiverse_sample_virtual_trilinear(atlas,table,pageSampler,t.uv,uint(layer),p.z,fallback,
        t.dx,t.dy,lod,uint(v.pageLayout[channel].z),1u,1u);
}
static float terrainVerifiedHeightMip(texture2d_array<float> atlas,texture2d_array<float,access::read> table,
        texture2d_array<float> direct,sampler pageSampler,sampler repeatSampler,TerrainVirtualTap tap,
        int logical,int mip,uint directLayer,constant U3& v){
    uint levels=uint(v.pageLayout[2].z);
    if(uint(mip)<levels){
        AiverseVirtualPage page=aiverse_lookup_virtual(atlas,table,tap.uv,uint(logical)*levels+uint(mip),
            v.virtualParams[2].z,1u,1u);
        if(page.valid&&page.residentMip==uint(mip))
            return atlas.sample(pageSampler,page.uv,page.layer,level(0.f)).r;
    }
    return direct.sample(repeatSampler,tap.uv,directLayer,level(float(mip))).r;
}
static TerrainControlSurface terrainVirtualMaterial(constant U3& v,
        texture2d_array<float> tex3,texture2d_array<float> tex4,texture2d_array<float> tex5,
        texture2d_array<float> tex7,texture2d_array<float,access::read> tex8,
        texture2d_array<float> tex9,texture2d_array<float,access::read> tex10,
        texture2d_array<float> tex11,texture2d_array<float,access::read> tex12,
        sampler repeatSampler,float3 layers,int2 anchor,float2 uv,float2 dx,float2 dy,
        uint slot,bool noDetile,bool stochastic) {
    constexpr sampler pageSampler(coord::normalized,address::clamp_to_edge,filter::linear,mip_filter::linear);
    TerrainControlSurface result;
    result.base=float3(0);result.normal=float3(0);result.ao=0.0;result.roughness=0.0;result.height=0.0;
    int3 ids=v.virtualLayers[slot].xyz;
    for(int i=0;i<4;++i) {
        TerrainVirtualTap t=terrainVirtualTap(anchor,uv,dx,dy,slot,noDetile,i);
        if(t.weight<=0.0)continue;
        float4 h=tex5.sample(repeatSampler,t.uv,uint(layers.z),gradient2d(t.dx,t.dy));
        if(v.virtualLayers[slot].w==1){
            float lod=clamp(aiverse_virtual_mip_lod(t.dx,t.dy,v.virtualParams[2].xy,0.f),0.f,float(tex5.get_num_mip_levels()-1));
            int m=int(floor(lod));
            float low=terrainVerifiedHeightMip(tex11,tex12,tex5,pageSampler,repeatSampler,t,ids.z,m,uint(layers.z),v);
            h.r=fract(lod)==0.f?low:mix(low,terrainVerifiedHeightMip(tex11,tex12,tex5,pageSampler,repeatSampler,t,ids.z,m+1,uint(layers.z),v),fract(lod));
        }else h=terrainVirtualChannel(tex11,tex12,pageSampler,t,ids.z,2,v,h);
        if(stochastic&&!noDetile){result.height+=h.r*t.weight;continue;}
        float4 a=terrainVirtualChannel(tex7,tex8,pageSampler,t,ids.x,0,v,
            tex3.sample(repeatSampler,t.uv,uint(layers.x),gradient2d(t.dx,t.dy)));
        float4 n=terrainVirtualChannel(tex9,tex10,pageSampler,t,ids.y,1,v,
            tex4.sample(repeatSampler,t.uv,uint(layers.y),gradient2d(t.dx,t.dy)));
        float3 normal=n.rgb*2.0-1.0;
        normal.xy=terrainControlQuarterTurn(normal.xy,(4u-t.turn)&3u);
        result.base+=a.rgb*t.weight;result.ao+=a.a*t.weight;
        result.normal+=normal*t.weight;result.roughness+=n.a*t.weight;result.height+=h.r*t.weight;
    }
    if(stochastic&&!noDetile) {
        AvStochasticChart sc=terrainStochasticVirtualChart(anchor,uv,dx,dy,slot);
        float4 sa=float4(0.0),sn=float4(0.0);
        for(int i=0;i<3;++i) {
            TerrainVirtualTap t=terrainStochasticVirtualTap(sc,dx,dy,i);
            float4 a=terrainVirtualChannel(tex7,tex8,pageSampler,t,ids.x,0,v,
                tex3.sample(repeatSampler,t.uv,uint(layers.x),gradient2d(t.dx,t.dy)));
            float4 n=terrainVirtualChannel(tex9,tex10,pageSampler,t,ids.y,1,v,
                tex4.sample(repeatSampler,t.uv,uint(layers.y),gradient2d(t.dx,t.dy)));
            n.xyz=n.xyz*2.0-1.0;n.xy=avStochasticNormalXY(n.xy,t.turn);
            sa+=a*t.weight;sn+=n*t.weight;
        }
        float4 meanA=tex3.sample(repeatSampler,float2(0.5),uint(layers.x),level(32.0));
        float meanR=tex4.sample(repeatSampler,float2(0.5),uint(layers.y),level(32.0)).a;
        sa=clamp(avStochasticResolve(sc,sa,meanA),0.0,1.0);
        result.base=sa.rgb;result.ao=sa.a;
        result.roughness=clamp(meanR+(sn.a-meanR)*sc.gain,0.0,1.0);
        result.normal=float3(sn.xy*sc.gain,sn.z);
    }
    result.normal=terrainControlSafeNormal(result.normal);return result;
}
)MSL";
#endif

inline constexpr const char* kTerrainVirtualFeedbackGLSL=R"GLSL(
uniform highp sampler2D tex2;
uniform highp sampler2D tex6;
in highp vec3 v_position;
layout(location=0) out vec4 o_feedback;
void main() {
    vec2 p=v_position.xz;
    vec2 dx=dFdx(p)*u_feedbackScale.x,dy=dFdy(p)*u_feedbackScale.y;
    ivec2 cell=u_origin.xy+ivec2(floor((p*100.0+vec2(u_origin.zw))/float(u_control.w)));
    TerrainControlDecoded c=terrainControlDecode(terrainControlRead(tex2,cell,u_control.xy,u_control.z,u_flags.x));
    if((u_flags.y&(1u<<c.baseSlot))==0u||(u_flags.y&(1u<<c.overlaySlot))==0u)
        c=terrainControlDecode(u_flags.x);
    uint slot=(c.weight>=1.0||(u_feedback.y!=0&&c.weight>0.0))?c.overlaySlot:c.baseSlot;
    int channel=u_feedback.x,layer=u_virtualLayers[int(slot)][channel];
    o_feedback=vec4(0.0);
    if(layer<0)return;
    int x=int(c.rotation*8u+c.scaleCode)*3;
    vec4 rows=texelFetch(tex6,ivec2(x,int(slot)),0);
    vec2 phase=texelFetch(tex6,ivec2(x+1,int(slot)),0).xy;
    vec4 parts=texelFetch(tex6,ivec2(x+2,int(slot)),0);
    ivec2 anchor=ivec2(parts.xy)*65536+ivec2(parts.zw);
    vec2 uv=phase+vec2(dot(rows.xy,p),dot(rows.zw,p));
    vec2 gx=vec2(dot(rows.xy,dx),dot(rows.zw,dx)),gy=vec2(dot(rows.xy,dy),dot(rows.zw,dy));
    if(max(abs(uv.x),abs(uv.y))>=2048.0||max(length(gx),length(gy))>=4.0)return;
    TerrainVirtualTap t=terrainVirtualTap(anchor,uv,gx,gy,slot,c.noDetile,c.noDetile?0:u_feedback.z);
    if(channel<2&&!c.noDetile&&((u_flags.z>>slot)&1u)!=0u)
        t=terrainStochasticVirtualTap(terrainStochasticVirtualChart(anchor,uv,gx,gy,slot),gx,gy,min(u_feedback.z,2));
    if(t.weight<=0.0)return;
    vec4 vp=u_virtualParams[channel];ivec4 layoutInfo=u_virtualLayout[channel];
    float lod=clamp(aiverseVirtualMipLod(t.dx,t.dy,vp.xy,vp.w),0.0,float(layoutInfo.z-1));
    int mip=min(int(floor(lod))+u_feedback.w,layoutInfo.z-1);
    o_feedback=aiverseMaterialFeedback(t.uv,mip,layer,layoutInfo.xy,1,1);
}
)GLSL";

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kTerrainVirtualFeedbackMSL="";
#else
inline constexpr const char* kTerrainVirtualFeedbackMSL=R"MSL(
fragment float4 fs_main(VOut in [[stage_in]],constant U2& u [[buffer(3)]],
        constant U3& v [[buffer(4)]],texture2d<float,access::read> tex2 [[texture(2)]],
        texture2d<float,access::read> tex6 [[texture(6)]]) {
    float2 p=in.world.xz;
    float2 dx=dfdx(p)*v.feedbackScale.x,dy=dfdy(p)*v.feedbackScale.y;
    int2 cell=u.origin.xy+int2(floor((p*100.0+float2(u.origin.zw))/float(u.control.w)));
    TerrainControlDecoded c=terrainControlDecode(terrainControlRead(tex2,cell,u.control.xy,u.control.z,u.flags.x));
    if((u.flags.y&(1u<<c.baseSlot))==0u||(u.flags.y&(1u<<c.overlaySlot))==0u)
        c=terrainControlDecode(u.flags.x);
    uint slot=(c.weight>=1.0||(v.feedback.y!=0&&c.weight>0.0))?c.overlaySlot:c.baseSlot;
    int channel=v.feedback.x,layer=v.virtualLayers[slot][channel];
    if(layer<0)return float4(0.0);
    uint x=(c.rotation*8u+c.scaleCode)*3u;
    float4 rows=tex6.read(uint2(x,slot),0);
    float2 phase=tex6.read(uint2(x+1,slot),0).xy;
    float4 parts=tex6.read(uint2(x+2,slot),0);
    int2 anchor=int2(parts.xy)*65536+int2(parts.zw);
    float2 uv=phase+float2(dot(rows.xy,p),dot(rows.zw,p));
    float2 gx=float2(dot(rows.xy,dx),dot(rows.zw,dx)),gy=float2(dot(rows.xy,dy),dot(rows.zw,dy));
    if(max(abs(uv.x),abs(uv.y))>=2048.0||max(length(gx),length(gy))>=4.0)return float4(0.0);
    TerrainVirtualTap t=terrainVirtualTap(anchor,uv,gx,gy,slot,c.noDetile,c.noDetile?0:v.feedback.z);
    if(channel<2&&!c.noDetile&&((u.flags.z>>slot)&1u)!=0u)
        t=terrainStochasticVirtualTap(terrainStochasticVirtualChart(anchor,uv,gx,gy,slot),gx,gy,min(v.feedback.z,2));
    if(t.weight<=0.0)return float4(0.0);
    float4 vp=v.virtualParams[channel];int4 layoutInfo=v.pageLayout[channel];
    float lod=clamp(aiverse_virtual_mip_lod(t.dx,t.dy,vp.xy,vp.w),0.0,float(layoutInfo.z-1));
    int mip=min(int(floor(lod))+v.feedback.w,layoutInfo.z-1);
    return aiverse_material_feedback(t.uv,mip,layer,layoutInfo.xy,1u,1u);
}
)MSL";
#endif

inline void terrainVirtualReplace(std::string& s,const std::string& from,const std::string& to,
        size_t expected=1) {
    size_t pos=0,count=0;
    while((pos=s.find(from,pos))!=std::string::npos) {
        s.replace(pos,from.size(),to);pos+=to.size();++count;
    }
    if(count!=expected)throw std::logic_error("Terrain shader contract: "+from+" ("+std::to_string(count)+"/"+std::to_string(expected)+")");
}
inline std::string terrainVirtualPrefix(const char* source,const char* marker) {
    std::string s(source);
    const auto at=s.find(marker);
    if(at==std::string::npos)throw std::logic_error("Terrain VT shader prefix");
    s.resize(at);return s;
}
inline GeometryClipmapPbrShaderSource geometryClipmapVirtualShaderSource(bool transition,bool feedback=false) {
    auto s=geometryClipmapPbrShaderSource(transition);
    if(feedback) {
        s.fragment=terrainVirtualPrefix(kGeometryClipmapPbrFragmentGLSL,"uniform highp sampler2D tex2;")+
            kTerrainVirtualUniformGLSL+gfx::kVirtualTextureGLSL+kTerrainControlGLSL+kTerrainVirtualTapGLSL+
            gfx::kVirtualTextureFeedbackGLSL+gfx::kVirtualTextureFeedbackMaterialGLSL+kTerrainVirtualFeedbackGLSL;
#if !defined(__EMSCRIPTEN__)
        const auto frame=s.metal.find("struct U1 {");
        if(frame==std::string::npos)throw std::logic_error("Terrain VT frame marker");
        s.metal.resize(frame);
        s.metal+=terrainVirtualPrefix(kGeometryClipmapPbrFragmentMSL,"static TerrainControlSurface clipmapMaterial(")+
            kTerrainVirtualUniformMSL+gfx::kVirtualTextureMSL+kTerrainControlMSL+kTerrainVirtualTapMSL+
            gfx::kVirtualTextureFeedbackMSL+gfx::kVirtualTextureFeedbackMaterialMSL+kTerrainVirtualFeedbackMSL;
#endif
        return s;
    }
    const std::string glMarker="TerrainControlSurface clipmapMaterial(";
    terrainVirtualReplace(s.fragment,glMarker,std::string(kTerrainVirtualUniformGLSL)+
        gfx::kVirtualTextureGLSL+kTerrainVirtualTapGLSL+kTerrainVirtualColorGLSL+glMarker);
    terrainVirtualReplace(s.fragment,
        "terrainControlSampleMaterial(tex3,tex4,tex5,layers,anchor,uv,gx,gy,slot,c.noDetile,((u_flags.z>>slot)&1u)!=0u)",
        "terrainVirtualMaterial(layers,anchor,uv,gx,gy,slot,c.noDetile,((u_flags.z>>slot)&1u)!=0u)");
#if !defined(__EMSCRIPTEN__)
    const std::string mslMarker="static TerrainControlSurface clipmapMaterial(";
    terrainVirtualReplace(s.metal,mslMarker,std::string(kTerrainVirtualUniformMSL)+
        gfx::kVirtualTextureMSL+kTerrainVirtualTapMSL+kTerrainVirtualColorMSL+mslMarker);
    const std::string resources=
        ",constant U3& v,texture2d_array<float> tex7,texture2d_array<float,access::read> tex8"
        ",texture2d_array<float> tex9,texture2d_array<float,access::read> tex10"
        ",texture2d_array<float> tex11,texture2d_array<float,access::read> tex12";
    terrainVirtualReplace(s.metal,"tex6,sampler repeatSampler) {","tex6,sampler repeatSampler"+resources+") {");
    terrainVirtualReplace(s.metal,
        "terrainControlSampleMaterial(tex3,tex4,tex5,repeatSampler,layers,anchor,uv,gx,gy,slot,c.noDetile,((u.flags.z>>slot)&1u)!=0u)",
        "terrainVirtualMaterial(v,tex3,tex4,tex5,tex7,tex8,tex9,tex10,tex11,tex12,repeatSampler,layers,anchor,uv,gx,gy,slot,c.noDetile,((u.flags.z>>slot)&1u)!=0u)");
    terrainVirtualReplace(s.metal,"tex6,repeatSampler)","tex6,repeatSampler,v,tex7,tex8,tex9,tex10,tex11,tex12)",3);
    terrainVirtualReplace(s.metal,"tex6 [[texture(6)]]) {",
        "tex6 [[texture(6)]],constant U3& v [[buffer(4)]],"
        "texture2d_array<float> tex7 [[texture(7)]],texture2d_array<float,access::read> tex8 [[texture(8)]],"
        "texture2d_array<float> tex9 [[texture(9)]],texture2d_array<float,access::read> tex10 [[texture(10)]],"
        "texture2d_array<float> tex11 [[texture(11)]],texture2d_array<float,access::read> tex12 [[texture(12)]]) {");
#endif
    return s;
}
} // namespace aiverse::render::shaders
